// Tests of the clouds, the rain and the snow of the planet's scene (no window or
// GPU required).
#include "planet_scene_fixtures.hpp"
#include "scene.hpp"
#include "scene_colors.hpp"
#include "scene_layers.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <future>
#include <numeric>
#include <optional>
#include <set>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;
using namespace sphorex::viewer::test;

TEST_CASE(cloud_layer_covers_the_planet) {
    const Scene& seasonal = seasonal_scene();
    // Clouds: from the precipitation and the seed, in the air cells of the
    // planet's grid; they move with the time, and only a whole planet gets them.
    CHECK(seasonal.models.clouds != nullptr && &seasonal.models.clouds->precipitation() == &seasonal.models.climate.precipitation());
    const CloudLayer& deck = seasonal.cloud_layer;
    const auto& planet_columns = seasonal.models.planet->columns();
    CHECK(!deck.empty() && deck.mesh->across.size() == planet_columns.size());
    CHECK(seasonal.planet_cells && seasonal.planet_cells->cloud_probes().size() == planet_columns.size());
    CHECK(deck.mesh->tessellation == std::clamp(seasonal.settings.tessellation, 1, CloudMesh::kMaxTessellation));
    bool walls_meet = true;  // every edge has a column across it
    for (std::size_t c = 0; c < deck.mesh->across.size(); ++c) {
        for (const std::uint32_t n : deck.mesh->across[c]) walls_meet = walls_meet && n < deck.mesh->across.size() && n != c;
    }
    CHECK(walls_meet);
    CHECK(clouds_fit(seasonal.settings));
}

TEST_CASE(clouds_take_over_air_cells) {
    const Scene& seasonal = seasonal_scene();
    const auto& planet_columns = seasonal.models.planet->columns();
    Scene cloudy = seasonal;
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer& now = cloudy.cloud_layer;
    CHECK(!now.caps.empty() && !now.walls.empty());
    // The clouds took over air cells of the planet, at several heights,
    // some of them under the highest peaks and some above them.
    const procgen::PlanetCells& field = *cloudy.planet_cells;
    const RadialLayers& radial = cloudy.models.planet->grid().layers();
    std::size_t covered = 0;
    std::uint32_t lowest = radial.num_shells(), highest = 0, peak = 0;
    bool in_air = true;
    for (std::size_t c = 0; c < field.column_count(); ++c) {
        peak = std::max(peak, planet_columns[c].rock_shells);
        const auto [first, end] = field.cloud_shells(c);
        if (first >= end) continue;
        ++covered;
        in_air = in_air && seasonal.models.planet->material(planet_columns[c], first) == terrain::Material::Air &&
                 cell_kind(cloudy, c, first) == procgen::CellKind::Cloud && end <= radial.num_shells();
        lowest = std::min(lowest, first);
        highest = std::max(highest, end);
    }
    CHECK(covered > field.column_count() / 10 && covered < field.column_count() * 9 / 10);
    CHECK(in_air && highest > lowest + 1 && lowest < peak && highest > peak);
    CHECK(field.count(procgen::CellKind::Cloud) > covered);
    // Each cloudy column is counted under its genus, which its cell panel
    // names, and so is each column with high clouds, which are drawn apart.
    std::size_t high = 0;
    for (std::size_t c = 0; c < field.column_count(); ++c) {
        if (field.high_cloud_shells(c)[0] < field.high_cloud_shells(c)[1]) ++high;
    }
    CHECK(high > 0 && !now.high.caps.empty());
    const auto& genera = now.genera;
    CHECK(std::accumulate(genera.begin(), genera.end(), std::size_t{0}) == covered + high && genera[0] == 0);
    std::size_t cloudy_column = 0;
    while (field.cloud_shells(cloudy_column)[0] >= field.cloud_shells(cloudy_column)[1]) ++cloudy_column;
    const auto under = std::ranges::find(cloudy.geometry.cells, cloudy_column, &SceneCell::column);
    const char* genus = clouds::to_string(cloudy.models.clouds->genera().genus(field.cloud(cloudy_column)));
    CHECK(under != cloudy.geometry.cells.end() && mentions(*under, cloudy, genus));
    std::size_t high_column = 0;
    while (field.high_cloud_shells(high_column)[0] >= field.high_cloud_shells(high_column)[1]) ++high_column;
    const auto under_high = std::ranges::find(cloudy.geometry.cells, high_column, &SceneCell::column);
    CHECK(under_high != cloudy.geometry.cells.end() && mentions(*under_high, cloudy, "high over it"));
    Scene cleared = cloudy;
    clear_clouds(cleared);
    CHECK(std::accumulate(cleared.cloud_layer.genera.begin(), cleared.cloud_layer.genera.end(), 0u) == 0);
}

TEST_CASE(rain_falls_under_the_clouds) {
    const Scene& seasonal = seasonal_scene();
    Scene cloudy = seasonal;
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer& now = cloudy.cloud_layer;
    const procgen::PlanetCells& field = *cloudy.planet_cells;
    // Rain and snow under some of the clouds, in a layer of their own.
    const std::size_t wet_cells = field.count(procgen::CellKind::Rain) + field.count(procgen::CellKind::Snow);
    CHECK(wet_cells > 0 && !now.rain.caps.empty() && !now.rain.walls.empty());
    bool where_it_rains = true;
    for (const CloudFace& face : now.rain.caps) {
        const auto [first, end] = field.rain_shells(static_cast<std::size_t>(face.column));
        where_it_rains = where_it_rains && face.first == first && face.end == end && first < end;
    }
    CHECK(where_it_rains);
    std::size_t wet_column = 0;
    while (wet_column < field.column_count() && field.falling(wet_column) == procgen::CellKind::Air) ++wet_column;
    CHECK(wet_column < field.column_count());
    const auto in_the_rain = std::ranges::find(cloudy.geometry.cells, wet_column, &SceneCell::column);
    CHECK(in_the_rain != cloudy.geometry.cells.end() && mentions(*in_the_rain, cloudy, "ing here now"));
    Scene cleared = cloudy;
    clear_clouds(cleared);
    CHECK(cleared.planet_cells->count(procgen::CellKind::Rain) == 0 && cleared.planet_cells->count(procgen::CellKind::Cloud) == 0);
    CHECK(std::isnan(cleared.cloud_layer.t_days));
    CHECK(falling_color(40.0, false).a > falling_color(5.0, false).a && falling_color(40.0, false).a < 255);
    CHECK(falling_color(5.0, false).b > falling_color(5.0, false).r && falling_color(5.0, true).r > falling_color(5.0, false).r);
}

TEST_CASE(rain_walls_carry_streaks_once) {
    Scene cloudy = seasonal_scene();
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer& now = cloudy.cloud_layer;
    const procgen::PlanetCells& field = *cloudy.planet_cells;
    // The streaks go on the walls of the rain and the snow, never on the
    // clouds or the caps; snow's are marked so.
    for (const CloudFace& face : now.caps) CHECK(face.streaks == 0);
    for (const CloudFace& face : now.rain.caps) CHECK(face.streaks == 0);
    for (const CloudFace& face : now.walls) CHECK(face.streaks == 0);
    std::set<std::array<std::uint32_t, 2>> edges;
    bool once = true;
    for (const CloudFace& face : now.rain.walls) {
        const auto c = static_cast<std::uint32_t>(face.column);
        const bool snow = field.falling(c) == procgen::CellKind::Snow;
        CHECK((face.streaks & CloudFace::kMaxStreaks) > 0);
        CHECK(((face.streaks & CloudFace::kSnow) != 0) == snow);
        CHECK(face.color.a > 0);  // a face that is there has some colour
        // A wall between two columns of rain is listed by one of them only.
        const std::uint32_t across = now.mesh->across[c][face.side];
        const auto [nf, ne] = field.rain_shells(across);
        if (nf < ne && face.first < ne && nf < face.end) {
            once = once && edges.insert({std::min(c, across), std::max(c, across)}).second;
        }
    }
    CHECK(once && !edges.empty());
}

TEST_CASE(cloud_faces_enclose_the_clouds) {
    Scene cloudy = seasonal_scene();
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer& now = cloudy.cloud_layer;
    const procgen::PlanetCells& field = *cloudy.planet_cells;
    // Each cloudy column has one face for its top and its bottom, at the ends of its run.
    std::vector<int> caps(field.column_count(), 0);
    std::vector<std::uint8_t> opacity(field.column_count(), 0);
    bool at_the_ends = true;
    for (const CloudFace& face : now.caps) {
        const auto c = static_cast<std::size_t>(face.column);
        const auto [first, end] = field.cloud_shells(c);
        at_the_ends = at_the_ends && first < end && face.first == first && face.end == end && face.side == 0;
        ++caps[c];
        opacity[c] = face.color.a;
    }
    CHECK(at_the_ends);
    bool closed = true;
    for (std::size_t c = 0; c < caps.size(); ++c) {
        const auto [first, end] = field.cloud_shells(c);
        closed = closed && caps[c] == (first < end ? 1 : 0);
    }
    CHECK(closed);
    // Each wall shell is drawn once: whole against clear air, and only the step
    // in opacity against a thinner cloud.
    std::vector<std::uint8_t> walls(field.column_count() * 3 * field.num_shells(), 0);
    bool once = true;
    for (const CloudFace& face : now.walls) {
        for (std::size_t s = face.first; s < face.end; ++s) {
            std::uint8_t& wall = walls[(static_cast<std::size_t>(face.column) * 3 + face.side) * field.num_shells() + s];
            once = once && wall == 0 && face.color.a > 0;
            wall = face.color.a;
        }
    }
    CHECK(once);
    bool right = true;
    for (std::size_t c = 0; c < field.column_count(); ++c) {
        const auto [first, end] = field.cloud_shells(c);
        for (std::size_t e = 0; e < 3; ++e) {
            const std::uint32_t across = now.mesh->across[c][e];
            const auto [other_first, other_end] = field.cloud_shells(across);
            for (std::uint32_t s = 0; s < field.num_shells(); ++s) {
                const int own = s >= first && s < end ? opacity[c] : 0;
                const int other = s >= other_first && s < other_end ? opacity[across] : 0;
                right = right && walls[(c * 3 + e) * field.num_shells() + s] == std::max(0, own - other);
            }
        }
    }
    CHECK(right);
}


TEST_CASE(clouds_fade_from_the_ones_before) {
    Scene cloudy = seasonal_scene();
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer first = cloudy.cloud_layer;
    const CloudLayer second = [&] {
        Scene later = cloudy;
        update_clouds(later, 10.5, 10.5);
        return later.cloud_layer;
    }();
    // The faces that show in one of the two states, each in its colour there.
    auto shown = [](const std::vector<CloudFace>& faces, Rgba CloudFace::* state) {
        std::vector<std::array<int, 8>> out;
        for (const CloudFace& f : faces) {
            const Rgba c = f.*state;
            if (c.a > 0) out.push_back({static_cast<int>(f.column), f.side, f.first, f.end, c.r, c.g, c.b, c.a});
        }
        std::ranges::sort(out);
        return out;
    };
    auto fades = [&](const CloudFaces& faces, const CloudFaces& from, const CloudFaces& to) {
        bool right = faces.blocks.size() == to.blocks.size() && faces.blocks.back().caps_end == faces.caps.size() &&
                     faces.blocks.back().walls_end == faces.walls.size();
        for (const auto list : {&CloudFaces::caps, &CloudFaces::walls}) {
            right = right && shown(faces.*list, &CloudFace::before) == shown(from.*list, &CloudFace::color) &&
                    shown(faces.*list, &CloudFace::color) == shown(to.*list, &CloudFace::color) &&
                    std::ranges::is_sorted(faces.*list, {}, &CloudFace::column);
        }
        // The blocks hold the faces that go away too.
        std::uint32_t cap = 0, wall = 0;
        for (const CloudFaces::Block& block : faces.blocks) {
            auto holds = [&](const CloudFace& f) { return f.first >= block.first && f.end <= block.end; };
            for (; cap < block.caps_end; ++cap) right = right && holds(faces.caps[cap]);
            for (; wall < block.walls_end; ++wall) right = right && holds(faces.walls[wall]);
        }
        return right;
    };
    std::optional<CloudUpdate> update = compute_clouds(cloudy, 10.5, 10.5, true);
    CHECK(update && fades(*update, first, second) && fades(update->rain, first.rain, second.rain));
    CHECK(update && update->caps.size() > second.caps.size());  // some do go away
    if (update) apply_clouds(cloudy, std::move(*update));
    // The next ones fade from these, without those that had gone.
    update = compute_clouds(cloudy, 10.0, 10.0, true);
    CHECK(update && fades(*update, second, first) && fades(update->rain, second.rain, first.rain));
    // With no fade, or nothing to fade from, they are there at once.
    clear_clouds(cloudy);
    update = compute_clouds(cloudy, 10.0, 10.0, true);
    CHECK(update && update->caps == first.caps && update->walls == first.walls);
    CHECK(std::ranges::all_of(first.walls, [](const CloudFace& f) { return f.before == f.color; }));
}

TEST_CASE(clouds_move_with_the_time) {
    const Scene& seasonal = seasonal_scene();
    Scene cloudy = seasonal;
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer& now = cloudy.cloud_layer;
    const std::vector<CloudFace> clouds_then = now.walls;
    CHECK(update_clouds(cloudy, 10.25, 10.25));
    CHECK(cloudy.cloud_layer.walls != clouds_then);
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    CHECK(cloudy.cloud_layer.walls == clouds_then);
    // Worked out on another thread while the sea freezes and the colours
    // change, they are the same clouds.
    CHECK(update_clouds(cloudy, 50.0, 50.0));
    std::future<std::optional<CloudUpdate>> job =
        std::async(std::launch::async, [&] { return compute_clouds(std::as_const(cloudy), 10.0, 10.0); });
    for (int day = 0; day < 200; day += 20) {
        update_water(cloudy, day);
        recolor_climate(cloudy, day);
    }
    std::optional<CloudUpdate> update = job.get();
    CHECK(update.has_value());
    if (update) apply_clouds(cloudy, std::move(*update));
    CHECK(cloudy.cloud_layer.walls == clouds_then && cloudy.cloud_layer.t_days == 10.0);
    CHECK(!compute_clouds(build_scene({}), 0.0, 0.0).has_value());  // no planet
}

TEST_CASE(clouds_come_from_their_parameters_and_seed) {
    const Scene& seasonal = seasonal_scene();
    // The same clouds when only the colours change; other ones from other parameters.
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Rain;
    const Scene rain = build_scene(s, &seasonal);
    CHECK(rain.models.clouds == seasonal.models.clouds);
    ViewSettings reseeded = seasonal.settings;
    reseeded.config.clouds.lifetime_hours = 30.0;
    const Scene relooked = build_scene(reseeded, &seasonal);
    CHECK(rain.models.rivers == seasonal.models.rivers && relooked.models.rivers == seasonal.models.rivers);
    CHECK(relooked.models.climate == seasonal.models.climate && relooked.models.clouds != seasonal.models.clouds);
    ViewSettings detailed = seasonal.settings;
    detailed.config.clouds.octaves = 3;
    const Scene redetailed = build_scene(detailed, &seasonal);
    CHECK(redetailed.models.climate == seasonal.models.climate && redetailed.models.clouds != seasonal.models.clouds);
    CHECK(redetailed.models.clouds->params().octaves == 3);
    ViewSettings cut = seasonal.settings;
    cut.cut = HemisphereCut::PositiveX;
    CHECK(!clouds_fit(cut));
    using clouds::CloudGenus;
    CHECK(cloud_color({0.0, 0.0, 0.0, {}}, CloudGenus::Cumulus).a == 0);
    // Rain clouds are darker than fair-weather ones, veils thinner than heaps.
    const clouds::CloudField::Sample full{1.0, 1.0, 0.0, {}};
    CHECK(cloud_color(full, CloudGenus::Cumulonimbus).r < cloud_color(full, CloudGenus::Cumulus).r);
    CHECK(cloud_color(full, CloudGenus::Nimbostratus).r < cloud_color(full, CloudGenus::Stratocumulus).r);
    CHECK(cloud_color(full, CloudGenus::Cirrus).a < cloud_color(full, CloudGenus::Cumulus).a);

}
