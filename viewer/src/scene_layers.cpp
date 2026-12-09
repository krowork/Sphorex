// Sphorex viewer — the layers drawn over the planet: clouds, rivers and the
// climate colours that change with time.

#include "scene.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr std::uint32_t kNoColumn = 0xFFFFFFFFu;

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

}  // namespace

void build_cloud_layer(Scene& scene, const Scene* previous) {
    const ViewSettings& s = scene.settings;
    CloudLayer& layer = scene.cloud_layer;
    const int depth = s.depth;  // the planet's columns
    const int k = std::clamp(s.tessellation, 1, CloudLayer::kMaxTessellation);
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
    layer.probes.reserve(columns.size());
    layer.across.resize(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const SphericalTri& t = columns[c].surface.tri;
        layer.probes.push_back(scene.clouds->probe(t.vertex_centroid().normalized()));
        // The neighbour sharing each edge (both of its corners).
        const std::array<std::pair<Vec3, Vec3>, 3> edges{std::pair{t.a, t.b}, std::pair{t.b, t.c}, std::pair{t.c, t.a}};
        for (std::size_t e = 0; e < 3; ++e) {
            layer.across[c][e] = kNoColumn;
            for (const std::uint32_t n : columns[c].neighbors) {
                const SphericalTri& u = columns[n].surface.tri;
                int shared = 0;
                for (const Vec3& v : {u.a, u.b, u.c}) {
                    shared += (v - edges[e].first).length() < 1e-9 || (v - edges[e].second).length() < 1e-9;
                }
                if (shared == 2) layer.across[c][e] = n;
            }
        }
    }
    layer.shells.assign(columns.size(), {0u, 0u});
}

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
    if (layer.empty() || !scene.clouds || !scene.planet) return false;
    const procgen::CloudField& clouds = *scene.clouds;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const RadialLayers& radial = planet.grid().layers();
    const std::uint32_t num_shells = radial.num_shells();
    const procgen::CloudField::Frame frame = clouds.frame(t_days, weather_days);

    // The clouds over each column: their cells and colour. Each column is
    // independent: split them over a few threads.
    const double sea_km = planet.sea_level_km();
    auto shell_at = [&](double km) {
        const double r = std::clamp(planet.radius_of(km), radial.r_min(), radial.r_max());
        return std::min(radial.shell_of(r).value_or(num_shells - 1), num_shells - 1);
    };
    const std::uint32_t base = shell_at(sea_km + clouds.params().base_km);
    std::vector<Rgba> color(layer.probes.size());
    auto run = [&](std::size_t from, std::size_t to) {
        for (std::size_t c = from; c < to; ++c) {
            const procgen::CloudField::Sample sample = clouds.sample(layer.probes[c], frame);
            color[c] = cloud_color(sample);
            if (sample.cover < CloudLayer::kMinCover) {
                layer.shells[c] = {0u, 0u};
                continue;
            }
            const std::uint32_t first = std::max(base, opaque_shells(scene, c));
            const std::uint32_t end = shell_at(sea_km + clouds.cloud_top_km(sample)) + 1;
            layer.shells[c] = first < end ? std::array{first, end} : std::array{0u, 0u};
        }
    };
    const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 8);
    const std::size_t chunk = (color.size() + threads - 1) / threads;
    std::vector<std::thread> pool;
    for (std::size_t from = chunk; from < color.size(); from += chunk) {
        pool.emplace_back(run, from, std::min(color.size(), from + chunk));
    }
    run(0, std::min(color.size(), chunk));
    for (std::thread& th : pool) th.join();

    // Only the faces in sight: each column's clouds are one run of cells.
    layer.positions.clear();
    layer.normals.clear();
    layer.colors.clear();
    const int k = layer.tessellation;
    Rgba rgba{};
    auto emit = [&](const PrismTriangle& p, const PrismTriangle& n) {
        for (std::size_t v = 0; v < 3; ++v) {
            for (const double x : {p[v].x, p[v].y, p[v].z}) layer.positions.push_back(static_cast<float>(x));
            for (const double x : {n[v].x, n[v].y, n[v].z}) layer.normals.push_back(static_cast<float>(x));
            layer.colors.insert(layer.colors.end(), {rgba.r, rgba.g, rgba.b, rgba.a});
        }
    };
    const auto& columns = planet.columns();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const auto [first, end] = layer.shells[c];
        if (first >= end) continue;
        const SphericalTri& t = columns[c].surface.tri;
        const Vec3 a = t.a.normalized(), b = t.b.normalized(), cc = t.c.normalized();
        const Vec3 up = (a + b + cc).normalized();
        const Rgba own = color[c];
        rgba = own;
        spherical_cap(t, radial.boundary(end), k, true, emit);
        spherical_cap(t, radial.boundary(first), k, false, emit);
        const std::array<std::pair<Vec3, Vec3>, 3> edges{std::pair{a, b}, std::pair{b, cc}, std::pair{cc, a}};
        for (std::size_t e = 0; e < 3; ++e) {
            const auto& [p, q] = edges[e];
            const Vec3 n = wall_normal(p, q, up);
            auto wall = [&](std::uint32_t lo, std::uint32_t hi, std::uint8_t alpha) {
                if (lo >= hi || alpha == 0) return;
                rgba = {own.r, own.g, own.b, alpha};
                spherical_wall(p, q, radial.boundary(lo), radial.boundary(hi), n, k, emit);
            };
            const std::uint32_t nb = layer.across[c][e];
            const auto [nf, ne] = nb == kNoColumn ? std::array{0u, 0u} : layer.shells[nb];
            if (nf >= ne) {
                wall(first, end, own.a);
                continue;
            }
            // Where both columns have clouds the wall shows how much cloudier
            // this one is; above and below the other's clouds, all of it.
            const std::uint8_t step = static_cast<std::uint8_t>(std::max(0, own.a - color[nb].a));
            wall(std::max(first, nf), std::min(end, ne), step);
            wall(first, std::min(end, nf), own.a);
            wall(std::max(first, ne), end, own.a);
        }
    }
    layer.t_days = t_days;
    layer.weather_days = weather_days;
    return true;
}

bool rivers_fit(const ViewSettings& s) { return s.planet && s.show_rivers && s.depth >= kRiverMinDepth; }

procgen::CellKind cell_kind(const Scene& scene, std::size_t column, std::uint32_t shell) {
    if (scene.rivers && rivers_fit(scene.settings)) return scene.rivers->cell_kind(column, shell);
    switch (scene.planet->columns()[column].material(shell)) {
        case procgen::Material::Rock: return procgen::CellKind::Rock;
        case procgen::Material::Water: return procgen::CellKind::Sea;
        default: return procgen::CellKind::Air;
    }
}

std::uint32_t opaque_shells(const Scene& scene, std::size_t column) {
    const procgen::Column& col = scene.planet->columns()[column];
    std::uint32_t shells = col.rock_shells + (scene.settings.show_water ? col.water_shells : 0u);
    if (scene.rivers && rivers_fit(scene.settings)) shells += scene.rivers->lake_shells(column);
    return shells;
}

Rgba water_cell_color(const Scene& scene, std::size_t column, procgen::CellKind kind, double t_days, Rgba fallback) {
    if (!is_surface_water(kind) || !scene.rivers) return fallback;
    const bool frozen = scene.climate && scene.climate->surface_temperature(t_days, column) < -2.0;
    switch (kind) {
        case procgen::CellKind::River: return river_color(scene.rivers->snowmelt_share(column), frozen);
        case procgen::CellKind::Lake: return frozen ? river_color(0.0, true) : Rgba{38, 104, 178, 255};
        default: return {226, 216, 190, 255};  // salt of a dry lake bed
    }
}

bool update_rivers(Scene& scene, double t_days) {
    if (!scene.rivers || !scene.planet || !rivers_fit(scene.settings)) return false;
    bool any = false;
    for (SceneCell& sc : scene.cells) {
        const procgen::CellKind kind = cell_kind(scene, sc.column, sc.cell.id.shell());
        if (!is_surface_water(kind)) continue;
        set_cell_color(scene, sc, water_cell_color(scene, sc.column, kind, t_days, sc.color));
        any = true;
    }
    scene.river_time_days = t_days;
    return any;
}

bool recolor_climate(Scene& scene, double t_days) {
    if (!is_climate_color(scene.settings.color_mode) || !scene.planet || !scene.climate) return false;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    for (SceneCell& sc : scene.cells) {
        const std::uint32_t shell = sc.cell.id.shell();
        const Rgba color =
            climate_cell_color(planet, *scene.climate, sc.column, shell, t_days, scene.settings.color_mode, rain);
        set_cell_color(scene, sc, water_cell_color(scene, sc.column, cell_kind(scene, sc.column, shell), t_days, color));
    }
    scene.color_time_days = t_days;
    return true;
}

}  // namespace sphorex::viewer
