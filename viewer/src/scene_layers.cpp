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
    layer.across.resize(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const SphericalTri& t = columns[c].surface.tri;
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
    if (layer.empty() || !scene.clouds || !scene.planet_cells || scene.planet_cells->cloud_probes().empty()) {
        return false;
    }
    procgen::PlanetCells& cells = *scene.planet_cells;
    const procgen::CloudField& clouds = *scene.clouds;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const RadialLayers& radial = planet.grid().layers();
    const procgen::CloudField::Frame frame = clouds.frame(t_days, weather_days);

    // Sample the clouds over each column: each is independent, so split
    // them over a few threads. Then they take over the air cells.
    const auto& probes = cells.cloud_probes();
    std::vector<procgen::CloudField::Sample> samples(probes.size());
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
    cells.set_clouds(samples);
    std::vector<Rgba> color(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) color[c] = cloud_color(samples[c]);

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
        const auto [first, end] = cells.cloud_shells(c);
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
            const auto [nf, ne] = nb == kNoColumn ? std::array{0u, 0u} : cells.cloud_shells(nb);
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
                          ? climate_cell_color(planet, *scene.climate, column, shell, t_days, mode, rain)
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

bool recolor_climate(Scene& scene, double t_days) {
    if (!is_climate_color(scene.settings.color_mode) || !scene.planet || !scene.climate) return false;
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    for (SceneCell& sc : scene.cells) {
        set_cell_color(scene, sc, planet_cell_display_color(scene, sc.column, sc.cell.id.shell(), t_days, rain));
    }
    scene.color_time_days = t_days;
    return true;
}

}  // namespace sphorex::viewer
