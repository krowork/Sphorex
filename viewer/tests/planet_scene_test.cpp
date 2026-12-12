// Tests of the viewer's scene model with a planet (no window or GPU required).
#include "scene.hpp"
#include "scene_colors.hpp"
#include "scene_layers.hpp"
#include "scene_pick.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <future>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

/// A coarse planet with the default parameters. Built by the first test that
/// asks for it, as the scenes below, and shared by the others.
const Scene& base_scene() {
    static const Scene scene = [] {
        ViewSettings s;
        s.planet = true;
        apply_planet_grid_defaults(s);
        s.depth = 5;
        s.num_shells = 24;
        s.config.climate.grid_depth = 3;  // a coarse climate keeps the many rebuilds quick
        return build_scene(s);
    }();
    return scene;
}

/// The same planet with marked seasons, coloured by its temperature.
const Scene& seasonal_scene() {
    static const Scene scene = [] {
        ViewSettings s = base_scene().settings;
        s.config.star_system.random = false;
        s.config.star_system.obliquity_deg = 40.0;
        // Grids this coarse need great rivers by default: ask for small ones too.
        s.config.rivers.river_min_discharge_m3s = 15.0;
        s.color_mode = ColorMode::Temperature;
        return build_scene(s);
    }();
    return scene;
}

/// That one on a grid fine enough to show its rivers, on day 10.
const Scene& river_scene() {
    static const Scene scene = [] {
        ViewSettings fine = seasonal_scene().settings;
        fine.depth = kRiverMinDepth;
        Scene wet = build_scene(fine);
        CHECK(rivers_fit(wet.settings) && update_water(wet, 10.0) && wet.water_time_days == 10.0);
        return wet;
    }();
    return scene;
}

/// seasonal_scene() after an ice age of 2000 years, and 1000 years later.
const Scene& ice_age_scene() {
    static const Scene scene = [] {
        ViewSettings s = seasonal_scene().settings;
        s.glacial_kyr = 2.0;
        return build_scene(s, &seasonal_scene());
    }();
    return scene;
}
const Scene& later_ice_age_scene() {
    static const Scene scene = [] {
        ViewSettings s = ice_age_scene().settings;
        s.glacial_kyr = 3.0;
        return build_scene(s, &ice_age_scene());
    }();
    return scene;
}

/// Whether the description of a cell has this text.
bool mentions(const SceneCell& cell, const Scene& scene, const std::string& text) {
    for (const auto& line : describe_cell(cell, scene)) {
        if (line.find(text) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

TEST_CASE(planet_shows_rock_and_water) {
    const Scene& scene = base_scene();
    CHECK(scene.planet != nullptr);
    CHECK(!scene.cells.empty());
    // Only rock and water are drawn, and fewer cells than the full volume.
    CHECK(scene.cells.size() < scene.total_cells);
    for (const SceneCell& c : scene.cells) {
        const terrain::Column& col = scene.planet->columns()[c.column];
        CHECK(col.surface.id == c.cell.id.surface());
        CHECK(scene.planet->material(col, c.cell.id.shell()) != terrain::Material::Air);
    }
    // Every column shows its top cell.
    CHECK(scene.cells.size() >= scene.planet->columns().size());
    CHECK(mentions(scene.cells.front(), scene, "plate"));
}

TEST_CASE(planet_hides_its_water_and_is_cut) {
    const Scene& scene = base_scene();
    ViewSettings s = scene.settings;
    // Hiding the water exposes the sea floor; the cut shows the interior.
    s.show_water = false;
    for (const SceneCell& c : build_scene(s).cells) {
        CHECK(scene.planet->material(scene.planet->columns()[c.column], c.cell.id.shell()) == terrain::Material::Rock);
    }
    s.cut = HemisphereCut::PositiveZ;
    CHECK(build_scene(s).cells.size() > scene.cells.size() / 2);
    for (int m = 0; m < kColorModeCount; ++m) {
        s.color_mode = static_cast<ColorMode>(m);
        CHECK(!build_scene(s).cells.empty());
    }
}

TEST_CASE(planet_keeps_the_terrain_when_the_sea_moves) {
    const Scene& scene = base_scene();
    // Changing only the sea reuses the terrain; changing anything else does not.
    ViewSettings s = scene.settings;
    s.config.voxels.sea = terrain::SeaLevel::ocean_fraction(0.8);
    const Scene flooded = build_scene(s, &scene);
    CHECK(flooded.planet->ocean_fraction() > scene.planet->ocean_fraction());
    for (std::size_t i = 0; i < flooded.planet->columns().size(); ++i) {
        CHECK(flooded.planet->columns()[i].rock_shells == scene.planet->columns()[i].rock_shells);
    }
    CHECK(scene.planet->ocean_fraction() < 0.8);  // the previous planet is untouched
    CHECK(same_terrain(planet_config(s), planet_config(scene.settings)));
}

TEST_CASE(planet_star_system_keeps_the_terrain) {
    const Scene& scene = base_scene();
    ViewSettings s = scene.settings;
    // The star system comes with the planet and does not touch the terrain.
    CHECK(scene.star_system.has_value());
    s.config.star_system.semi_major_axis_au = 2.0;
    CHECK(same_terrain(planet_config(s), planet_config(scene.settings)));
    s.config.star_system.eccentricity = 1.5;
    s.config.star_system.random = false;
    bool rejected = false;
    try {
        (void)build_scene(s, &scene);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
    s.config.star_system = scene.settings.config.star_system;
    s.config.tectonics.seed += 1;
    CHECK(!same_terrain(planet_config(s), planet_config(scene.settings)));
}

TEST_CASE(planet_reuses_the_climate) {
    const Scene& scene = base_scene();
    // The climate comes with the planet and is reused while nothing changes.
    // Moving the sea changes the land, so the climate is solved again, from
    // the previous one (a quick spin-up).
    CHECK(static_cast<bool>(scene.climate));
    CHECK(build_scene(scene.settings, &scene).climate == scene.climate);
    ViewSettings s = scene.settings;
    s.config.voxels.sea = terrain::SeaLevel::ocean_fraction(0.8);
    const Scene wetter = build_scene(s, &scene);
    CHECK(wetter.climate != scene.climate);
    CHECK(wetter.climate.map().land_area() < scene.climate.map().land_area());
    s = scene.settings;
    s.config.climate.olr_a_wm2 = 190.0;
    CHECK(same_terrain(planet_config(s), planet_config(scene.settings)));
    CHECK(!same_climate(planet_config(s), planet_config(scene.settings)));
    const Scene warmer = build_scene(s, &scene);
    CHECK(warmer.climate != scene.climate && warmer.planet != nullptr);
    CHECK(warmer.climate.map().global_annual_mean_temperature() > scene.climate.map().global_annual_mean_temperature());
}

TEST_CASE(climate_colors_follow_the_time) {
    // The climate modes do; the others are left alone.
    Scene seasonal = seasonal_scene();
    const std::vector<Rgba> winter = seasonal.colors;
    CHECK(recolor_climate(seasonal, 0.5 * seasonal.climate.map().year_days()));
    CHECK(seasonal.colors.size() == winter.size() && seasonal.colors != winter);
    CHECK(recolor_climate(seasonal, 0.0));
    CHECK(seasonal.colors == winter);
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Terrain;
    Scene terrain = build_scene(s);
    CHECK(!recolor_climate(terrain, 10.0));
    CHECK(mentions(seasonal.cells.front(), seasonal, "climate"));
}

TEST_CASE(rain_colors_follow_the_time) {
    const Scene& seasonal = seasonal_scene();
    // Precipitation comes with the climate and follows it; the rain modes
    // change with the seasons (now) or not (per year).
    CHECK(build_scene(seasonal.settings, &seasonal).climate == seasonal.climate);
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Rain;
    Scene rain = build_scene(s, &seasonal);
    CHECK(rain.climate == seasonal.climate);
    CHECK(rain_field(rain, ColorMode::Rain, 0.0).size() == rain.climate.map().cell_count());
    CHECK(rain_field(rain, ColorMode::Ice, 0.0).empty());
    const std::vector<Rgba> rain_then = rain.colors;
    CHECK(recolor_climate(rain, 0.5 * rain.climate.map().year_days()));
    CHECK(rain.colors != rain_then);
    CHECK(mentions(rain.cells.front(), rain, "mm/day"));
    s.color_mode = ColorMode::RainYear;
    Scene yearly = build_scene(s, &rain);
    const std::vector<Rgba> year_colors = yearly.colors;
    CHECK(recolor_climate(yearly, 0.5 * yearly.climate.map().year_days()));
    CHECK(yearly.colors == year_colors);
}

TEST_CASE(biome_colors_follow_the_snow) {
    const Scene& seasonal = seasonal_scene();
    CHECK(seasonal.biomes && seasonal.biomes->column_count() == seasonal.planet->columns().size());
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Biome;
    Scene biomes = build_scene(s, &seasonal);
    CHECK(biomes.biomes == seasonal.biomes);
    const std::vector<Rgba> winter = biomes.colors;
    CHECK(recolor_climate(biomes, 0.5 * biomes.climate.map().year_days()));
    CHECK(biomes.colors != winter);
    // The panel names the biome of the land, and only of it.
    bool land = false, sea = false;
    for (const SceneCell& c : biomes.cells) {
        const bool on_land = biomes.biomes->kind(c.column) != climate::Biome::Sea;
        if (on_land ? land : sea) continue;
        (on_land ? land : sea) = true;
        CHECK(mentions(c, biomes, "biome") == on_land);
    }
    CHECK(land && sea);
}

TEST_CASE(yearly_rain_colors_do_not_depend_on_the_length_of_the_year) {
    // The same rain per day takes the same colour: that of rain_color().
    ViewSettings s = base_scene().settings;
    s.config.star_system.random = false;
    s.config.star_system.semi_major_axis_au = 1.3;
    s.config.star_system.star_luminosity_solar = 1.69;  // as much light, over a longer year
    s.color_mode = ColorMode::RainYear;
    const Scene scene = build_scene(s);
    const climate::ClimateMap& map = scene.climate.map();
    CHECK(map.year_days() > 450.0);
    const std::vector<double>& rain = scene.climate.precipitation().annual_precipitation_m();
    for (std::size_t i = 0; i < scene.cells.size(); i += 101) {
        const SceneCell& c = scene.cells[i];
        const std::uint32_t shell = c.cell.id.shell();
        const procgen::CellKind kind = cell_kind(scene, c.column, shell);
        if (kind != procgen::CellKind::Rock) continue;
        const double mm_day = map.column_field(c.column, rain) * 1000.0 / map.year_days();
        CHECK(scene.colors[i] == rain_color(mm_day, false));
    }
}

TEST_CASE(storms_change_the_colors_of_the_moment) {
    Scene seasonal = seasonal_scene();
    const std::vector<Rgba> winter = seasonal.colors;
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Rain;
    Scene rain = build_scene(s, &seasonal);
    s.color_mode = ColorMode::Terrain;
    Scene terrain = build_scene(s, &seasonal);
    // The storms of the moment change the rain and the temperature, and go
    // with their time; in the other modes only the cell panel tells.
    CHECK(recolor_climate(rain, 10.0));
    const std::vector<Rgba> calm_rain = rain.colors;
    CHECK(!rain.weather && storm_effect(rain, 0).rain == 1.0 && storm_effect(rain, 0).warmth_k == 0.0);
    CHECK(recolor_climate(rain, 10.0, 10.0));
    CHECK(rain.weather && rain.colors != calm_rain);
    CHECK(recolor_climate(rain, 10.0));
    CHECK(rain.colors == calm_rain);
    CHECK(recolor_climate(seasonal, 0.0, 0.0) && seasonal.colors != winter);
    CHECK(recolor_climate(seasonal, 0.0) && seasonal.colors == winter);
    CHECK(!recolor_climate(terrain, 10.0, 10.0) && terrain.weather && terrain.color_time_days == 10.0);
    CHECK(std::ranges::any_of(terrain.cells, [&](const SceneCell& cell) { return mentions(cell, terrain, "storm "); }));
}

TEST_CASE(cloud_layer_covers_the_planet) {
    const Scene& seasonal = seasonal_scene();
    // Clouds: from the precipitation and the seed, in the air cells of the
    // planet's grid; they move with the time, and only a whole planet gets them.
    CHECK(seasonal.clouds != nullptr && &seasonal.clouds->precipitation() == &seasonal.climate.precipitation());
    const CloudLayer& deck = seasonal.cloud_layer;
    const auto& planet_columns = seasonal.planet->columns();
    CHECK(!deck.empty() && deck.across.size() == planet_columns.size());
    CHECK(seasonal.planet_cells && seasonal.planet_cells->cloud_probes().size() == planet_columns.size());
    CHECK(deck.tessellation == std::clamp(seasonal.settings.tessellation, 1, CloudLayer::kMaxTessellation));
    bool walls_meet = true;  // every edge has a column across it
    for (std::size_t c = 0; c < deck.across.size(); ++c) {
        for (const std::uint32_t n : deck.across[c]) walls_meet = walls_meet && n < deck.across.size() && n != c;
    }
    CHECK(walls_meet);
    CHECK(clouds_fit(seasonal.settings));
}

TEST_CASE(clouds_take_over_air_cells) {
    const Scene& seasonal = seasonal_scene();
    const auto& planet_columns = seasonal.planet->columns();
    Scene cloudy = seasonal;
    CHECK(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer& now = cloudy.cloud_layer;
    CHECK(!now.caps.empty() && !now.walls.empty());
    // The clouds took over air cells of the planet, at several heights,
    // some of them under the highest peaks and some above them.
    const procgen::PlanetCells& field = *cloudy.planet_cells;
    const RadialLayers& radial = cloudy.planet->grid().layers();
    std::size_t covered = 0;
    std::uint32_t lowest = radial.num_shells(), highest = 0, peak = 0;
    bool in_air = true;
    for (std::size_t c = 0; c < field.column_count(); ++c) {
        peak = std::max(peak, planet_columns[c].rock_shells);
        const auto [first, end] = field.cloud_shells(c);
        if (first >= end) continue;
        ++covered;
        in_air = in_air && seasonal.planet->material(planet_columns[c], first) == terrain::Material::Air &&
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
    const auto under = std::ranges::find(cloudy.cells, cloudy_column, &SceneCell::column);
    const char* genus = climate::to_string(cloudy.clouds->genus(field.cloud(cloudy_column)));
    CHECK(under != cloudy.cells.end() && mentions(*under, cloudy, genus));
    std::size_t high_column = 0;
    while (field.high_cloud_shells(high_column)[0] >= field.high_cloud_shells(high_column)[1]) ++high_column;
    const auto under_high = std::ranges::find(cloudy.cells, high_column, &SceneCell::column);
    CHECK(under_high != cloudy.cells.end() && mentions(*under_high, cloudy, "high over it"));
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
    const auto in_the_rain = std::ranges::find(cloudy.cells, wet_column, &SceneCell::column);
    CHECK(in_the_rain != cloudy.cells.end() && mentions(*in_the_rain, cloudy, "ing here now"));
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
        const std::uint32_t across = now.across[c][face.side];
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
            const std::uint32_t across = now.across[c][e];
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

TEST_CASE(colors_worked_out_apart_are_the_same) {
    // On another thread, while the clouds move; applied later.
    Scene direct = seasonal_scene();
    Scene apart = seasonal_scene();
    CHECK(update_water(direct, 80.0) && recolor_climate(direct, 90.0, 90.0));
    for (const bool water : {true, false}) {
        std::future<std::optional<ColorUpdate>> job = std::async(std::launch::async, [&, water] {
            const Scene& scene = apart;
            return water ? compute_water(scene, 80.0) : compute_climate_colors(scene, 90.0, 90.0);
        });
        for (int day = 0; day < 5; ++day) update_clouds(apart, day, day);
        std::optional<ColorUpdate> update = job.get();
        CHECK(update.has_value());
        if (update) apply_colors(apart, std::move(*update));
    }
    CHECK(apart.colors == direct.colors);
    CHECK(apart.water_time_days == 80.0 && apart.color_time_days == 90.0);
    CHECK(apart.planet_cells->count(procgen::CellKind::SeaIce) == direct.planet_cells->count(procgen::CellKind::SeaIce));
    const Scene grid = build_scene({});
    CHECK(!compute_water(grid, 0.0) && !compute_climate_colors(grid, 0.0));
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
    CHECK(rain.clouds == seasonal.clouds);
    ViewSettings reseeded = seasonal.settings;
    reseeded.config.clouds.lifetime_hours = 30.0;
    const Scene relooked = build_scene(reseeded, &seasonal);
    CHECK(rain.rivers == seasonal.rivers && relooked.rivers == seasonal.rivers);
    CHECK(relooked.climate == seasonal.climate && relooked.clouds != seasonal.clouds);
    ViewSettings detailed = seasonal.settings;
    detailed.config.clouds.octaves = 3;
    const Scene redetailed = build_scene(detailed, &seasonal);
    CHECK(redetailed.climate == seasonal.climate && redetailed.clouds != seasonal.clouds);
    CHECK(redetailed.clouds->params().octaves == 3);
    ViewSettings cut = seasonal.settings;
    cut.cut = HemisphereCut::PositiveX;
    CHECK(!clouds_fit(cut));
    using climate::CloudGenus;
    CHECK(cloud_color({0.0, 0.0, 0.0, {}}, CloudGenus::Cumulus).a == 0);
    // Rain clouds are darker than fair-weather ones, veils thinner than heaps.
    const climate::CloudField::Sample full{1.0, 1.0, 0.0, {}};
    CHECK(cloud_color(full, CloudGenus::Cumulonimbus).r < cloud_color(full, CloudGenus::Cumulus).r);
    CHECK(cloud_color(full, CloudGenus::Nimbostratus).r < cloud_color(full, CloudGenus::Stratocumulus).r);
    CHECK(cloud_color(full, CloudGenus::Cirrus).a < cloud_color(full, CloudGenus::Cumulus).a);

}

TEST_CASE(rivers_need_a_fine_grid) {
    const Scene& seasonal = seasonal_scene();
    // From the precipitation on this planet. They take over cells of the
    // planet from depth 6 on, cut or not.
    CHECK(seasonal.rivers != nullptr && seasonal.rivers->column_count() == seasonal.planet->columns().size());
    const Scene& coarse = seasonal;
    CHECK(seasonal.settings.depth < kRiverMinDepth && !rivers_fit(seasonal.settings));
    bool only_materials = true;
    for (const SceneCell& cell : coarse.cells) {
        const procgen::CellKind kind = cell_kind(coarse, cell.column, cell.cell.id.shell());
        only_materials = only_materials && (kind == procgen::CellKind::Rock || kind == procgen::CellKind::Sea ||
                                            kind == procgen::CellKind::SeaIce);
    }
    CHECK(only_materials);
    ViewSettings fine = seasonal.settings;
    fine.depth = kRiverMinDepth;
    ViewSettings cut_fine = fine;
    cut_fine.cut = HemisphereCut::PositiveX;
    CHECK(rivers_fit(cut_fine));
}

TEST_CASE(sea_ice_follows_the_seasons) {
    Scene coarse = seasonal_scene();
    // Without rivers the sea still freezes and thaws: the scene starts with
    // the sea ice of t = 0, and update_water() sets that of its time.
    const procgen::PlanetCells& coarse_cells = *coarse.planet_cells;
    std::size_t most_ice = coarse_cells.count(procgen::CellKind::SeaIce);
    const std::size_t sea_cells = coarse_cells.count(procgen::CellKind::Sea) + most_ice;
    bool white = true;
    for (int q = 1; q < 4; ++q) {
        const double t = 0.25 * q * coarse.climate.map().year_days();
        CHECK(update_water(coarse, t) && coarse.water_time_days == t);
        const std::size_t frozen = coarse_cells.count(procgen::CellKind::SeaIce);
        CHECK(coarse_cells.count(procgen::CellKind::Sea) + frozen == sea_cells);
        most_ice = std::max(most_ice, frozen);
        for (std::size_t i = 0; i < coarse.cells.size(); ++i) {
            const SceneCell& cell = coarse.cells[i];
            if (cell_kind(coarse, cell.column, cell.cell.id.shell()) != procgen::CellKind::SeaIce) continue;
            const Rgba color = coarse.colors[i];
            white = white && color.r > 200 && color.g > 200 && color.b > 200;
        }
    }
    CHECK(most_ice > 0 && white);
}

TEST_CASE(rivers_and_lakes_take_over_cells) {
    const Scene& wet = river_scene();
    std::size_t river_cells = 0, lake_cells = 0;
    bool coloured = true;
    for (std::size_t i = 0; i < wet.cells.size(); ++i) {
        const SceneCell& cell = wet.cells[i];
        const procgen::CellKind kind = cell_kind(wet, cell.column, cell.cell.id.shell());
        if (kind == procgen::CellKind::River) ++river_cells;
        if (kind == procgen::CellKind::Lake) ++lake_cells;
        coloured = coloured && wet.colors[i] == water_cell_color(wet, cell.column, kind, 10.0, wet.colors[i]);
    }
    CHECK(river_cells > 0 && lake_cells > 0 && coloured);
    // A lake fills its column up to its level.
    bool lakes_fill = true;
    for (std::size_t c = 0; c < wet.planet->columns().size(); ++c) {
        if (wet.rivers->kind(c) != climate::WaterKind::Lake) continue;
        const std::uint32_t top = wet.planet->columns()[c].rock_shells - 1;
        for (std::uint32_t shell = top; shell <= top + wet.rivers->lake_shells(c); ++shell) {
            lakes_fill = lakes_fill && cell_kind(wet, c, shell) == procgen::CellKind::Lake;
        }
        lakes_fill = lakes_fill && cell_kind(wet, c, top + wet.rivers->lake_shells(c) + 1) == procgen::CellKind::Air;
    }
    CHECK(lakes_fill);
}

TEST_CASE(rivers_are_kept_while_hidden) {
    const Scene& wet = river_scene();
    const ViewSettings& fine = wet.settings;
    ViewSettings dry = fine;
    dry.show_rivers = false;
    CHECK(!rivers_fit(dry));
    // Hiding the rivers and showing them again keeps them, on their planet.
    const Scene hidden = build_scene(dry, &wet);
    const Scene shown = build_scene(fine, &hidden);
    CHECK(hidden.rivers == wet.rivers && shown.rivers == wet.rivers);
    CHECK(shown.rivers->planet() == *shown.planet);
    CHECK(cell_kind(shown, wet.cells.front().column, wet.cells.front().cell.id.shell()) ==
          cell_kind(wet, wet.cells.front().column, wet.cells.front().cell.id.shell()));
}

TEST_CASE(rivers_follow_their_own_parameters) {
    const Scene& seasonal = seasonal_scene();
    ViewSettings fewer = seasonal.settings;
    fewer.config.rivers.river_min_discharge_m3s *= 4.0;
    const Scene sparse = build_scene(fewer, &seasonal);
    CHECK(sparse.climate == seasonal.climate && sparse.rivers != seasonal.rivers);
    CHECK(sparse.rivers->river_columns() < seasonal.rivers->river_columns());
    CHECK(river_color(0.0, true).r > river_color(0.0, false).r);
    const auto on_a_river = std::ranges::find_if(seasonal.cells, [&](const SceneCell& cell) {
        return seasonal.rivers->kind(cell.column) == climate::WaterKind::River;
    });
    CHECK(on_a_river != seasonal.cells.end() && mentions(*on_a_river, seasonal, "m3/s"));
}

TEST_CASE(ice_age_sets_the_climate_and_the_sea) {
    const Scene& seasonal = seasonal_scene();
    const Scene& ice_age = ice_age_scene();
    // The climate and the star are those after the ice age.
    CHECK(ice_age.glaciation != nullptr && ice_age.glaciation->years() == 2000.0);
    CHECK(ice_age.climate == ice_age.glaciation->cloudy_climate());
    CHECK(seasonal.glaciation == nullptr);
    // Its ice sheets lower the sea the rivers run to (whole shells; the
    // climate keeps the sea of the settings).
    const terrain::VoxelPlanet& before_ice = *ice_age.glaciation->planet();
    CHECK(ice_age.planet->sea_level_km() <= before_ice.sea_level_km());
    CHECK(std::abs(1000.0 * (ice_age.planet->sea_level_km() - before_ice.sea_level_km()) -
                   ice_age.glaciation->sea_level_change_m()) <= 500.0 * ice_age.planet->km_per_shell() + 1e-6);
    CHECK(ice_age.rivers->planet() == *ice_age.planet);
}

TEST_CASE(ice_age_sheets_cover_the_land) {
    const Scene& ice_age = ice_age_scene();
    // The ice sheets are cells over the land.
    const procgen::PlanetCells& ice_cells = *ice_age.planet_cells;
    CHECK(ice_cells.climate() == ice_age.climate.shared_map().get());
    bool sheets_match = true;
    for (std::size_t c = 0; c < ice_age.planet->columns().size(); ++c) {
        const auto [first, end] = ice_cells.ice_sheet_shells(c);
        const bool land = ice_age.planet->water_shells(ice_age.planet->columns()[c]) == 0;
        const double ice_m = ice_age.climate.map().land_ice_m(ice_age.climate.map().column_cell(c));
        sheets_match = sheets_match && (first == end || (land && ice_m > 0.0));
    }
    CHECK(sheets_match);
    for (std::size_t c = 0; c < ice_age.planet->columns().size(); ++c) {
        const bool sea = ice_age.planet->water_shells(ice_age.planet->columns()[c]) > 0;
        CHECK(sea == (ice_age.rivers->kind(c) == climate::WaterKind::Sea));
    }
}

TEST_CASE(ice_age_goes_on_from_the_previous_one) {
    // It continues the previous ice age, which is left untouched.
    const Scene& ice_age = ice_age_scene();
    const Scene& later = later_ice_age_scene();
    CHECK(later.glaciation->years() == 3000.0 && later.glaciation->history().size() == 4u);
    CHECK(ice_age.glaciation->years() == 2000.0);
    CHECK(build_scene(later.settings, &later).climate == later.climate);
    CHECK(mentions(later.cells.front(), later, "ice sheet") || mentions(later.cells.front(), later, "sea ice"));
}

TEST_CASE(star_changes_the_climate_only) {
    const Scene& seasonal = seasonal_scene();
    // The star changes the climate, not the terrain; orbit and spin set by
    // hand as the seed drew them give the same star system.
    procgen::PlanetConfig heavier = planet_config(seasonal.settings);
    heavier.star_system.star_mass_solar = 1.5;
    CHECK(same_terrain(planet_config(seasonal.settings), heavier));
    CHECK(!same_climate(planet_config(seasonal.settings), heavier));
    {
        const procgen::PlanetConfig base = planet_config(seasonal.settings);
        star::StarSystemParams fixed = star::resolve_star_system(base.star_system, base.tectonics.seed);
        fixed.random = false;
        const star::StarSystem drawn(base.star_system, base.tectonics.seed), kept(fixed, base.tectonics.seed);
        CHECK(std::abs(drawn.params().obliquity_deg - kept.params().obliquity_deg) < 1e-12);
        CHECK(std::abs(drawn.params().eccentricity - kept.params().eccentricity) < 1e-12);
        CHECK(std::abs(drawn.year_days() - kept.year_days()) < 1e-9);
    }
}

TEST_CASE(climate_parameters_keep_the_terrain) {
    const Scene& seasonal = seasonal_scene();
    // Climate parameters keep the terrain and solve the climate again; a
    // coarser climate mesh carries its own clouds and rivers.
    {
        ViewSettings coarser = seasonal.settings;
        coarser.config.climate.grid_depth = seasonal.climate.map().mesh_depth() - 1;
        coarser.config.climate.diffusion_wm2k += 0.1;
        CHECK(same_terrain(planet_config(seasonal.settings), planet_config(coarser)));
        const Scene recast = build_scene(coarser, &seasonal);
        CHECK(recast.climate != seasonal.climate && recast.climate.map().mesh_depth() == seasonal.climate.map().mesh_depth() - 1);
        CHECK(recast.climate.precipitation().cell_count() == recast.climate.map().cell_count());
        CHECK(recast.clouds != seasonal.clouds && recast.rivers != seasonal.rivers);
        CHECK(recast.rivers->column_count() == recast.planet->columns().size());
    }

    // Rain parameters keep the terrain and solve the climate again.
    procgen::PlanetConfig drier = planet_config(seasonal.settings);
    drier.precipitation.soil_capacity_mm *= 0.5;
    CHECK(same_terrain(planet_config(seasonal.settings), drier));
    CHECK(!same_climate(planet_config(seasonal.settings), drier));
}

TEST_CASE(glacial_parameters_start_the_ice_age_again) {
    const Scene& seasonal = seasonal_scene();
    const Scene& later = later_ice_age_scene();
    ViewSettings s = later.settings;
    // Glacial parameters run the ice age again from the start; without an
    // ice age they do not touch the climate.
    procgen::PlanetConfig melt = planet_config(s);
    melt.glacial.ice_flow_per_kyr *= 2.0;
    CHECK(!same_climate(planet_config(s), melt) && same_climate(planet_config(s), melt, false));
    ViewSettings faster = s;
    faster.config.glacial.ice_flow_per_kyr *= 2.0;
    const Scene remelted = build_scene(faster, &later);
    CHECK(remelted.glaciation != later.glaciation && remelted.glaciation->years() == 3000.0);
    ViewSettings no_ice = seasonal.settings;
    no_ice.config.glacial.cycles.obliquity_amplitude_deg += 1.0;
    CHECK(build_scene(no_ice, &seasonal).climate == seasonal.climate);
    s.glacial_kyr = 0.0;
    CHECK(build_scene(s, &later).glaciation == nullptr);
}

TEST_CASE(local_sky_is_a_closed_lattice_over_whole_columns) {
    const Scene& seasonal = seasonal_scene();
    const auto& columns = seasonal.planet->columns();
    const double radius_km = seasonal.climate.map().planet_radius_km();
    const Vec3 center = columns[7].surface.tri.vertex_centroid();
    const std::shared_ptr<const LocalSky> sky = build_local_sky(*seasonal.planet, *seasonal.clouds, center, radius_km);
    CHECK(sky != nullptr && sky->size() > 0 && sky->covered.size() == columns.size() && sky->covered[7] == 1);
    // Its sizes follow the exaggeration of the grid's heights.
    const LocalSky::Size size = LocalSky::size_on(*seasonal.planet);
    CHECK(size.exaggeration > 1.0);
    CHECK_NEAR(size.cloud_km, kSmallCloudKm * size.exaggeration, 1e-9);
    CHECK_NEAR(size.spacing_km * kCellsPerCloud, size.cloud_km, 1e-9);
    CHECK(size.radius_km > size.move_km && size.radius_km <= radius_km);
    CHECK(sky->across.size() == sky->size() && sky->column.size() == sky->size() && sky->probes.size() == sky->size());
    // Across an edge, the cell across has that edge too, and this cell across it.
    bool meet = true;
    std::size_t border = 0;
    for (std::size_t c = 0; c < sky->size(); ++c) {
        meet = meet && sky->covered[sky->column[c]] == 1;
        for (std::size_t e = 0; e < 3; ++e) {
            const std::uint32_t other = sky->across[c][e];
            if (other == LocalSky::kNone) {
                ++border;
                continue;
            }
            const auto& back = sky->across[other];
            const auto at = static_cast<std::size_t>(std::find(back.begin(), back.end(), c) - back.begin());
            meet = meet && at < 3;
            if (at >= 3) continue;
            const Vec3& p = sky->corners[c][(e + 1) % 3];
            const Vec3& q = sky->corners[c][(e + 2) % 3];
            const Vec3& r = sky->corners[other][(at + 1) % 3];
            const Vec3& s = sky->corners[other][(at + 2) % 3];
            meet = meet && (p - s).length() < 1e-12 && (q - r).length() < 1e-12;
        }
    }
    CHECK(meet);
    CHECK(border > 0 && border < sky->size());
    // Its cells fill the columns it takes over: about as much area.
    double cells_area = 0.0, columns_area = 0.0;
    for (const auto& t : sky->corners) cells_area += SphericalTri{t[0], t[1], t[2]}.area();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (sky->covered[c]) columns_area += columns[c].surface.tri.area();
    }
    CHECK(std::abs(cells_area / columns_area - 1.0) < 0.05);
}

TEST_CASE(local_sky_takes_over_the_clouds_around_a_camera) {
    Scene cloudy = seasonal_scene();
    const Vec3 center = cloudy.planet->columns()[7].surface.tri.vertex_centroid();
    CHECK(local_sky_moves(cloudy, center) && !local_sky_moves(cloudy, std::nullopt));
    std::optional<CloudUpdate> update = compute_clouds(cloudy, 10.0, 10.0, false, center);
    CHECK(update && update->local.sky != nullptr);
    if (!update) return;
    const std::shared_ptr<const LocalSky> sky = update->local.sky;
    // The columns' faces leave out those it takes over; its own are over its cells.
    bool left_out = true;
    for (const auto* faces : {&update->caps, &update->walls, &update->high.caps, &update->rain.caps}) {
        for (const CloudFace& face : *faces) left_out = left_out && !sky->covered[static_cast<std::size_t>(face.column)];
    }
    CHECK(left_out);
    bool own = true;
    for (const CloudFace& face : update->local.caps) own = own && static_cast<std::size_t>(face.column) < sky->size();
    CHECK(own);
    // The clouds, near and far, are drawn as puffs in the sky, between its
    // base and its top, one stack per cloudy cell.
    const RadialLayers& layers = cloudy.planet->grid().layers();
    const double floor = layers.boundary(0), ceiling = layers.boundary(layers.num_shells());
    CHECK(!update->local.puffs.empty());
    bool in_the_sky = true;
    for (const CloudPuff& puff : update->local.puffs) {
        const double r = Vec3{puff.x, puff.y, puff.z}.length();
        in_the_sky = in_the_sky && r > floor && r < ceiling && puff.radius > 0.0f && puff.half_height > 0.0f &&
                     puff.color.a > 0;
    }
    CHECK(in_the_sky);
    apply_clouds(cloudy, std::move(*update));
    CHECK(cloudy.cloud_layer.local.sky == sky);
    // Near its centre it stays; far, or with no camera on the surface, it moves.
    CHECK(!local_sky_moves(cloudy, center));
    CHECK(local_sky_moves(cloudy, std::nullopt));
    const Vec3 far = cloudy.planet->columns()[900].surface.tri.vertex_centroid();
    CHECK(local_sky_moves(cloudy, far));
    std::optional<CloudUpdate> again = compute_clouds(cloudy, 11.0, 11.0, true, center);
    CHECK(again && again->local.sky == sky);
    std::optional<CloudUpdate> none = compute_clouds(cloudy, 11.0, 11.0, true);
    CHECK(none && none->local.sky == nullptr && none->local.caps.empty() && none->local.puffs.empty());
}
