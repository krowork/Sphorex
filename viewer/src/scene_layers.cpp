// Sphorex viewer — what changes with the time: the clouds and their rain, the ice on
// the water and the climate colours.

#include "scene_layers.hpp"

#include "scene_colors.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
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

/// The faces in sight of translucent cells, one run of them [first, end) per
/// column in one colour. `last`: what was built last time, about as large.
void build_runs(const CloudLayer& layer, const terrain::VoxelPlanet& planet,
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

std::optional<CloudUpdate> compute_clouds(const Scene& scene, double t_days, double weather_days) {
    const CloudLayer& layer = scene.cloud_layer;
    if (layer.empty() || !scene.clouds || !scene.planet_cells || scene.planet_cells->cloud_probes().empty()) {
        return std::nullopt;
    }
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const terrain::VoxelPlanet& planet = *scene.planet;
    CloudUpdate update;
    update.t_days = t_days;
    update.weather_days = weather_days;
    update.cells = cells.cloud_cells(t_days, weather_days);
    const auto& [samples, shells, falling] = update.cells;
    std::vector<Rgba> color(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) color[c] = cloud_color(samples[c]);

    build_runs(layer, planet, shells, color, layer, update);

    // The rain under them.
    std::vector<std::array<std::uint32_t, 2>> rain_shells(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) {
        rain_shells[c] = cells.rain_shells(c, falling[c], shells[c]);
        color[c] = falling_color(scene.clouds->local_rain_mm_day(samples[c]), falling[c] == procgen::CellKind::Snow);
    }
    build_runs(layer, planet, rain_shells, color, layer.rain, update.rain);
    return update;
}

void apply_clouds(Scene& scene, CloudUpdate update) {
    scene.planet_cells->set_clouds(update.cells);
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
        const terrain::Column& col = columns[sc.column];
        const bool sea_top = sea_ice && col.water_shells > 0 && shell + 1 == col.rock_shells + col.water_shells;
        if (!sea_top && !is_surface_water(cell_kind(scene, sc.column, shell))) continue;
        set_cell_color(scene, sc, planet_cell_display_color(scene, sc.column, shell, t_days, rain));
        any = true;
    }
    scene.water_time_days = t_days;
    return any;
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
