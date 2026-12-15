// Sphorex Viewer — what changes with the time: the clouds and their rain, the ice on
// the water and the climate colours.

#include "scene_layers.hpp"

#include "scene_colors.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <future>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

/// The storms of a moment, if it has any.
std::optional<clouds::CloudField::Weather> weather_at(const Scene& scene, double t_days,
                                                       std::optional<double> weather_days) {
    if (!weather_days || !scene.models.clouds || scene.models.clouds->params().storms <= 0) return std::nullopt;
    return scene.models.clouds->weather(t_days, *weather_days);
}

/// Adds to `out` the faces in sight of translucent cells, one run of them
/// [first, end) per column in one colour, by blocks. `across`: the columns'
/// neighbours, and `numbered_from`: the number of the first column, as
/// CloudFace::column. `snow`: of the rain and snow, whether each column's is
/// snow (1) or rain (0) (empty: clouds, without streaks). `last`: those listed
/// last time, about as many.
void list_faces(std::span<const std::array<std::uint32_t, 3>> across, std::size_t numbered_from,
                std::span<const std::array<std::uint32_t, 2>> shells, std::span<const Rgba> color,
                std::span<const std::uint8_t> snow, const CloudFaces& last, CloudFaces& out) {
    const bool falling = !snow.empty();
    out.caps.reserve(last.caps.capacity());
    out.walls.reserve(last.walls.capacity());
    const std::size_t block_columns = cloud_block_columns(shells.size());
    out.blocks.reserve(last.blocks.size());
    // A block of these columns: not the one before, of others.
    bool first_block = true;
    auto close_block = [&] {
        if (first_block) return;
        out.blocks.back().caps_end = static_cast<std::uint32_t>(out.caps.size());
        out.blocks.back().walls_end = static_cast<std::uint32_t>(out.walls.size());
    };
    for (std::size_t c = 0; c < shells.size(); ++c) {
        if (c % block_columns == 0) {
            close_block();
            out.blocks.emplace_back();
            first_block = false;
        }
        const auto [first, end] = shells[c];
        if (first >= end) continue;
        CloudFaces::Block& block = out.blocks.back();
        block.first = std::min(block.first, static_cast<std::uint8_t>(first));
        block.end = std::max(block.end, static_cast<std::uint8_t>(end));
        const Rgba own = color[c];
        // The streaks of the rain's walls, as opaque as half the rain.
        const std::uint8_t streaks =
            falling ? static_cast<std::uint8_t>((snow[c] ? CloudFace::kSnow : 0) |
                                                std::min<int>(CloudFace::kMaxStreaks, std::max(1, own.a / 2)))
                    : 0;
        auto face = [&](std::size_t side, std::uint32_t lo, std::uint32_t hi, std::uint8_t alpha, std::uint8_t with) {
            return CloudFace{static_cast<float>(numbered_from + c), {own.r, own.g, own.b, alpha},
                             static_cast<std::uint8_t>(side),
                             static_cast<std::uint8_t>(lo), static_cast<std::uint8_t>(hi), with,
                             {own.r, own.g, own.b, alpha}};
        };
        out.caps.push_back(face(0, first, end, own.a, 0));
        for (std::size_t e = 0; e < 3; ++e) {
            // A wall with streaks is listed even where it lets all through.
            auto wall = [&](std::uint32_t lo, std::uint32_t hi, std::uint8_t alpha, bool streaked = false) {
                // (With the least colour: a face that is there has some, see CloudFace::before.)
                if (lo < hi && (alpha > 0 || streaked)) {
                    out.walls.push_back(face(e, lo, hi, std::max<std::uint8_t>(alpha, streaked ? 1 : 0), streaks));
                }
            };
            const std::uint32_t nb = across[c][e];
            const auto [nf, ne] = shells[nb];
            if (nf >= ne) {
                wall(first, end, own.a);
                continue;
            }
            // Where both columns have a run the wall shows how much more
            // opaque this one is; above and below the other's, all of it.
            const std::uint8_t step = static_cast<std::uint8_t>(std::max(0, own.a - color[nb].a));
            // Between two columns of rain the heavier one has the wall, or the
            // first one when they are alike: it is drawn once.
            const bool heavier = own.a > color[nb].a || (own.a == color[nb].a && c < nb);
            wall(std::max(first, nf), std::min(end, ne), step, falling && heavier);
            wall(first, std::min(end, nf), own.a);
            wall(std::max(first, ne), end, own.a);
        }
    }
    close_block();
}

/// Lists the faces of translucent cells over the planet's columns, as
/// list_faces(), and then over the columns of each coarse level, from those
/// of their representatives, their shells grouped as the width of its cells
/// lets them be (shell_stride(), as its ground).
template <class Shells>
void list_all_faces(const CloudLayer& layer, const RadialLayers& layers, const Shells& shells,
                    std::span<const Rgba> color, std::span<const std::uint8_t> snow, const CloudFaces& last,
                    CloudFaces& out) {
    list_faces(layer.mesh->across, 0, shells, color, snow, last, out);
    if (!layer.mesh->coarse) return;
    std::size_t numbered_from = layer.mesh->across.size();
    std::vector<std::array<std::uint32_t, 2>> coarse_shells;
    std::vector<Rgba> coarse_color;
    std::vector<std::uint8_t> coarse_snow;
    for (const CoarseLevel& level : *layer.mesh->coarse) {
        coarse_shells.resize(level.size());
        coarse_color.resize(level.size());
        coarse_snow.resize(snow.empty() ? 0 : level.size());
        // As wide as a square of their area.
        const double cell = std::sqrt(4.0 * kPi / static_cast<double>(level.size())) * layers.r_max();
        const std::uint32_t stride = shell_stride(layers, cell);
        for (std::size_t j = 0; j < level.size(); ++j) {
            const std::size_t c = level.representative(j);
            coarse_shells[j] = group_shells(layers, shells[c][0], shells[c][1], stride);
            coarse_color[j] = color[c];
            if (!snow.empty()) coarse_snow[j] = snow[c];
        }
        list_faces(level.across, numbered_from, coarse_shells, coarse_color, coarse_snow, last, out);
        numbered_from += level.size();
    }
}

constexpr Rgba clear(Rgba color) { return {color.r, color.g, color.b, 0}; }

/// Adds the faces `to`, fading from the faces `from`, both by column: those
/// that both have change colour, and the rest appear or go away. `block`: the
/// one they are in.
void fade_faces(std::span<const CloudFace> from, std::span<const CloudFace> to, std::vector<CloudFace>& out,
                CloudFaces::Block& block) {
    std::size_t f = 0, t = 0;
    while (f < from.size() || t < to.size()) {
        const float column = f == from.size()   ? to[t].column
                             : t == to.size() ? from[f].column
                                              : std::min(from[f].column, to[t].column);
        const std::size_t first = out.size();
        for (; t < to.size() && to[t].column == column; ++t) {
            out.push_back(to[t]);
            out.back().before = clear(to[t].color);
        }
        const std::size_t end = out.size();
        for (; f < from.size() && from[f].column == column; ++f) {
            CloudFace face = from[f];
            if (face.color.a == 0) continue;  // gone already
            std::size_t same = first;
            while (same < end && (out[same].side != face.side || out[same].first != face.first ||
                                  out[same].end != face.end)) {
                ++same;
            }
            if (same < end) {
                out[same].before = face.color;
                continue;
            }
            face.before = face.color;
            face.color = clear(face.color);
            out.push_back(face);
            block.first = std::min(block.first, face.first);
            block.end = std::max(block.end, face.end);
        }
    }
}

/// Makes the faces fade from those shown before them.
void fade_from(const CloudFaces& last, CloudFaces& faces) {
    if (last.blocks.size() != faces.blocks.size()) return;
    CloudFaces out;
    out.caps.reserve(std::max(last.caps.capacity(), faces.caps.size()));
    out.walls.reserve(std::max(last.walls.capacity(), faces.walls.size()));
    out.blocks = faces.blocks;
    CloudFaces::Block from, to;  // the ones before
    auto part = [](const std::vector<CloudFace>& all, std::uint32_t first, std::uint32_t end) {
        return std::span(all).subspan(first, end - first);
    };
    for (std::size_t b = 0; b < out.blocks.size(); ++b) {
        const CloudFaces::Block& was = last.blocks[b];
        const CloudFaces::Block& is = faces.blocks[b];
        CloudFaces::Block& block = out.blocks[b];
        fade_faces(part(last.caps, from.caps_end, was.caps_end), part(faces.caps, to.caps_end, is.caps_end), out.caps,
                   block);
        fade_faces(part(last.walls, from.walls_end, was.walls_end), part(faces.walls, to.walls_end, is.walls_end),
                   out.walls, block);
        block.caps_end = static_cast<std::uint32_t>(out.caps.size());
        block.walls_end = static_cast<std::uint32_t>(out.walls.size());
        from = was;
        to = is;
    }
    faces = std::move(out);
}

}  // namespace

void build_cloud_layer(Scene& scene, const Scene* previous) {
    const ViewSettings& s = scene.settings;
    CloudLayer& layer = scene.cloud_layer;
    const int depth = s.depth;  // the planet's columns
    const int k = useful_tessellation(depth, std::min(s.tessellation, CloudMesh::kMaxTessellation));
    const bool same_mesh = previous && !previous->cloud_layer.empty() && previous->cloud_layer.mesh->depth == depth &&
                           previous->cloud_layer.mesh->tessellation == k && previous->models.climate &&
                           previous->models.climate.map().mesh_depth() == scene.models.climate.map().mesh_depth();
    if (same_mesh) {
        layer = previous->cloud_layer;
        layer.t_days = std::numeric_limits<double>::quiet_NaN();
        layer.weather_days = layer.t_days;
    } else {
        layer = CloudLayer{};
    }
    // The coarse levels, of the same tessellation: they share the GPU's triangles.
    std::vector<int> depths;
    if (clouds_fit(s)) {
        for (const int d : coarse_depths(depth)) {
            if (useful_tessellation(d, std::min(s.tessellation, CloudMesh::kMaxTessellation)) == k) depths.push_back(d);
        }
    }
    auto same_depths = [&](const std::shared_ptr<const std::vector<CoarseLevel>>& levels) {
        return levels ? std::ranges::equal(*levels, depths, {}, &CoarseLevel::depth) : depths.empty();
    };
    const std::vector<std::size_t> columns_before = layer.mesh ? layer.mesh->level_columns() : std::vector<std::size_t>{};
    if (!layer.mesh || !same_depths(layer.mesh->coarse)) {
        // A new mesh, which keeps what it can of the one before.
        auto mesh = std::make_shared<CloudMesh>();
        if (layer.mesh) {
            *mesh = *layer.mesh;
        } else {
            mesh->depth = depth;
            mesh->tessellation = k;
            const auto& columns = scene.models.planet->columns();
            mesh->across.resize(columns.size());
            for (std::size_t c = 0; c < columns.size(); ++c) mesh->across[c] = columns[c].neighbors;  // edge_neighbors()
        }
        if (depths.empty()) {
            mesh->coarse.reset();
        } else if (!same_depths(mesh->coarse)) {
            auto levels = std::make_shared<std::vector<CoarseLevel>>();
            for (const int d : depths) levels->push_back(coarse_level(d, depth));
            mesh->coarse = std::move(levels);
        }
        layer.mesh = std::move(mesh);
    }
    // The faces of the clouds before are over other columns: none until update_clouds().
    if (layer.mesh->level_columns() != columns_before) {
        static_cast<CloudFaces&>(layer) = {};
        layer.rain = {};
        layer.high = {};
    }
}

std::optional<CloudUpdate> compute_clouds(const Scene& scene, double t_days, double weather_days, bool fade) {
    const CloudLayer& layer = scene.cloud_layer;
    if (layer.empty() || !scene.models.clouds || !scene.planet_cells || scene.planet_cells->cloud_probes().empty()) {
        return std::nullopt;
    }
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const RadialLayers& grid_layers = scene.models.planet->grid().layers();
    CloudUpdate update;
    update.t_days = t_days;
    update.weather_days = weather_days;
    update.cells = cells.cloud_cells(t_days, weather_days);
    const auto& [samples, shells, falling, high] = update.cells;
    fade = fade && !std::isnan(layer.t_days);

    // The rain under them, on a thread of its own: neither reads the other's
    // faces.
    std::future<void> rain = std::async(std::launch::async, [&] {
        std::vector<Rgba> color(samples.size());
        std::vector<std::array<std::uint32_t, 2>> rain_shells(samples.size());
        std::vector<std::uint8_t> is_snow(samples.size());
        for (std::size_t c = 0; c < samples.size(); ++c) {
            rain_shells[c] = cells.rain_shells(c, falling[c], shells[c]);
            const bool snow = falling[c] == procgen::CellKind::Snow;
            color[c] = falling_color(scene.models.clouds->genera().local_rain_mm_day(samples[c]), snow);
            is_snow[c] = snow ? 1 : 0;
        }
        list_all_faces(layer, grid_layers, rain_shells, color, is_snow, layer.rain, update.rain);
        if (fade) fade_from(layer.rain, update.rain);
    });

    std::vector<Rgba> color(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) {
        if (shells[c][0] >= shells[c][1]) continue;
        const clouds::CloudGenus genus = scene.models.clouds->genera().genus(samples[c]);
        color[c] = cloud_color(samples[c], genus);
        ++update.genera[static_cast<std::size_t>(genus)];
    }
    list_all_faces(layer, grid_layers, shells, color, {}, layer, update);
    if (fade) fade_from(layer, update);

    std::vector<Rgba> high_color(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) {
        if (high[c][0] >= high[c][1]) continue;
        const clouds::CloudGenus genus = scene.models.clouds->genera().high_genus(samples[c]);
        high_color[c] = high_cloud_color(samples[c], genus);
        ++update.genera[static_cast<std::size_t>(genus)];
    }
    list_all_faces(layer, grid_layers, high, high_color, {}, layer.high, update.high);
    if (fade) fade_from(layer.high, update.high);
    rain.get();
    return update;
}

CloudUpdate apply_clouds(Scene& scene, CloudUpdate update) {
    update.cells = scene.planet_cells->set_clouds(std::move(update.cells));
    CloudLayer& layer = scene.cloud_layer;
    std::swap(static_cast<CloudFaces&>(layer), static_cast<CloudFaces&>(update));
    std::swap(layer.rain, update.rain);
    std::swap(layer.high, update.high);
    std::swap(layer.genera, update.genera);
    std::swap(layer.t_days, update.t_days);
    std::swap(layer.weather_days, update.weather_days);
    return update;
}

void clear_clouds(Scene& scene) {
    if (scene.planet_cells) scene.planet_cells->clear_clouds();
    scene.cloud_layer.genera = {};
    scene.cloud_layer.t_days = std::numeric_limits<double>::quiet_NaN();
    scene.cloud_layer.weather_days = scene.cloud_layer.t_days;
}

bool update_clouds(Scene& scene, double t_days, double weather_days) {
    std::optional<CloudUpdate> update = compute_clouds(scene, t_days, weather_days);
    if (!update) return false;
    apply_clouds(scene, std::move(*update));
    return true;
}

std::optional<ColorUpdate> compute_water(const Scene& scene, double t_days) {
    if (!scene.planet_cells) return std::nullopt;
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const bool sea_ice = cells.climate() != nullptr;
    if (!sea_ice && !(scene.models.rivers && rivers_fit(scene.settings))) return std::nullopt;
    ColorUpdate update;
    update.water_days = t_days;
    if (sea_ice) update.sea_ice_changes = cells.sea_ice_changes(t_days);
    std::vector<bool> changes(cells.column_count());
    for (const std::uint32_t c : update.sea_ice_changes) changes[c] = true;
    // The rivers and lakes, and the top of the sea (it freezes and thaws).
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    const auto& columns = scene.models.planet->columns();
    update.colors = scene.colors;
    bool any = false;
    for (std::size_t i = 0; i < scene.geometry.cells.size(); ++i) {
        const SceneCell& sc = scene.geometry.cells[i];
        const std::uint32_t shell = sc.cell.id.shell();
        const terrain::Column& col = columns[sc.column];
        const bool sea_top = sea_ice && scene.models.planet->water_shells(col) > 0 && shell + 1 == scene.models.planet->sea_shells();
        procgen::CellKind kind = cell_kind(scene, sc.column, shell);
        if (!sea_top && !is_surface_water(kind)) continue;
        if (sea_top && changes[sc.column]) {
            kind = kind == procgen::CellKind::Sea ? procgen::CellKind::SeaIce : procgen::CellKind::Sea;
        }
        update.colors[i] = planet_cell_display_color(scene, ColumnIndex{sc.column}, shell, kind, t_days, rain, scene.weather);
        any = true;
    }
    if (!any) update.colors.clear();
    return update;
}

std::optional<ColorUpdate> compute_climate_colors(const Scene& scene, double t_days,
                                                  std::optional<double> weather_days) {
    if (!is_climate_color(scene.settings.color_mode) || !scene.models.planet || !scene.models.climate) return std::nullopt;
    ColorUpdate update;
    update.moment = {t_days, weather_at(scene, t_days, weather_days)};
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    update.colors.reserve(scene.geometry.cells.size());
    for (const SceneCell& sc : scene.geometry.cells) {
        const std::uint32_t shell = sc.cell.id.shell();
        update.colors.push_back(planet_cell_display_color(scene, ColumnIndex{sc.column}, shell, cell_kind(scene, sc.column, shell),
                                                          t_days, rain, update.moment->weather));
    }
    return update;
}

ColorUpdate compute_moment(const Scene& scene, double t_days, std::optional<double> weather_days) {
    ColorUpdate update;
    update.moment = {t_days, weather_at(scene, t_days, weather_days)};
    return update;
}

void apply_colors(Scene& scene, ColorUpdate update) {
    if (update.water_days) {
        scene.planet_cells->toggle_sea_ice(update.sea_ice_changes);
        scene.water_time_days = *update.water_days;
    }
    if (update.moment) {
        scene.color_time_days = update.moment->t_days;
        scene.weather = std::move(update.moment->weather);
    }
    if (!update.colors.empty()) scene.colors = std::move(update.colors);
}

bool update_water(Scene& scene, double t_days) {
    std::optional<ColorUpdate> update = compute_water(scene, t_days);
    if (!update) return false;
    const bool any = !update->colors.empty();
    apply_colors(scene, std::move(*update));
    return any;
}

void set_moment(Scene& scene, double t_days, std::optional<double> weather_days) {
    apply_colors(scene, compute_moment(scene, t_days, weather_days));
}

bool recolor_climate(Scene& scene, double t_days, std::optional<double> weather_days) {
    std::optional<ColorUpdate> update = compute_climate_colors(scene, t_days, weather_days);
    if (!update) {
        set_moment(scene, t_days, weather_days);
        return false;
    }
    apply_colors(scene, std::move(*update));
    return true;
}

}  // namespace sphorex::viewer
