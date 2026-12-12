// Sphorex viewer — what changes with the time: the clouds and their rain, the ice on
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
#include <numbers>
#include <span>
#include <thread>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

/// The storms of a moment, if it has any.
std::optional<climate::CloudField::Weather> weather_at(const Scene& scene, double t_days,
                                                       std::optional<double> weather_days) {
    if (!weather_days || !scene.clouds || scene.clouds->params().storms <= 0) return std::nullopt;
    return scene.clouds->weather(t_days, *weather_days);
}

/// Lists the faces in sight of translucent cells, one run of them [first, end)
/// per column in one colour. `across`: the column across each edge of each
/// (LocalSky::kNone: none). `left_out`: the columns whose runs are not listed,
/// as if they had none (empty: none is). `snow`: of the rain and snow, whether
/// each column's is snow (1) or rain (0) (empty: clouds, without streaks).
/// `last`: those listed last time, about as many.
void list_faces(std::span<const std::array<std::uint32_t, 3>> across, std::span<const std::uint8_t> left_out,
                std::span<const std::array<std::uint32_t, 2>> shells, std::span<const Rgba> color,
                std::span<const std::uint8_t> snow, const CloudFaces& last, CloudFaces& out) {
    const bool falling = !snow.empty();
    auto run_of = [&](std::uint32_t c) {
        if (c == LocalSky::kNone || (!left_out.empty() && left_out[c])) return std::array<std::uint32_t, 2>{0u, 0u};
        return shells[c];
    };
    out.caps.reserve(last.caps.capacity());
    out.walls.reserve(last.walls.capacity());
    const std::size_t block_columns = cloud_block_columns(shells.size());
    out.blocks.reserve(shells.size() / block_columns);
    auto close_block = [&] {
        if (out.blocks.empty()) return;
        out.blocks.back().caps_end = static_cast<std::uint32_t>(out.caps.size());
        out.blocks.back().walls_end = static_cast<std::uint32_t>(out.walls.size());
    };
    for (std::size_t c = 0; c < shells.size(); ++c) {
        if (c % block_columns == 0) {
            close_block();
            out.blocks.emplace_back();
        }
        const auto [first, end] = run_of(static_cast<std::uint32_t>(c));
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
            return CloudFace{static_cast<float>(c), {own.r, own.g, own.b, alpha}, static_cast<std::uint8_t>(side),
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
            const auto [nf, ne] = run_of(nb);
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
    const int k = useful_tessellation(depth, std::min(s.tessellation, CloudLayer::kMaxTessellation));
    const bool same_mesh = previous && !previous->cloud_layer.empty() && previous->cloud_layer.depth == depth &&
                           previous->cloud_layer.tessellation == k && previous->climate &&
                           previous->climate.map().mesh_depth() == scene.climate.map().mesh_depth();
    if (same_mesh) {
        layer = previous->cloud_layer;
        layer.local = {};
        layer.t_days = std::numeric_limits<double>::quiet_NaN();
        layer.weather_days = layer.t_days;
        return;
    }
    layer = CloudLayer{};  // with no local sky: the planet may be another
    layer.depth = depth;
    layer.tessellation = k;
    const auto& columns = scene.planet->columns();
    layer.across.resize(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) layer.across[c] = columns[c].neighbors;  // edge_neighbors()
}

namespace {

/// The cells of the clouds over a mesh (the planet's columns, or a local
/// sky's cells), by cell.
struct SkyCells {
    std::span<const std::array<std::uint32_t, 3>> across;
    std::span<const std::uint8_t> left_out;  ///< see list_faces()
    std::span<const climate::CloudField::Sample> samples;
    std::span<const std::array<std::uint32_t, 2>> clouds, high;
    std::span<const procgen::CellKind> falling;
    std::span<const std::uint32_t> column;  ///< of the planet under each (empty: itself)
};

/// Lists the faces of the clouds, their rain and their high clouds over a
/// mesh, fading from `last` if `fade`, and counts the genera shown.
void list_sky(const Scene& scene, const SkyCells& sky, const CloudFaces& last_clouds, const CloudFaces& last_rain,
              const CloudFaces& last_high, bool fade, CloudFaces& clouds, CloudFaces& rain, CloudFaces& high,
              std::array<std::uint32_t, climate::kCloudGenusCount>* genera) {
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const climate::CloudField& field = *scene.clouds;
    const std::size_t n = sky.samples.size();
    auto shown = [&](std::size_t c) { return sky.left_out.empty() || !sky.left_out[c]; };
    // The rain under them, on a thread of its own: neither reads the other's
    // faces.
    std::future<void> falling = std::async(std::launch::async, [&] {
        std::vector<Rgba> color(n);
        std::vector<std::array<std::uint32_t, 2>> rain_shells(n);
        std::vector<std::uint8_t> is_snow(n);
        for (std::size_t c = 0; c < n; ++c) {
            const std::size_t column = sky.column.empty() ? c : sky.column[c];
            rain_shells[c] = cells.rain_shells(column, sky.falling[c], sky.clouds[c]);
            const bool snow = sky.falling[c] == procgen::CellKind::Snow;
            color[c] = falling_color(field.local_rain_mm_day(sky.samples[c]), snow);
            is_snow[c] = snow ? 1 : 0;
        }
        list_faces(sky.across, sky.left_out, rain_shells, color, is_snow, last_rain, rain);
        if (fade) fade_from(last_rain, rain);
    });
    std::vector<Rgba> color(n);
    for (std::size_t c = 0; c < n; ++c) {
        if (sky.clouds[c][0] >= sky.clouds[c][1]) continue;
        const climate::CloudGenus genus = field.genus(sky.samples[c]);
        color[c] = cloud_color(sky.samples[c], genus);
        if (genera && shown(c)) ++(*genera)[static_cast<std::size_t>(genus)];
    }
    list_faces(sky.across, sky.left_out, sky.clouds, color, {}, last_clouds, clouds);
    if (fade) fade_from(last_clouds, clouds);
    for (std::size_t c = 0; c < n; ++c) {
        color[c] = {};
        if (sky.high[c][0] >= sky.high[c][1]) continue;
        const climate::CloudGenus genus = field.high_genus(sky.samples[c]);
        color[c] = high_cloud_color(sky.samples[c], genus);
        if (genera && shown(c)) ++(*genera)[static_cast<std::size_t>(genus)];
    }
    list_faces(sky.across, sky.left_out, sky.high, color, {}, last_high, high);
    if (fade) fade_from(last_high, high);
    falling.get();
}

/// Mean width of the planet's columns (km).
double column_km(const terrain::VoxelPlanet& planet) {
    const double r = planet.planet_radius_km();
    const double area = 4.0 * std::numbers::pi * r * r / static_cast<double>(planet.columns().size());
    return std::sqrt(4.0 * area / std::sqrt(3.0));  // the side of an equilateral triangle
}

/// The local sky for a centre: the scene's while it is near enough.
std::shared_ptr<const LocalSky> local_sky_for(const Scene& scene, const std::optional<Vec3>& center) {
    if (!center || !scene.clouds || !scene.climate) return nullptr;
    const std::shared_ptr<const LocalSky>& shown = scene.cloud_layer.local.sky;
    const double radius_km = scene.climate.map().planet_radius_km();
    if (shown && LocalSky::distance_km(shown->center, center->normalized(), radius_km) < shown->scale.move_km) {
        return shown;
    }
    return build_local_sky(*scene.planet, *scene.clouds, *center, radius_km);
}

/// Adds the puffs of a cell's clouds and high clouds: over each, as many as
/// make its run as high as wide, each as wide as the cell and a half, so
/// that they overlap their neighbours'.
void add_puffs(const Scene& scene, const std::array<Vec3, 3>& cell, const climate::CloudField::Sample& sample,
               std::array<std::uint32_t, 2> clouds, std::array<std::uint32_t, 2> high, std::vector<CloudPuff>& out) {
    const RadialLayers& layers = scene.planet->grid().layers();
    const Vec3 a = cell[0].normalized(), b = cell[1].normalized(), c = cell[2].normalized();
    const Vec3 dir = (a + b + c).normalized();
    const double across = ((a - b).length() + (b - c).length() + (c - a).length()) / 3.0;
    auto stack = [&](std::array<std::uint32_t, 2> run, Rgba color) {
        const auto [first, end] = run;
        if (first >= end || color.a == 0) return;
        const double bottom = layers.boundary(first), top = layers.boundary(end);
        const double width = 1.5 * across * bottom, height = top - bottom;
        const int count = std::clamp(static_cast<int>(std::lround(height / width)), 1, 8);
        const double step = height / count;
        for (int i = 0; i < count; ++i) {
            const Vec3 at = dir * (bottom + (i + 0.5) * step);
            out.push_back({static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z),
                           static_cast<float>(0.5 * width), static_cast<float>(0.5 * step), color});
        }
    };
    stack(clouds, cloud_color(sample, scene.clouds->genus(sample)));
    stack(high, high_cloud_color(sample, scene.clouds->high_genus(sample)));
}

/// The clouds of a local sky at a moment.
void compute_local(const Scene& scene, const climate::CloudField::Frame& frame, bool fade, CloudUpdate& update) {
    const LocalSky& sky = *update.local.sky;
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const std::size_t n = sky.size();
    std::vector<climate::CloudField::Sample> samples(n);
    std::vector<std::array<std::uint32_t, 2>> clouds(n), high(n);
    std::vector<procgen::CellKind> falling(n);
    const std::size_t parts = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::future<void>> jobs;
    for (std::size_t p = 0; p < parts; ++p) {
        jobs.push_back(std::async(std::launch::async, [&, p] {
            for (std::size_t c = p * n / parts; c < (p + 1) * n / parts; ++c) {
                samples[c] = scene.clouds->sample(sky.probes[c], frame, sky.scale.cloud_km);
                const procgen::PlanetCells::CloudRun run = cells.cloud_run(sky.column[c], samples[c], sky.probes[c],
                                                                           frame.t_days);
                clouds[c] = run.cloud;
                high[c] = run.high;
                falling[c] = run.falling;
            }
        }));
    }
    for (std::future<void>& job : jobs) job.get();
    for (std::size_t c = 0; c < n; ++c) add_puffs(scene, sky.corners[c], samples[c], clouds[c], high[c], update.local.puffs);
    const LocalClouds& last = scene.cloud_layer.local;
    fade = fade && last.sky == update.local.sky;  // the same cells
    list_sky(scene, {sky.across, {}, samples, clouds, high, falling, sky.column}, last, last.rain, last.high, fade,
             update.local, update.local.rain, update.local.high, nullptr);
}

}  // namespace

bool local_sky_moves(const Scene& scene, const std::optional<Vec3>& sky_center) {
    const std::shared_ptr<const LocalSky>& shown = scene.cloud_layer.local.sky;
    if (!sky_center) return shown != nullptr;
    if (!scene.clouds || !scene.climate || !scene.planet_cells) return false;
    return !shown || LocalSky::distance_km(shown->center, sky_center->normalized(),
                                           scene.climate.map().planet_radius_km()) >= shown->scale.move_km;
}

std::optional<CloudUpdate> compute_clouds(const Scene& scene, double t_days, double weather_days, bool fade,
                                          std::optional<Vec3> sky_center) {
    const CloudLayer& layer = scene.cloud_layer;
    if (layer.empty() || !scene.clouds || !scene.planet_cells || scene.planet_cells->cloud_probes().empty()) {
        return std::nullopt;
    }
    const procgen::PlanetCells& cells = *scene.planet_cells;
    CloudUpdate update;
    update.t_days = t_days;
    update.weather_days = weather_days;
    const climate::CloudField::Frame frame = scene.clouds->frame(t_days, weather_days);
    update.local.sky = local_sky_for(scene, sky_center);
    // Seen from the surface, the columns' clouds are broken too, as wide as
    // the columns: else they would make a ceiling from one horizon to the other.
    update.cells = cells.cloud_cells(frame, update.local.sky ? column_km(*scene.planet) : 0.0);
    fade = fade && !std::isnan(layer.t_days);
    // The columns, but those the local sky takes over; and that sky.
    std::span<const std::uint8_t> covered;
    if (update.local.sky) covered = update.local.sky->covered;
    const auto& [samples, shells, falling, high] = update.cells;
    std::future<void> local;
    if (update.local.sky) {
        local = std::async(std::launch::async, [&] { compute_local(scene, frame, fade, update); });
    }
    list_sky(scene, {layer.across, covered, samples, shells, high, falling, {}}, layer, layer.rain, layer.high, fade,
             update, update.rain, update.high, &update.genera);
    if (local.valid()) local.get();
    if (update.local.sky) {  // the columns' puffs after the local sky's
        const auto& columns = scene.planet->columns();
        for (std::size_t c = 0; c < columns.size(); ++c) {
            if (covered[c]) continue;
            const SphericalTri& t = columns[c].surface.tri;
            add_puffs(scene, {t.a, t.b, t.c}, samples[c], shells[c], high[c], update.local.puffs);
        }
    }
    return update;
}

void apply_clouds(Scene& scene, CloudUpdate update) {
    scene.planet_cells->set_clouds(std::move(update.cells));
    CloudLayer& layer = scene.cloud_layer;
    static_cast<CloudFaces&>(layer) = std::move(static_cast<CloudFaces&>(update));
    layer.rain = std::move(update.rain);
    layer.high = std::move(update.high);
    layer.local = std::move(update.local);
    layer.genera = update.genera;
    layer.t_days = update.t_days;
    layer.weather_days = update.weather_days;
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
    if (!sea_ice && !(scene.rivers && rivers_fit(scene.settings))) return std::nullopt;
    ColorUpdate update;
    update.water_days = t_days;
    if (sea_ice) update.sea_ice_changes = cells.sea_ice_changes(t_days);
    std::vector<bool> changes(cells.column_count());
    for (const std::uint32_t c : update.sea_ice_changes) changes[c] = true;
    // The rivers and lakes, and the top of the sea (it freezes and thaws).
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    const auto& columns = scene.planet->columns();
    update.colors = scene.colors;
    bool any = false;
    for (std::size_t i = 0; i < scene.cells.size(); ++i) {
        const SceneCell& sc = scene.cells[i];
        const std::uint32_t shell = sc.cell.id.shell();
        const terrain::Column& col = columns[sc.column];
        const bool sea_top = sea_ice && scene.planet->water_shells(col) > 0 && shell + 1 == scene.planet->sea_shells();
        procgen::CellKind kind = cell_kind(scene, sc.column, shell);
        if (!sea_top && !is_surface_water(kind)) continue;
        if (sea_top && changes[sc.column]) {
            kind = kind == procgen::CellKind::Sea ? procgen::CellKind::SeaIce : procgen::CellKind::Sea;
        }
        update.colors[i] = planet_cell_display_color(scene, sc.column, shell, kind, t_days, rain, scene.weather);
        any = true;
    }
    if (!any) update.colors.clear();
    return update;
}

std::optional<ColorUpdate> compute_climate_colors(const Scene& scene, double t_days,
                                                  std::optional<double> weather_days) {
    if (!is_climate_color(scene.settings.color_mode) || !scene.planet || !scene.climate) return std::nullopt;
    ColorUpdate update;
    update.moment = {t_days, weather_at(scene, t_days, weather_days)};
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    update.colors.reserve(scene.cells.size());
    for (const SceneCell& sc : scene.cells) {
        const std::uint32_t shell = sc.cell.id.shell();
        update.colors.push_back(planet_cell_display_color(scene, sc.column, shell, cell_kind(scene, sc.column, shell),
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
