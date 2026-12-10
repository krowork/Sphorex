// Sphorex viewer — the layers drawn over the planet: clouds, rain, rivers and the
// climate colours that change with time.

#include "scene.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <thread>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

/// Writes a cell's colour into the scene's soup.
void set_cell_color(Scene& scene, SceneCell& sc, Rgba color) {
    sc.color = color;
    const std::size_t first = sc.first_triangle * 12;  // 3 vertices × rgba
    const std::size_t last = (sc.first_triangle + sc.triangle_count) * 12;
    for (std::size_t i = first; i < last; i += 4) {
        scene.colors[i] = color.r;
        scene.colors[i + 1] = color.g;
        scene.colors[i + 2] = color.b;
        scene.colors[i + 3] = color.a;
    }
}

bool is_surface_water(procgen::CellKind kind) {
    return kind == procgen::CellKind::River || kind == procgen::CellKind::Lake || kind == procgen::CellKind::DryLake;
}

/// The faces in sight of translucent cells, one run of them [first, end) per
/// column in one colour. `last`: what was built last time, about as large.
void build_runs(const CloudLayer& layer, const procgen::VoxelPlanet& planet,
                std::span<const std::array<std::uint32_t, 2>> shells, std::span<const Rgba> color,
                const CellSoup& last, CellSoup& out) {
    const RadialLayers& radial = planet.grid().layers();
    out.positions.reserve(last.positions.capacity());
    out.normals.reserve(last.normals.capacity());
    out.colors.reserve(last.colors.capacity());
    const int k = layer.tessellation;
    Rgba rgba{};
    auto emit = [&](const PrismTriangle& p, const PrismTriangle& n) {
        for (std::size_t v = 0; v < 3; ++v) {
            for (const double x : {p[v].x, p[v].y, p[v].z}) out.positions.push_back(static_cast<float>(x));
            for (const double x : {n[v].x, n[v].y, n[v].z}) out.normals.push_back(static_cast<float>(x));
            out.colors.insert(out.colors.end(), {rgba.r, rgba.g, rgba.b, rgba.a});
        }
    };
    const auto& columns = planet.columns();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const auto [first, end] = shells[c];
        if (first >= end) continue;
        const SphericalTri& t = columns[c].surface.tri;
        const Vec3 up = (t.a.normalized() + t.b.normalized() + t.c.normalized()).normalized();
        const Rgba own = color[c];
        rgba = own;
        spherical_cap(t, radial.boundary(end), k, true, emit);
        spherical_cap(t, radial.boundary(first), k, false, emit);
        for (std::size_t e = 0; e < 3; ++e) {
            const auto [p0, q0] = t.edge(static_cast<int>(e));
            const Vec3 p = p0.normalized(), q = q0.normalized();
            const Vec3 n = wall_normal(p, q, up);
            auto wall = [&](std::uint32_t lo, std::uint32_t hi, std::uint8_t alpha) {
                if (lo >= hi || alpha == 0) return;
                rgba = {own.r, own.g, own.b, alpha};
                spherical_wall(p, q, radial.boundary(lo), radial.boundary(hi), n, k, emit);
            };
            const std::uint32_t nb = layer.across[c][e];
            const auto [nf, ne] = shells[nb];
            if (nf >= ne) {
                wall(first, end, own.a);
                continue;
            }
            // Where both columns have a run the wall shows how much more
            // opaque this one is; above and below the other's, all of it.
            const std::uint8_t step = static_cast<std::uint8_t>(std::max(0, own.a - color[nb].a));
            wall(std::max(first, nf), std::min(end, ne), step);
            wall(first, std::min(end, nf), own.a);
            wall(std::max(first, ne), end, own.a);
        }
    }
}

}  // namespace

void build_cloud_layer(Scene& scene, const Scene* previous) {
    const ViewSettings& s = scene.settings;
    CloudLayer& layer = scene.cloud_layer;
    const int depth = s.depth;  // the planet's columns
    const int k = useful_tessellation(depth, std::min(s.tessellation, CloudLayer::kMaxTessellation));
    const bool same_mesh = previous && !previous->cloud_layer.empty() && previous->cloud_layer.depth == depth &&
                           previous->cloud_layer.tessellation == k && previous->climate &&
                           previous->climate->mesh_depth() == scene.climate->mesh_depth();
    if (same_mesh) {
        layer = previous->cloud_layer;
        layer.t_days = std::numeric_limits<double>::quiet_NaN();
        layer.weather_days = layer.t_days;
        return;
    }
    layer = CloudLayer{};
    layer.depth = depth;
    layer.tessellation = k;
    const auto& columns = scene.planet->columns();
    layer.across.resize(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) layer.across[c] = columns[c].neighbors;  // edge_neighbors()
}

bool clouds_fit(const ViewSettings& s) {
    return s.planet && s.cut == HemisphereCut::None && s.explode == 0.0 && s.shrink == 1.0 && s.shell_filter < 0 &&
           s.octant_mask == 0xFF;
}

/// Opacity (of 255) of the thickest clouds; the ground still shows through.
constexpr double kCloudOpacity = 190.0;

Rgba cloud_color(const procgen::CloudField::Sample& sample) {
    // Rain clouds are thicker and a little greyer.
    const double grey = 1.0 - 0.14 * (1.0 - std::exp(-std::max(0.0, sample.rain_mm_day) / 8.0));
    // Thin clouds and edges let more of the ground through than the cores.
    const double veil = 0.2 + 0.4 * std::clamp(sample.thickness, 0.0, 2.0);
    auto channel = [&](double c) { return static_cast<std::uint8_t>(std::lround(c * grey)); };
    return {channel(246.0), channel(247.0), channel(252.0),
            static_cast<std::uint8_t>(std::lround(kCloudOpacity * veil * std::clamp(sample.cover, 0.0, 1.0)))};
}

Rgba falling_color(double mm_per_day, bool snow) {
    const double hard = 1.0 - std::exp(-std::max(0.0, mm_per_day) / 15.0);
    const auto alpha = static_cast<std::uint8_t>(std::lround(90.0 + 120.0 * hard));
    return snow ? Rgba{206, 226, 255, alpha} : Rgba{104, 150, 255, alpha};
}

std::optional<CloudUpdate> compute_clouds(const Scene& scene, double t_days, double weather_days) {
    const CloudLayer& layer = scene.cloud_layer;
    if (layer.empty() || !scene.clouds || !scene.planet_cells || scene.planet_cells->cloud_probes().empty()) {
        return std::nullopt;
    }
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const procgen::CloudField& clouds = *scene.clouds;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const procgen::CloudField::Frame frame = clouds.frame(t_days, weather_days);

    // Sample the clouds over each column: each is independent, so split
    // them over a few threads. Then find the air cells they take.
    const auto& probes = cells.cloud_probes();
    CloudUpdate update;
    update.t_days = t_days;
    update.weather_days = weather_days;
    std::vector<procgen::CloudField::Sample>& samples = update.samples;
    samples.resize(probes.size());
    auto run = [&](std::size_t from, std::size_t to) {
        for (std::size_t c = from; c < to; ++c) samples[c] = clouds.sample(probes[c], frame);
    };
    const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 8);
    const std::size_t chunk = (samples.size() + threads - 1) / threads;
    std::vector<std::thread> pool;
    for (std::size_t from = chunk; from < samples.size(); from += chunk) {
        pool.emplace_back(run, from, std::min(samples.size(), from + chunk));
    }
    run(0, std::min(samples.size(), chunk));
    for (std::thread& th : pool) th.join();
    update.shells = cells.place_clouds(samples);
    update.falling = cells.place_rain(samples, update.shells, t_days);
    std::vector<Rgba> color(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) color[c] = cloud_color(samples[c]);

    build_runs(layer, planet, update.shells, color, layer, update);

    // The rain under them.
    std::vector<std::array<std::uint32_t, 2>> rain_shells(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) {
        rain_shells[c] = cells.rain_shells(c, update.falling[c], update.shells[c]);
        color[c] = falling_color(clouds.local_rain_mm_day(samples[c]), update.falling[c] == procgen::CellKind::Snow);
    }
    build_runs(layer, planet, rain_shells, color, layer.rain, update.rain);
    return update;
}

void apply_clouds(Scene& scene, CloudUpdate update) {
    scene.planet_cells->set_clouds(update.samples, update.shells, update.falling);
    CloudLayer& layer = scene.cloud_layer;
    static_cast<CellSoup&>(layer) = std::move(static_cast<CellSoup&>(update));
    layer.rain = std::move(update.rain);
    layer.t_days = update.t_days;
    layer.weather_days = update.weather_days;
}

void clear_clouds(Scene& scene) {
    if (scene.planet_cells) scene.planet_cells->clear_clouds();
    scene.cloud_layer.t_days = std::numeric_limits<double>::quiet_NaN();
    scene.cloud_layer.weather_days = scene.cloud_layer.t_days;
}

bool update_clouds(Scene& scene, double t_days, double weather_days) {
    std::optional<CloudUpdate> update = compute_clouds(scene, t_days, weather_days);
    if (!update) return false;
    apply_clouds(scene, std::move(*update));
    return true;
}

bool rivers_fit(const ViewSettings& s) { return s.planet && s.show_rivers && s.depth >= kRiverMinDepth; }

procgen::CellKind cell_kind(const Scene& scene, std::size_t column, std::uint32_t shell) {
    return scene.planet_cells->kind(column, shell);
}

bool drawn_solid(const ViewSettings& settings, procgen::CellKind kind) {
    if (kind == procgen::CellKind::Sea || kind == procgen::CellKind::SeaIce) return settings.show_water;
    return procgen::info(kind).opaque;
}

Rgba water_cell_color(const Scene& scene, std::size_t column, procgen::CellKind kind, double t_days, Rgba fallback) {
    if (kind == procgen::CellKind::IceSheet) return {214, 230, 248, 255};
    if (kind == procgen::CellKind::SeaIce) return {236, 243, 250, 255};
    if (!is_surface_water(kind) || !scene.rivers) return fallback;
    const bool frozen = scene.climate && scene.climate->surface_temperature(t_days, column) < -2.0;
    switch (kind) {
        case procgen::CellKind::River: return river_color(scene.rivers->snowmelt_share(column), frozen);
        case procgen::CellKind::Lake: return frozen ? river_color(0.0, true) : Rgba{38, 104, 178, 255};
        default: return {226, 216, 190, 255};  // salt of a dry lake bed
    }
}

Rgba planet_cell_display_color(const Scene& scene, std::size_t column, std::uint32_t shell, double t_days,
                               std::span<const double> rain) {
    const procgen::VoxelPlanet& planet = *scene.planet;
    const ColorMode mode = scene.settings.color_mode;
    const Rgba base = is_climate_color(mode) && scene.climate
                          ? climate_cell_color(planet, *scene.climate, column, shell, t_days, mode, rain,
                                               storm_effect(scene, column))
                          : planet_cell_color(planet, planet.columns()[column], shell, mode);
    // Rivers, lakes and ice show over every colour mode.
    return water_cell_color(scene, column, cell_kind(scene, column, shell), t_days, base);
}

bool update_water(Scene& scene, double t_days) {
    if (!scene.planet_cells) return false;
    procgen::PlanetCells& cells = *scene.planet_cells;
    const bool sea_ice = cells.climate() != nullptr;
    if (!sea_ice && !(scene.rivers && rivers_fit(scene.settings))) return false;
    if (sea_ice) cells.set_sea_ice(t_days);
    // The rivers and lakes, and the top of the sea (it freezes and thaws).
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    const auto& columns = scene.planet->columns();
    bool any = false;
    for (SceneCell& sc : scene.cells) {
        const std::uint32_t shell = sc.cell.id.shell();
        const procgen::Column& col = columns[sc.column];
        const bool sea_top = sea_ice && col.water_shells > 0 && shell + 1 == col.rock_shells + col.water_shells;
        if (!sea_top && !is_surface_water(cell_kind(scene, sc.column, shell))) continue;
        set_cell_color(scene, sc, planet_cell_display_color(scene, sc.column, shell, t_days, rain));
        any = true;
    }
    scene.water_time_days = t_days;
    return any;
}

StormEffect storm_effect(const Scene& scene, std::size_t column) {
    if (!scene.weather || !scene.planet_cells || scene.planet_cells->cloud_probes().empty()) return {};
    const procgen::CloudField::Probe& at = scene.planet_cells->cloud_probes()[column];
    return {procgen::CloudField::at(at, scene.weather->rain), procgen::CloudField::at(at, scene.weather->warmth_k)};
}

void set_moment(Scene& scene, double t_days, std::optional<double> weather_days) {
    scene.color_time_days = t_days;
    scene.weather.reset();
    if (weather_days && scene.clouds && scene.clouds->params().storms > 0) {
        scene.weather = scene.clouds->weather(t_days, *weather_days);
    }
}

bool recolor_climate(Scene& scene, double t_days, std::optional<double> weather_days) {
    set_moment(scene, t_days, weather_days);
    if (!is_climate_color(scene.settings.color_mode) || !scene.planet || !scene.climate) return false;
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    for (SceneCell& sc : scene.cells) {
        set_cell_color(scene, sc, planet_cell_display_color(scene, sc.column, sc.cell.id.shell(), t_days, rain));
    }
    return true;
}

}  // namespace sphorex::viewer
