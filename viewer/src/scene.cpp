#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace sphorex::viewer {

namespace {

// Same tables as the core (grid.cpp): major / middle axis of base triangle t.
constexpr std::array<int, 6> kMajorAxis = {0, 1, 1, 2, 2, 0};
constexpr std::array<int, 6> kMiddleAxis = {1, 0, 2, 1, 0, 2};
constexpr std::array<char, 3> kAxisName = {'x', 'y', 'z'};

Rgba hsv(double h_deg, double s, double v) {
    const double h = std::fmod(std::fmod(h_deg, 360.0) + 360.0, 360.0) / 60.0;
    const double c = v * s;
    const double x = c * (1.0 - std::abs(std::fmod(h, 2.0) - 1.0));
    double r = 0, g = 0, b = 0;
    switch (static_cast<int>(h)) {
        case 0: r = c; g = x; break;
        case 1: r = x; g = c; break;
        case 2: g = c; b = x; break;
        case 3: g = x; b = c; break;
        case 4: r = x; b = c; break;
        default: r = c; b = x; break;
    }
    const double m = v - c;
    auto to8 = [](double f) { return static_cast<std::uint8_t>(std::clamp(f, 0.0, 1.0) * 255.0 + 0.5); };
    return {to8(r + m), to8(g + m), to8(b + m), 255};
}

std::uint64_t mix64(std::uint64_t x) {
    // SplitMix64 finaliser: good bit diffusion for a stable per-cell colour.
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

double octant_hue(int octant) { return 45.0 * octant + 10.0; }

/// Ray / sphere: does the ray (origin, unit dir) come within `radius` of `center`
/// at some t ≥ 0 no farther than `max_t`?
bool ray_hits_sphere(const Vec3& origin, const Vec3& dir, const Vec3& center, double radius,
                     double max_t) {
    const Vec3 oc = center - origin;
    const double t_closest = dot(oc, dir);
    const double d2 = oc.length_squared() - t_closest * t_closest;
    if (d2 > radius * radius) return false;
    const double half = std::sqrt(std::max(0.0, radius * radius - d2));
    return t_closest + half >= 0.0 && t_closest - half <= max_t;
}

/// Möller–Trumbore ray / triangle intersection (two-sided).
std::optional<double> ray_triangle(const Vec3& origin, const Vec3& dir, const Vec3& p0,
                                   const Vec3& p1, const Vec3& p2) {
    constexpr double kEps = 1e-12;
    const Vec3 e1 = p1 - p0;
    const Vec3 e2 = p2 - p0;
    const Vec3 h = cross(dir, e2);
    const double det = dot(e1, h);
    if (std::abs(det) < kEps) return std::nullopt;
    const double inv = 1.0 / det;
    const Vec3 s = origin - p0;
    const double u = inv * dot(s, h);
    if (u < 0.0 || u > 1.0) return std::nullopt;
    const Vec3 q = cross(s, e1);
    const double v = inv * dot(dir, q);
    if (v < 0.0 || u + v > 1.0) return std::nullopt;
    const double t = inv * dot(e2, q);
    if (t < 0.0) return std::nullopt;
    return t;
}

Vec3 vertex_at(const Scene& scene, std::size_t vertex) {
    const float* p = &scene.positions[vertex * 3];
    return {p[0], p[1], p[2]};
}

bool passes_cut(HemisphereCut cut, const Vec3& p) {
    switch (cut) {
        case HemisphereCut::None: return true;
        case HemisphereCut::PositiveX: return p.x <= 0.0;
        case HemisphereCut::PositiveY: return p.y <= 0.0;
        case HemisphereCut::PositiveZ: return p.z <= 0.0;
    }
    return true;
}

ViewSettings sanitized(ViewSettings s) {
    s.depth = std::clamp(s.depth, 0, kMaxDepth);
    s.num_shells = std::clamp<std::uint32_t>(s.num_shells, 1, kMaxShells);
    s.tessellation = std::clamp(s.tessellation, 1, 16);
    s.explode = std::clamp(s.explode, 0.0, 3.0);
    s.shrink = std::clamp(s.shrink, 0.05, 1.0);
    if (s.shell_filter >= static_cast<int>(s.num_shells)) s.shell_filter = -1;
    s.config.tectonics.plate_count = std::clamp(s.config.tectonics.plate_count, 2, 255);
    s.config.tectonics.continental_fraction = std::clamp(s.config.tectonics.continental_fraction, 0.0, 1.0);
    if (s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction) s.config.voxels.sea.value = std::clamp(s.config.voxels.sea.value, 0.0, 1.0);
    s.glacial_kyr = std::clamp(s.glacial_kyr, 0.0, 1000.0);
    return s;
}

Rgba mix(Rgba a, Rgba b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    auto m = [t](std::uint8_t x, std::uint8_t y) {
        return static_cast<std::uint8_t>(std::lround(x + (y - x) * t));
    };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
}

/// Piecewise-linear colour ramp over (value, colour) stops sorted by value.
Rgba ramp(double v, std::initializer_list<std::pair<double, Rgba>> stops) {
    const auto* prev = stops.begin();
    if (v <= prev->first) return prev->second;
    for (const auto* it = stops.begin() + 1; it != stops.end(); ++it) {
        if (v <= it->first) return mix(prev->second, it->second, (v - prev->first) / (it->first - prev->first));
        prev = it;
    }
    return prev->second;
}

Rgba plate_color(int plate, procgen::CrustType crust) {
    const double hue = std::fmod(137.508 * plate, 360.0);
    return crust == procgen::CrustType::Continental ? hsv(hue, 0.55, 0.95) : hsv(hue, 0.65, 0.6);
}

}  // namespace

const char* to_string(ColorMode mode) {
    switch (mode) {
        case ColorMode::Octant: return "octant";
        case ColorMode::BaseTriangle: return "base triangle";
        case ColorMode::Kite: return "kites (shared hypotenuse)";
        case ColorMode::Pair: return "pairs (shared leg C-M)";
        case ColorMode::Shell: return "radial shell";
        case ColorMode::Bisection: return "last bisection bit";
        case ColorMode::Random: return "random per cell";
        case ColorMode::Terrain: return "planet: terrain";
        case ColorMode::Elevation: return "planet: elevation";
        case ColorMode::Plate: return "planet: plates";
        case ColorMode::Crust: return "planet: crust type";
        case ColorMode::Boundary: return "planet: plate boundaries";
        case ColorMode::Temperature: return "climate: temperature";
        case ColorMode::Ice: return "climate: ice and snow";
        case ColorMode::Rain: return "climate: precipitation now";
        case ColorMode::RainYear: return "climate: precipitation per year";
    }
    return "?";
}

const char* to_string(HemisphereCut cut) {
    switch (cut) {
        case HemisphereCut::None: return "none";
        case HemisphereCut::PositiveX: return "hide x>0";
        case HemisphereCut::PositiveY: return "hide y>0";
        case HemisphereCut::PositiveZ: return "hide z>0";
    }
    return "?";
}

const char* to_string(RadialMode mode) {
    return mode == RadialMode::Linear ? "linear" : "constant volume";
}

int kite_index(CellId id) {
    return id.octant() * 3 + kMajorAxis[static_cast<std::size_t>(id.base_triangle())];
}

int pair_index(CellId id) { return id.octant() * 3 + id.base_triangle() / 2; }

Rgba cell_color(CellId id, ColorMode mode, std::uint32_t num_shells) {
    const int oct = id.octant();
    const int t = id.base_triangle();
    switch (mode) {
        case ColorMode::Octant:
            return hsv(octant_hue(oct), 0.55, 0.95);
        case ColorMode::BaseTriangle:
            // Neighbouring triangles alternate in value so all 48 are distinct.
            return hsv(octant_hue(oct) + 6.0 * t, 0.35 + 0.08 * t, (t % 2) ? 0.70 : 0.98);
        case ColorMode::Kite: {
            const int k = kite_index(id) % 3;
            return hsv(octant_hue(oct) + 15.0 * k, 0.75 - 0.2 * k, 0.65 + 0.15 * k);
        }
        case ColorMode::Pair: {
            const int k = pair_index(id) % 3;
            return hsv(octant_hue(oct) + 15.0 * k, 0.75 - 0.2 * k, 0.65 + 0.15 * k);
        }
        case ColorMode::Shell: {
            const double f = num_shells > 1
                                 ? static_cast<double>(id.shell()) / static_cast<double>(num_shells - 1)
                                 : 1.0;
            return hsv(260.0 - 220.0 * f, 0.65, 0.55 + 0.45 * f);
        }
        case ColorMode::Bisection: {
            const int bit = id.depth() > 0 ? static_cast<int>(id.path() & 1u) : (t & 1);
            return hsv(octant_hue(oct), 0.5, bit ? 0.55 : 0.98);
        }
        case ColorMode::Random:
        case ColorMode::Terrain:
        case ColorMode::Elevation:
        case ColorMode::Plate:
        case ColorMode::Crust:
        case ColorMode::Boundary:
        case ColorMode::Temperature:
        case ColorMode::Ice:
        case ColorMode::Rain:
        case ColorMode::RainYear: {
            const std::uint64_t h = mix64(id.raw());
            return hsv(static_cast<double>(h % 360), 0.45 + 0.4 * static_cast<double>((h >> 16) % 100) / 100.0,
                       0.65 + 0.35 * static_cast<double>((h >> 32) % 100) / 100.0);
        }
    }
    return {};
}

void apply_planet_grid_defaults(ViewSettings& settings) {
    settings.depth = 7;
    settings.num_shells = 40;
    settings.radial_mode = RadialMode::Linear;
    settings.r_min = 0.7;
    settings.radius = 1.0;
    settings.shell_filter = -1;
    settings.color_mode = ColorMode::Terrain;
}

procgen::PlanetConfig planet_config(const ViewSettings& s) {
    procgen::PlanetConfig c = s.config;
    c.voxels.grid = {s.radius, s.r_min, s.num_shells, s.radial_mode, s.depth};
    return c;
}

void set_planet_config(ViewSettings& s, const procgen::PlanetConfig& c) {
    s.config = c;
    s.radius = c.voxels.grid.radius;
    s.r_min = c.voxels.grid.r_min;
    s.num_shells = c.voxels.grid.num_shells;
    s.radial_mode = c.voxels.grid.radial_mode;
    s.depth = c.voxels.grid.depth;
}

std::shared_ptr<const procgen::VoxelPlanet> build_planet(const ViewSettings& s) {
    const procgen::PlanetConfig c = planet_config(s);
    const procgen::TectonicPlanet tectonics(c.tectonics);
    return std::make_shared<const procgen::VoxelPlanet>(tectonics, c.voxels);
}

bool same_terrain(const procgen::PlanetConfig& a, const procgen::PlanetConfig& b) {
    const std::vector<procgen::ParameterInfo> pa = procgen::list_parameters(a);
    const std::vector<procgen::ParameterInfo> pb = procgen::list_parameters(b);
    for (std::size_t i = 0; i < pa.size(); ++i) {
        const std::string& name = pa[i].name;
        if (name.starts_with("sea.") || name.starts_with("star.") || name.starts_with("orbit.") ||
            name.starts_with("spin.") || name.starts_with("climate.") || name.starts_with("glacial.") ||
            name.starts_with("cycles.") || name.starts_with("precip.") || name.starts_with("clouds.") ||
            name.starts_with("rivers.")) {
            continue;
        }
        if (pa[i].value != pb[i].value) return false;
    }
    return true;
}

bool same_climate(const procgen::PlanetConfig& a, const procgen::PlanetConfig& b, bool ice_age) {
    // The climate depends on the land and the sea, the star and its own
    // parameters: on every planet parameter but the looks of the clouds and
    // the rivers (they follow the climate, not the other way round).
    const std::vector<procgen::ParameterInfo> pa = procgen::list_parameters(a);
    const std::vector<procgen::ParameterInfo> pb = procgen::list_parameters(b);
    for (std::size_t i = 0; i < pa.size(); ++i) {
        if (pa[i].name.starts_with("clouds.") || pa[i].name.starts_with("rivers.")) continue;
        if (!ice_age && (pa[i].name.starts_with("glacial.") || pa[i].name.starts_with("cycles."))) continue;
        if (pa[i].value != pb[i].value) return false;
    }
    return true;
}

Rgba planet_cell_color(const procgen::VoxelPlanet& planet, const procgen::Column& column, std::uint32_t shell,
                       ColorMode mode) {
    using procgen::Material;
    const Material material = column.material(shell);
    const bool water = material == Material::Water;
    const auto [ri, ro] = planet.grid().layers().shell_interval(shell);
    const double elevation = planet.elevation_of(0.5 * (ri + ro));
    const double sea = planet.sea_level_km();
    const procgen::TerrainSample& t = column.terrain;
    constexpr Rgba kWater{40, 110, 200, 255};

    switch (mode) {
        case ColorMode::Terrain: {
            if (water) {
                const double depth = sea - t.elevation_km;
                return ramp(depth, {{0.0, {95, 190, 225, 255}}, {1.0, {45, 120, 200, 255}},
                                    {4.5, {22, 55, 140, 255}}, {9.0, {8, 18, 60, 255}}});
            }
            const double h = elevation - sea;
            if (h < 0.0) {  // sea floor (visible with the water hidden)
                return ramp(-h, {{0.0, {200, 185, 140, 255}}, {2.0, {130, 125, 115, 255}},
                                 {6.0, {70, 70, 80, 255}}, {10.0, {40, 40, 55, 255}}});
            }
            return ramp(h, {{0.0, {80, 150, 70, 255}}, {1.0, {120, 160, 80, 255}}, {2.5, {170, 150, 95, 255}},
                            {4.0, {130, 100, 75, 255}}, {5.0, {165, 160, 155, 255}}, {6.0, {245, 245, 250, 255}}});
        }
        case ColorMode::Elevation: {
            if (water) return mix(kWater, {255, 255, 255, 255}, 0.25);
            const double f = (elevation - planet.min_elevation_km()) /
                             (planet.max_elevation_km() - planet.min_elevation_km());
            return hsv(250.0 * (1.0 - f), 0.7, 0.55 + 0.45 * f);
        }
        case ColorMode::Plate: {
            const Rgba c = plate_color(t.plate, t.crust);
            return water ? mix(c, kWater, 0.45) : c;
        }
        case ColorMode::Crust: {
            const Rgba c = t.crust == procgen::CrustType::Continental ? Rgba{205, 170, 110, 255}
                                                                       : Rgba{85, 95, 120, 255};
            return water ? mix(c, kWater, 0.45) : c;
        }
        case ColorMode::Boundary: {
            Rgba type{};
            switch (t.boundary) {
                case procgen::BoundaryType::Convergent: type = {235, 60, 50, 255}; break;
                case procgen::BoundaryType::Divergent: type = {60, 120, 240, 255}; break;
                case procgen::BoundaryType::Transform: type = {70, 200, 90, 255}; break;
            }
            const Rgba c = mix({150, 150, 155, 255}, type, std::exp(-t.boundary_distance_km / 400.0));
            return water ? mix(c, kWater, 0.3) : c;
        }
        default:
            return cell_color(column.surface.id.with_shell(shell), mode, planet.grid().layers().num_shells());
    }
}

namespace {

/// Latitude (radians) of a point of the planet frame (z = spin axis).
double latitude_of(const Vec3& p) {
    const double r = p.length();
    return r > 0.0 ? std::asin(std::clamp(p.z / r, -1.0, 1.0)) : 0.0;
}

bool same_cloud_params(const procgen::CloudParams& a, const procgen::CloudParams& b) {
    return a.scale_km == b.scale_km && a.octaves == b.octaves && a.lifetime_hours == b.lifetime_hours &&
           a.softness == b.softness;
}

bool same_river_params(const procgen::RiverParams& a, const procgen::RiverParams& b) {
    return a.snow_temperature_c == b.snow_temperature_c && a.melt_mm_per_degree_day == b.melt_mm_per_degree_day &&
           a.pet_mm_per_day_per_k == b.pet_mm_per_day_per_k && a.budyko_omega == b.budyko_omega &&
           a.baseflow_share == b.baseflow_share && a.lake_evaporation_scale == b.lake_evaporation_scale &&
           a.lake_min_depth_m == b.lake_min_depth_m && a.river_min_discharge_m3s == b.river_min_discharge_m3s &&
           a.seasons == b.seasons;
}

/// Builds the cloud deck's geometry over the planet: the surface triangles
/// three levels finer than the planet's columns (the clouds need detail more
/// than the deck needs triangles), at most depth 10. Reuses the previous deck's geometry and
/// probes when it lies on the same mesh.
void build_cloud_layer(Scene& scene, const Scene* previous) {
    const ViewSettings& s = scene.settings;
    CloudLayer& layer = scene.cloud_layer;
    const int depth = std::min(s.depth + 3, 10);
    const bool same_mesh = previous && !previous->cloud_layer.empty() && previous->cloud_layer.depth == depth &&
                           previous->settings.radius == s.radius && previous->climate &&
                           previous->climate->mesh_depth() == scene.climate->mesh_depth();
    if (same_mesh) {
        layer = previous->cloud_layer;
        layer.t_days = std::numeric_limits<double>::quiet_NaN();
        layer.weather_days = layer.t_days;
        return;
    }
    layer = CloudLayer{};
    layer.depth = depth;
    const double r = s.radius * (1.0 + CloudLayer::kLift);
    const std::vector<SurfaceCell> tris = surface_cells(depth);
    layer.positions.reserve(tris.size() * 9);
    layer.normals.reserve(tris.size() * 9);
    layer.corner_vertex.reserve(tris.size() * 3);
    // Corners are shared by several triangles: sample each once.
    std::unordered_map<std::uint64_t, std::uint32_t> distinct;
    auto key = [](const Vec3& v) {
        auto q = [](double x) { return static_cast<std::uint64_t>(std::llround((x + 1.0) * 1.0e6)) & 0x1FFFFFu; };
        return q(v.x) | (q(v.y) << 21) | (q(v.z) << 42);
    };
    for (const SurfaceCell& c : tris) {
        for (const Vec3& corner : {c.tri.a, c.tri.b, c.tri.c}) {
            const Vec3 n = corner.normalized();
            const auto [it, added] = distinct.try_emplace(key(n), static_cast<std::uint32_t>(layer.probes.size()));
            if (added) layer.probes.push_back(scene.clouds->probe(n));
            layer.corner_vertex.push_back(it->second);
            for (const double v : {n.x * r, n.y * r, n.z * r}) layer.positions.push_back(static_cast<float>(v));
            for (const double v : {n.x, n.y, n.z}) layer.normals.push_back(static_cast<float>(v));
        }
    }
    layer.colors.assign(layer.vertex_count() * 4, 0);
}

}  // namespace

bool clouds_fit(const ViewSettings& s) {
    return s.planet && s.cut == HemisphereCut::None && s.explode == 0.0 && s.shrink == 1.0 && s.shell_filter < 0 &&
           s.octant_mask == 0xFF;
}

Rgba cloud_color(const procgen::CloudField::Sample& sample) {
    // Rain clouds are thicker and a little greyer.
    const double grey = 1.0 - 0.14 * (1.0 - std::exp(-std::max(0.0, sample.rain_mm_day) / 8.0));
    auto channel = [&](double c) { return static_cast<std::uint8_t>(std::lround(c * grey)); };
    return {channel(246.0), channel(247.0), channel(252.0),
            static_cast<std::uint8_t>(std::lround(215.0 * std::clamp(sample.cover, 0.0, 1.0)))};
}

bool update_clouds(Scene& scene, double t_days, double weather_days) {
    CloudLayer& layer = scene.cloud_layer;
    if (layer.empty() || !scene.clouds) return false;
    const procgen::CloudField::Frame frame = scene.clouds->frame(t_days, weather_days);
    // Each vertex is independent: split them over a few threads.
    std::vector<Rgba> color(layer.probes.size());
    const procgen::CloudField& clouds = *scene.clouds;
    auto run = [&](std::size_t from, std::size_t to) {
        for (std::size_t v = from; v < to; ++v) color[v] = cloud_color(clouds.sample(layer.probes[v], frame));
    };
    const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 8);
    const std::size_t chunk = (color.size() + threads - 1) / threads;
    std::vector<std::thread> pool;
    for (std::size_t t = 1; t < threads && t * chunk < color.size(); ++t) {
        pool.emplace_back(run, t * chunk, std::min(color.size(), (t + 1) * chunk));
    }
    run(0, std::min(color.size(), chunk));
    for (std::thread& th : pool) th.join();
    for (std::size_t i = 0; i < layer.corner_vertex.size(); ++i) {
        const Rgba& c = color[layer.corner_vertex[i]];
        std::uint8_t* out = &layer.colors[i * 4];
        out[0] = c.r;
        out[1] = c.g;
        out[2] = c.b;
        out[3] = c.a;
    }
    layer.t_days = t_days;
    layer.weather_days = weather_days;
    return true;
}

Rgba rain_color(double mm_per_day, bool water, bool snow) {
    if (snow) return kSnowColor;
    if (water) return ramp(mm_per_day, {{0.0, {22, 34, 62, 255}}, {2.0, {35, 70, 125, 255}}, {8.0, {85, 145, 215, 255}}});
    return ramp(mm_per_day, {{0.0, {238, 220, 172, 255}},
                             {0.4, {220, 184, 104, 255}},
                             {1.0, {178, 190, 92, 255}},
                             {2.0, {104, 162, 76, 255}},
                             {4.0, {42, 118, 66, 255}},
                             {8.0, {16, 74, 58, 255}}});
}

Rgba river_color(double snowmelt, bool frozen) {
    if (frozen) return {214, 230, 244, 255};
    return mix(Rgba{30, 92, 190, 255}, Rgba{96, 196, 222, 255}, std::clamp(snowmelt, 0.0, 1.0));
}

double river_width(double discharge_m3s, double min_m3s) {
    const double x = discharge_m3s / std::max(min_m3s, 1e-9);
    if (!(x > 0.0)) return 0.03;
    return std::clamp(0.06 + 0.06 * std::log(x), 0.03, 0.4);
}

bool update_rivers(Scene& scene, double t_days) {
    RiverLayer& layer = scene.river_layer;
    layer = RiverLayer{};
    layer.t_days = t_days;
    if (!scene.rivers || !scene.planet || !clouds_fit(scene.settings)) return false;
    const procgen::Rivers& rivers = *scene.rivers;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const auto& columns = planet.columns();
    const ViewSettings& s = scene.settings;
    const RadialLayers& radial = planet.grid().layers();
    const double lift = RiverLayer::kLift * (s.radius - s.r_min) / static_cast<double>(s.num_shells);
    // Radius of the top of a column as drawn (water shown or not).
    auto top = [&](std::size_t c) {
        const procgen::Column& col = columns[c];
        const std::uint32_t shells = col.rock_shells + (s.show_water ? col.water_shells : 0u);
        return radial.shell_interval(std::max(shells, 1u) - 1u).second + lift;
    };
    auto push = [&](const Vec3& p, const Vec3& n, Rgba color) {
        for (const double v : {p.x, p.y, p.z}) layer.positions.push_back(static_cast<float>(v));
        for (const double v : {n.x, n.y, n.z}) layer.normals.push_back(static_cast<float>(v));
        layer.colors.insert(layer.colors.end(), {color.r, color.g, color.b, color.a});
    };
    auto quad = [&](const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& n, Rgba color) {
        push(a, n, color), push(b, n, color), push(c, n, color);
        push(a, n, color), push(c, n, color), push(d, n, color);
    };
    // A flat ribbon from a to b (same height above the sphere), `w` wide.
    auto ribbon = [&](const Vec3& a, const Vec3& b, double w, Rgba color) {
        const Vec3 up = (a + b).normalized();
        Vec3 along = b - a;
        if (along.length() < 1e-12) return;
        along = along.normalized();
        const Vec3 side = cross(up, along).normalized() * (0.5 * w);
        const Vec3 a0 = a - along * (0.5 * w), b0 = b + along * (0.5 * w);  // overlap at the joints
        quad(a0 - side, b0 - side, b0 + side, a0 + side, up, color);
    };
    const double t = t_days;
    const double min_q = rivers.params().river_min_discharge_m3s;
    const bool has_climate = scene.climate != nullptr;
    auto is_river = [&](std::size_t c) { return rivers.kind(c) == procgen::WaterKind::River; };
    // Where each river leaves its column: the middle of the edge it shares
    // with the column it drains to.
    std::unordered_map<std::uint32_t, Vec3> out_edge;
    std::unordered_map<std::uint32_t, std::vector<Vec3>> in_edges;
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const std::uint32_t r = rivers.receiver(c);
        if (!is_river(c) || r == procgen::Rivers::kNone) continue;
        const SphericalTri& from = columns[c].surface.tri;
        const SphericalTri& to = columns[r].surface.tri;
        Vec3 edge{};
        int shared = 0;
        for (const Vec3& p : {from.a, from.b, from.c}) {
            for (const Vec3& q : {to.a, to.b, to.c}) {
                if ((p - q).length() < 1e-9) edge = edge + p, ++shared;
            }
        }
        const Vec3 de = shared == 2 ? edge.normalized() : (from.centroid() + to.centroid()).normalized();
        out_edge.emplace(static_cast<std::uint32_t>(c), de);
        in_edges[r].push_back(de);
    }
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const procgen::WaterKind kind = rivers.kind(c);
        const SurfaceCell& cell = columns[c].surface;
        const double size = std::sqrt(cell.tri.area());  // on the unit sphere
        const bool frozen = has_climate && scene.climate->surface_temperature(t, c) < -2.0;
        if (kind == procgen::WaterKind::Lake || kind == procgen::WaterKind::DryLake) {
            const double r = top(c);
            const Rgba color = kind == procgen::WaterKind::DryLake ? Rgba{226, 216, 190, 255}
                               : frozen                           ? river_color(0.0, true)
                                                                  : Rgba{38, 104, 178, 255};
            const Vec3 a = cell.tri.a.normalized() * r, b = cell.tri.b.normalized() * r, cc = cell.tri.c.normalized() * r;
            const Vec3 n = (a + b + cc).normalized();
            push(a, n, color), push(b, n, color), push(cc, n, color);
            continue;
        }
        const auto out = out_edge.find(static_cast<std::uint32_t>(c));
        if (out == out_edge.end()) continue;
        const std::uint32_t r = rivers.receiver(c);
        const Vec3 de = out->second;
        const double rc = top(c), rr = top(r);
        // Rivers keep a visible width on fine grids (at most half a column).
        const double w = std::min(river_width(rivers.discharge_at(t, c), min_q) * std::max(size, 0.04), 0.5 * size) *
                         s.radius;
        const Rgba color = river_color(rivers.snowmelt_share(c), frozen);
        // Across the column: from where its rivers come in (or from its
        // middle, at a source) straight to where it leaves.
        const auto in = in_edges.find(static_cast<std::uint32_t>(c));
        if (in == in_edges.end()) {
            ribbon(cell.tri.centroid() * rc, de * rc, w, color);
        } else {
            for (const Vec3& from : in->second) ribbon(from * rc, de * rc, w, color);
        }
        if (std::abs(rc - rr) > 1e-12) {
            // The waterfall down the step, facing downstream.
            const Vec3 dr = columns[r].surface.tri.centroid();
            Vec3 flow = dr - cell.tri.centroid();
            flow = (flow - de * dot(flow, de)).normalized();
            const Vec3 side = cross(de, flow).normalized() * (0.5 * w);
            const Vec3 hi = de * rc, lo = de * rr;
            const Vec3 face = rr < rc ? flow : flow * -1.0;
            quad(hi - side, lo - side, lo + side, hi + side, face, color);
        }
        // Into a lake: on to its middle (a river column draws its own way).
        const procgen::WaterKind next = rivers.kind(r);
        if (next == procgen::WaterKind::Lake || next == procgen::WaterKind::DryLake || next == procgen::WaterKind::Land) {
            ribbon(de * rr, columns[r].surface.tri.centroid() * rr, w, color);
        }
    }
    return !layer.empty();
}

std::vector<double> rain_field(const Scene& scene, ColorMode mode, double t_days) {
    if (!scene.precipitation) return {};
    if (mode == ColorMode::Rain) return scene.precipitation->precipitation_field(t_days);
    if (mode == ColorMode::RainYear) return scene.precipitation->annual_precipitation_m();
    return {};
}

Rgba climate_cell_color(const procgen::VoxelPlanet& planet, const procgen::ClimateMap& climate,
                        std::size_t column, std::uint32_t shell, double t_days, ColorMode mode,
                        std::span<const double> rain) {
    const procgen::Column& col = planet.columns()[column];
    const double temperature = climate.surface_temperature(t_days, column);
    if (mode == ColorMode::Rain || mode == ColorMode::RainYear) {
        // Separate scales for land and sea (see rain_color); falling snow is white.
        if (rain.size() != climate.cell_count()) return {128, 128, 128, 255};
        const double value = climate.column_field(column, rain);
        const double x = mode == ColorMode::Rain ? value : value * 1000.0 / 365.0;  // mm per day
        const bool water = col.material(shell) == procgen::Material::Water;
        return rain_color(x, water, mode == ColorMode::Rain && temperature < 0.0 && x > 0.1);
    }
    if (mode == ColorMode::Temperature) {
        return ramp(temperature, {{-50.0, {60, 20, 110, 255}},
                                  {-30.0, {45, 75, 195, 255}},
                                  {-10.0, {120, 180, 235, 255}},
                                  {0.0, {235, 240, 245, 255}},
                                  {10.0, {250, 215, 120, 255}},
                                  {20.0, {245, 150, 60, 255}},
                                  {30.0, {215, 60, 40, 255}},
                                  {45.0, {120, 15, 30, 255}}});
    }
    // Ice: the terrain colours under the snow, sea ice and ice sheets of the
    // moment; ice sheets are a bluer white.
    const bool water = col.material(shell) == procgen::Material::Water;
    const Rgba ground = planet_cell_color(planet, col, shell, ColorMode::Terrain);
    const bool sheet = !water && climate.land_ice_m(climate.column_cell(column)) > 0.0;
    const Rgba ice = water ? Rgba{215, 232, 245, 255} : sheet ? Rgba{222, 236, 250, 255} : Rgba{246, 248, 252, 255};
    return mix(ground, ice, climate.ice(t_days, column));
}

bool recolor_climate(Scene& scene, double t_days) {
    if (!is_climate_color(scene.settings.color_mode) || !scene.planet || !scene.climate) return false;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    for (SceneCell& sc : scene.cells) {
        sc.color = climate_cell_color(planet, *scene.climate, sc.column, sc.cell.id.shell(), t_days,
                                      scene.settings.color_mode, rain);
        const std::size_t first = sc.first_triangle * 12;  // 3 vertices × rgba
        const std::size_t last = (sc.first_triangle + sc.triangle_count) * 12;
        for (std::size_t i = first; i < last; i += 4) {
            scene.colors[i] = sc.color.r;
            scene.colors[i + 1] = sc.color.g;
            scene.colors[i + 2] = sc.color.b;
            scene.colors[i + 3] = sc.color.a;
        }
    }
    scene.color_time_days = t_days;
    return true;
}

std::size_t triangles_per_cell(int k, bool has_inner_cap) {
    const auto kk = static_cast<std::size_t>(k);
    // Caps: k² each. Walls: k quads each; with r_inner == 0 one triangle of each
    // quad collapses onto the origin and is dropped.
    return kk * kk * (has_inner_cap ? 2u : 1u) + 3u * kk * (has_inner_cap ? 2u : 1u);
}

Scene build_scene(const ViewSettings& requested, const Scene* previous) {
    const ViewSettings s = sanitized(requested);
    const SphorexGrid grid({s.radius, s.r_min, s.num_shells, s.radial_mode, s.depth});

    Scene scene;
    scene.settings = s;
    scene.cells_per_shell = grid.surface_cell_count();
    scene.total_cells = grid.cell_count();

    // 1) Select the visible cells (octant mask, shell filter, hemisphere cut).
    auto add_cell = [&](SceneCell sc, std::uint32_t shell) {
        sc.pivot = sc.cell.centroid();
        if (!passes_cut(s.cut, sc.pivot)) return;
        // Explosion: outer shells move further, so shells separate
        // radially and neighbouring columns separate laterally.
        sc.offset = sc.pivot.normalized() *
                    (s.explode * s.radius * static_cast<double>(shell + 1) / static_cast<double>(s.num_shells));
        sc.shrink = s.shrink;
        scene.cells.push_back(sc);
        if (scene.cells.size() > kMaxVisibleCells) {
            throw std::length_error("too many visible cells for the viewer");
        }
    };
    if (s.planet) {
        const procgen::PlanetConfig config = planet_config(s);
        if (previous && previous->planet && same_terrain(planet_config(previous->settings), config)) {
            // Only the sea changed: keep the terrain, move the water.
            auto planet = std::make_shared<procgen::VoxelPlanet>(*previous->planet);
            planet->set_sea_level(config.voxels.sea);
            scene.planet = std::move(planet);
        } else {
            scene.planet = build_planet(s);
        }
        scene.star_system.emplace(config.star_system, config.tectonics.seed);
        const bool ice_age = s.glacial_kyr > 0.0;
        const bool same =
            previous && previous->climate && same_climate(planet_config(previous->settings), config, ice_age);
        if (s.glacial_kyr > 0.0) {
            // An ice age: go on from the previous one when it is not ahead.
            const double years = 1000.0 * s.glacial_kyr;
            std::shared_ptr<procgen::Glaciation> glaciation;
            if (same && previous->glaciation && previous->glaciation->years() <= years) {
                glaciation = std::make_shared<procgen::Glaciation>(*previous->glaciation);
            } else {
                glaciation = std::make_shared<procgen::Glaciation>(scene.planet, *scene.star_system, config.climate,
                                                                   config.glacial, config.precipitation);
            }
            glaciation->advance(years - glaciation->years());
            scene.star_system.emplace(glaciation->star_params());
            scene.climate = glaciation->shared_climate();
            scene.precipitation = glaciation->shared_precipitation();
            scene.glaciation = std::move(glaciation);
        } else if (same && !previous->glaciation) {
            scene.climate = previous->climate;
            scene.precipitation = previous->precipitation;
        } else {
            // The climate with its clouds. When only the sea moved, the
            // previous climate and clouds are a close starting point (same
            // star, same parameters): much faster.
            const procgen::PlanetConfig before = previous ? planet_config(previous->settings) : config;
            procgen::PlanetConfig sea_only = before;
            sea_only.voxels.sea = config.voxels.sea;
            const bool warm = previous && previous->climate && previous->precipitation && !previous->glaciation &&
                              same_climate(sea_only, config, ice_age);
            const procgen::CloudyClimate start{warm ? previous->climate : nullptr,
                                               warm ? previous->precipitation : nullptr};
            const procgen::CloudyClimate solved = procgen::solve_cloudy_climate(
                *scene.planet, *scene.star_system, config.climate, config.precipitation, warm ? &start : nullptr);
            scene.climate = solved.climate;
            scene.precipitation = solved.precipitation;
        }
        // An ice age with the snowfall formula has no precipitation of its
        // own: solve one for its climate (shown, but not fed back).
        if (!scene.precipitation) {
            scene.precipitation = std::make_shared<const procgen::Precipitation>(*scene.climate, *scene.star_system,
                                                                                 config.precipitation);
        }
        // The clouds of that precipitation, drawn from the planet's seed: the
        // previous ones when nothing they depend on changed.
        if (previous && previous->clouds && previous->precipitation == scene.precipitation &&
            planet_config(previous->settings).tectonics.seed == config.tectonics.seed &&
            same_cloud_params(planet_config(previous->settings).clouds, config.clouds)) {
            scene.clouds = previous->clouds;
        } else {
            scene.clouds = std::make_shared<const procgen::CloudField>(scene.climate, scene.precipitation,
                                                                       config.clouds, config.tectonics.seed);
        }
        build_cloud_layer(scene, previous);
        // The rivers of that precipitation on this planet: the previous ones
        // when the precipitation is the same (then so are the land and sea).
        if (previous && previous->rivers && previous->precipitation == scene.precipitation &&
            same_river_params(previous->rivers->params(), config.rivers)) {
            scene.rivers = previous->rivers;
        } else {
            scene.rivers = std::make_shared<const procgen::Rivers>(scene.planet, scene.climate, scene.precipitation,
                                                                   config.rivers);
        }
        const std::vector<double> rain = rain_field(scene, s.color_mode, 0.0);
        const procgen::VoxelPlanet& planet = *scene.planet;
        const auto& columns = planet.columns();
        // Height of the opaque part of a column (water is drawn opaque).
        auto opaque = [&](const procgen::Column& c) {
            return c.rock_shells + (s.show_water ? c.water_shells : 0u);
        };
        for (std::size_t ci = 0; ci < columns.size(); ++ci) {
            const procgen::Column& col = columns[ci];
            if (((s.octant_mask >> col.surface.id.octant()) & 1u) == 0) continue;
            std::uint32_t lowest_neighbor = opaque(col);
            for (const std::uint32_t n : col.neighbors) lowest_neighbor = std::min(lowest_neighbor, opaque(columns[n]));
            const std::uint32_t top = opaque(col);
            for (std::uint32_t shell = 0; shell < top; ++shell) {
                if (s.shell_filter >= 0 && shell != static_cast<std::uint32_t>(s.shell_filter)) continue;
                // Without a cut or a shell filter only exposed cells can be
                // seen: the top of the column and the sides above the lowest
                // neighbouring column.
                const bool everything = s.cut != HemisphereCut::None || s.shell_filter >= 0;
                if (!everything && shell + 1 != top && shell < lowest_neighbor) continue;
                const auto [ri, ro] = grid.layers().shell_interval(shell);
                SceneCell sc;
                sc.cell = SphorexCell{col.surface.id.with_shell(shell), col.surface.tri, ri, ro};
                sc.column = static_cast<std::uint32_t>(ci);
                sc.color = is_climate_color(s.color_mode)
                               ? climate_cell_color(planet, *scene.climate, ci, shell, 0.0, s.color_mode, rain)
                               : planet_cell_color(planet, col, shell, s.color_mode);
                add_cell(sc, shell);
            }
        }
    }
    for (int b = 0; b < CellId::kNumBaseTriangles && !s.planet; ++b) {
        const int octant = b / CellId::kTrianglesPerOctant;
        if (((s.octant_mask >> octant) & 1u) == 0) continue;
        const std::vector<SphericalTri> tris = subdivide(base_triangle(b), s.depth);
        for (std::uint32_t shell = 0; shell < s.num_shells; ++shell) {
            if (s.shell_filter >= 0 && shell != static_cast<std::uint32_t>(s.shell_filter)) continue;
            const auto [ri, ro] = grid.layers().shell_interval(shell);
            for (std::size_t p = 0; p < tris.size(); ++p) {
                SceneCell sc;
                sc.cell = SphorexCell{CellId::from_base_index(b, s.depth, p, shell), tris[p], ri, ro};
                sc.color = cell_color(sc.cell.id, s.color_mode, s.num_shells);
                add_cell(sc, shell);
            }
        }
    }

    // 2) Pick the largest tessellation that fits the triangle budget.
    auto estimate = [&](int k) {
        std::size_t total = 0;
        for (const SceneCell& c : scene.cells) total += triangles_per_cell(k, c.cell.r_inner > 0.0);
        return total;
    };
    int k = s.tessellation;
    while (k > 1 && estimate(k) > kTriangleBudget) --k;
    scene.tessellation_used = k;

    // 3) Generate the triangle soup with the per-cell display transform.
    const std::size_t estimated = estimate(k);
    scene.positions.reserve(estimated * 9);
    scene.normals.reserve(estimated * 9);
    scene.colors.reserve(estimated * 12);

    MeshOptions options;
    options.tessellation = k;
    for (SceneCell& sc : scene.cells) {
        const MeshData mesh = build_cell_mesh(sc.cell, options);
        sc.first_triangle = scene.triangle_count();
        sc.triangle_count = mesh.triangle_count();
        sc.bound_center = sc.to_display(sc.pivot);
        double bound2 = 0.0;
        for (const std::uint32_t idx : mesh.indices) {
            const Vec3 p = sc.to_display(mesh.positions[idx]);
            const Vec3& n = mesh.normals[idx];
            scene.positions.insert(scene.positions.end(),
                                   {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
            scene.normals.insert(scene.normals.end(),
                                 {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)});
            scene.colors.insert(scene.colors.end(), {sc.color.r, sc.color.g, sc.color.b, sc.color.a});
            bound2 = std::max(bound2, (p - sc.bound_center).length_squared());
        }
        sc.bound_radius = std::sqrt(bound2) * (1.0 + 1e-9) + 1e-12;
    }
    return scene;
}

std::optional<PickResult> pick(const Scene& scene, const Vec3& origin, const Vec3& dir_in) {
    const Vec3 dir = dir_in.normalized();
    std::optional<PickResult> best;
    double best_t = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < scene.cells.size(); ++i) {
        const SceneCell& c = scene.cells[i];
        if (!ray_hits_sphere(origin, dir, c.bound_center, c.bound_radius, best_t)) continue;
        for (std::size_t t = c.first_triangle; t < c.first_triangle + c.triangle_count; ++t) {
            const auto hit = ray_triangle(origin, dir, vertex_at(scene, 3 * t), vertex_at(scene, 3 * t + 1),
                                          vertex_at(scene, 3 * t + 2));
            if (hit && *hit < best_t) {
                best_t = *hit;
                best = PickResult{i, origin + dir * *hit, *hit};
            }
        }
    }
    return best;
}

bool verify_pick(const Scene& scene, const PickResult& hit) {
    const SceneCell& c = scene.cells[hit.cell_index];
    const SphorexCell& cell = c.cell;
    Vec3 p = c.to_cell(hit.point);
    // The hit lies on the cell boundary; move it slightly towards the
    // centroid so the lateral query is unambiguous. The side walls lie in
    // the exact great-circle planes, so this is enough sideways.
    p = p + (c.pivot - p) * 1e-3;
    // Radially the mesh is only a polyhedral approximation: every edge of a
    // cap or a wall that follows an arc is a chord, which dips below its
    // sphere. A hit on the lower edge of a side wall (seen on rough planets,
    // where the walls are exposed) can thus lie just under r_inner, in the
    // shell below, by more than the nudge above moves it. Accept the sag of
    // the tessellation and clamp the radius into the shell.
    const SphericalTri& t = cell.tri;
    const double edge = std::max({angle_between(t.a, t.b), angle_between(t.b, t.c), angle_between(t.c, t.a)});
    // Every point of a flat mesh triangle is within one segment of a vertex
    // on the sphere, so its depth below the sphere is at most r·(1 − cos θ).
    const double segment = edge / static_cast<double>(std::max(1, scene.tessellation_used));
    const double sag = cell.r_outer * (1.0 - std::cos(segment));
    const double eps = 1e-9 * cell.r_outer;
    const double r = p.length();
    if (r <= 0.0 || r < cell.r_inner - sag - eps || r > cell.r_outer + eps) return false;
    const double margin = 1e-3 * (cell.r_outer - cell.r_inner);
    p = p * (std::clamp(r, cell.r_inner + margin, cell.r_outer - margin) / r);
    const ViewSettings& s = scene.settings;
    const auto id = point_to_cell(p, s.depth, s.num_shells, s.radial_mode, s.r_min, s.radius);
    return id && *id == c.cell.id;
}

void append_cell_edges(const SceneCell& sc, int k, std::vector<Vec3>& out) {
    const SphericalTri& t = sc.cell.tri;
    const std::array<std::pair<Vec3, Vec3>, 3> edges = {{{t.a, t.b}, {t.b, t.c}, {t.c, t.a}}};
    auto arc = [&](const Vec3& u, const Vec3& v, double r) {
        for (int s = 0; s < k; ++s) {
            const Vec3 d0 = (static_cast<double>(k - s) * u + static_cast<double>(s) * v).normalized();
            const Vec3 d1 = (static_cast<double>(k - s - 1) * u + static_cast<double>(s + 1) * v).normalized();
            out.push_back(sc.to_display(d0 * r));
            out.push_back(sc.to_display(d1 * r));
        }
    };
    for (const auto& [u, v] : edges) {
        arc(u, v, sc.cell.r_outer);
        if (sc.cell.r_inner > 0.0) arc(u, v, sc.cell.r_inner);
    }
    for (const Vec3& corner : {t.a, t.b, t.c}) {
        out.push_back(sc.to_display(corner * sc.cell.r_inner));
        out.push_back(sc.to_display(corner * sc.cell.r_outer));
    }
}

std::vector<std::string> describe_cell(const SceneCell& sc, const Scene& scene) {
    const CellId id = sc.cell.id;
    const int oct = id.octant();
    const int t = id.base_triangle();
    const auto major = static_cast<std::size_t>(kMajorAxis[static_cast<std::size_t>(t)]);
    const auto middle = static_cast<std::size_t>(kMiddleAxis[static_cast<std::size_t>(t)]);
    const std::size_t minor = 3 - major - middle;

    std::string path;
    for (int level = 1; level <= id.depth(); ++level) path += id.child_at_level(level) ? '1' : '0';
    if (path.empty()) path = "(root)";

    char buf[160];
    std::vector<std::string> lines;
    auto add = [&](const char* fmt, auto... args) {
        std::snprintf(buf, sizeof(buf), fmt, args...);
        lines.emplace_back(buf);
    };
    add("CellId      %s", id.to_string().c_str());
    add("raw         0x%016llx", static_cast<unsigned long long>(id.raw()));
    add("octant      %d  (%cx %cy %cz)", oct, (oct & 1) ? '-' : '+', (oct & 2) ? '-' : '+',
        (oct & 4) ? '-' : '+');
    add("base tri    T%d  (|%c|>=|%c|>=|%c|)  global #%d", t, kAxisName[major], kAxisName[middle],
        kAxisName[minor], id.base_index());
    add("kite / pair K%d / P%d", kite_index(id), pair_index(id));
    add("depth       n=%d  path %s", id.depth(), path.c_str());
    add("shell       %u of %u  [%.5f, %.5f]", id.shell(), scene.settings.num_shells, sc.cell.r_inner,
        sc.cell.r_outer);
    add("volume      %.6e", sc.cell.volume());
    add("solid angle %.6e sr", sc.cell.solid_angle());
    add("outer area  %.6e   inner area %.6e", sc.cell.outer_area(), sc.cell.inner_area());
    const auto ang = sc.cell.tri.angles();
    constexpr double kDeg = 180.0 / kPi;
    add("angles      a %.2f  b %.2f  c %.2f deg", ang[0] * kDeg, ang[1] * kDeg, ang[2] * kDeg);
    add("centroid    (%.4f, %.4f, %.4f)", sc.pivot.x, sc.pivot.y, sc.pivot.z);
    if (scene.planet) {
        const procgen::VoxelPlanet& planet = *scene.planet;
        const procgen::Column& col = planet.columns()[sc.column];
        const procgen::TerrainSample& ts = col.terrain;
        add("material    %s   (cell %.2f .. %.2f km)", procgen::to_string(col.material(id.shell())),
            planet.elevation_of(sc.cell.r_inner), planet.elevation_of(sc.cell.r_outer));
        add("column      elevation %.2f km, sea %.2f km", ts.elevation_km, planet.sea_level_km());
        add("            rock %u + water %u shells", col.rock_shells, col.water_shells);
        add("plate       #%d %s", ts.plate, procgen::to_string(ts.crust));
        add("boundary    %s with #%d (%s), %.0f km", procgen::to_string(ts.boundary), ts.neighbor_plate,
            procgen::to_string(ts.neighbor_crust), ts.boundary_distance_km);
        add("rates       closing %+.2f  shear %.2f", ts.closing_rate, ts.shear_rate);
        if (scene.climate) {
            const procgen::ClimateMap& m = *scene.climate;
            const double temp = m.surface_temperature(scene.color_time_days, sc.column);
            const procgen::ClimateMap::ColumnYear year = m.column_year(sc.column);
            add("climate     lat %+.1f deg, %.1f C now, ice %.0f%%", latitude_of(sc.pivot) * kDeg, temp,
                100.0 * m.ice(scene.color_time_days, sc.column));
            add("            year %.1f C (%.1f .. %.1f), ice %.0f%% of it", year.mean, year.min, year.max,
                100.0 * year.ice_season);
            add("            %s, climate cell %.0f%% land", m.column_is_land(sc.column) ? "land" : "sea",
                100.0 * m.land_fraction(m.column_cell(sc.column)));
            const std::size_t cell = m.column_cell(sc.column);
            if (!m.column_is_land(sc.column)) {
                add("            sea ice %.2f m now", m.sea_ice_thickness(scene.color_time_days, sc.column));
            } else if (scene.glaciation) {
                add("            ice sheet %.0f m, balance %+.2f m/yr", m.land_ice_m(cell),
                    scene.glaciation->balance_m_per_year()[cell]);
            }
            if (scene.precipitation) {
                const procgen::Precipitation& pr = *scene.precipitation;
                const double now = m.column_field(sc.column, pr.precipitation_field(scene.color_time_days));
                const double annual = m.column_field(sc.column, pr.annual_precipitation_m());
                add("rain        %.1f mm/day now, %.2f m/yr (%.0f%% snow)", now, annual,
                    pr.annual_precipitation_m(cell) > 0.0
                        ? 100.0 * pr.annual_snowfall_m(cell) / pr.annual_precipitation_m(cell)
                        : 0.0);
                // Wind of the climate cell now, as speed and the direction it
                // blows from (compass, z = spin axis).
                int k0 = static_cast<int>(std::floor(scene.color_time_days / pr.year_days() * pr.samples_per_year()));
                k0 = ((k0 % pr.samples_per_year()) + pr.samples_per_year()) % pr.samples_per_year();
                const Vec3 w = pr.wind_sample(k0, cell);
                const Vec3 up = sc.pivot.normalized();
                Vec3 east = Vec3{-up.y, up.x, 0.0}.normalized();
                if (east.length_squared() == 0.0) east = {1.0, 0.0, 0.0};
                const Vec3 north = cross(up, east);
                const double from = std::fmod(std::atan2(-dot(w, east), -dot(w, north)) * kDeg + 360.0, 360.0);
                static constexpr const char* kCompass[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
                add("            wind %.1f m/s from %s, soil %.0f%% wet, vapour %.0f mm", w.length(),
                    kCompass[static_cast<int>(std::lround(from / 45.0)) % 8], 100.0 * pr.soil_sample(k0, cell),
                    pr.vapor_sample(k0, cell));
                add("clouds      %.0f%% of the sky now, %.0f%% per year, %.2f mm water",
                    100.0 * m.column_field(sc.column, pr.cloud_cover_field(scene.color_time_days)),
                    100.0 * m.column_field(sc.column, pr.annual_cloud_cover()), pr.cloud_water_sample(k0, cell));
            }
        }
        if (scene.rivers && scene.rivers->kind(sc.column) != procgen::WaterKind::Sea) {
            const procgen::Rivers& rv = *scene.rivers;
            const std::size_t c = sc.column;
            add("water       %s%s, runoff %.2f of %.2f m/yr, %s", procgen::to_string(rv.kind(c)),
                rv.endorheic(c) ? " (closed basin)" : "", rv.runoff_m(c), rv.precipitation_m(c),
                rv.permanent_snow(c) ? "snow all year" : "");
            if (rv.peak_snowpack_m(c) > 0.0) {
                add("            snowpack up to %.0f mm, %.0f%% of the year's water", 1000.0 * rv.peak_snowpack_m(c),
                    rv.precipitation_m(c) > 0.0 ? 100.0 * rv.snowfall_m(c) / rv.precipitation_m(c) : 0.0);
            }
            double lo = rv.discharge_m3s(0, c), hi = lo;
            for (int season = 1; season < rv.seasons(); ++season) {
                lo = std::min(lo, rv.discharge_m3s(season, c));
                hi = std::max(hi, rv.discharge_m3s(season, c));
            }
            add("discharge   %.0f m3/s now, %.0f per year (%.0f..%.0f), %.0f%% snowmelt",
                rv.discharge_at(scene.color_time_days, c), rv.discharge_m3s(c), lo, hi, 100.0 * rv.snowmelt_share(c));
            add("            basin %.0f thousand km2%s", rv.catchment_km2(c) / 1000.0,
                rv.strahler(c) > 0 ? (", Strahler order " + std::to_string(rv.strahler(c))).c_str() : "");
        }
    }
    return lines;
}

}  // namespace sphorex::viewer
