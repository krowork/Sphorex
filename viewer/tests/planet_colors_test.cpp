// Tests of the colours of the planet's scene through the year (no window or GPU
// required).
#include "planet_scene_fixtures.hpp"
#include "scene.hpp"
#include "scene_colors.hpp"
#include "scene_layers.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <future>
#include <optional>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;
using namespace sphorex::viewer::test;

TEST_CASE(climate_colors_follow_the_time) {
    // The climate modes do; the others are left alone.
    Scene seasonal = seasonal_scene();
    const std::vector<Rgba> winter = seasonal.colors;
    CHECK(recolor_climate(seasonal, 0.5 * seasonal.models.climate.map().year_days()));
    CHECK(seasonal.colors.size() == winter.size() && seasonal.colors != winter);
    CHECK(recolor_climate(seasonal, 0.0));
    CHECK(seasonal.colors == winter);
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Terrain;
    Scene terrain = build_scene(s);
    CHECK(!recolor_climate(terrain, 10.0));
    CHECK(mentions(seasonal.geometry.cells.front(), seasonal, "climate"));
}

TEST_CASE(rain_colors_follow_the_time) {
    const Scene& seasonal = seasonal_scene();
    // Precipitation comes with the climate and follows it; the rain modes
    // change with the seasons (now) or not (per year).
    CHECK(build_scene(seasonal.settings, &seasonal).models.climate == seasonal.models.climate);
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Rain;
    Scene rain = build_scene(s, &seasonal);
    CHECK(rain.models.climate == seasonal.models.climate);
    CHECK(rain_field(rain, ColorMode::Rain, 0.0).size() == rain.models.climate.map().cell_count());
    CHECK(rain_field(rain, ColorMode::Ice, 0.0).empty());
    const std::vector<Rgba> rain_then = rain.colors;
    CHECK(recolor_climate(rain, 0.5 * rain.models.climate.map().year_days()));
    CHECK(rain.colors != rain_then);
    CHECK(mentions(rain.geometry.cells.front(), rain, "mm/day"));
    s.color_mode = ColorMode::RainYear;
    Scene yearly = build_scene(s, &rain);
    const std::vector<Rgba> year_colors = yearly.colors;
    CHECK(recolor_climate(yearly, 0.5 * yearly.models.climate.map().year_days()));
    CHECK(yearly.colors == year_colors);
}

TEST_CASE(biome_colors_follow_the_snow) {
    const Scene& seasonal = seasonal_scene();
    CHECK(seasonal.models.biomes && seasonal.models.biomes->column_count() == seasonal.models.planet->columns().size());
    ViewSettings s = seasonal.settings;
    s.color_mode = ColorMode::Biome;
    Scene biomes = build_scene(s, &seasonal);
    CHECK(biomes.models.biomes == seasonal.models.biomes);
    const std::vector<Rgba> winter = biomes.colors;
    CHECK(recolor_climate(biomes, 0.5 * biomes.models.climate.map().year_days()));
    CHECK(biomes.colors != winter);
    // The panel names the biome of the land, and only of it.
    bool land = false, sea = false;
    for (const SceneCell& c : biomes.geometry.cells) {
        const bool on_land = biomes.models.biomes->kind(c.column) != surface::Biome::Sea;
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
    const climate::ClimateMap& map = scene.models.climate.map();
    CHECK(map.year_days() > 450.0);
    const std::vector<double>& rain = scene.models.climate.precipitation().annual_precipitation_m();
    for (std::size_t i = 0; i < scene.geometry.cells.size(); i += 101) {
        const SceneCell& c = scene.geometry.cells[i];
        const std::uint32_t shell = c.cell.id.shell();
        const procgen::CellKind kind = cell_kind(scene, c.column, shell);
        if (kind != procgen::CellKind::Rock) continue;
        const double mm_day = map.column_field(ColumnIndex{c.column}, rain) * 1000.0 / map.year_days();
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
    const StormEffect calm = rain.planet_cells->storm_effect(ColumnIndex{0}, rain.weather);
    CHECK(!rain.weather && calm.rain == 1.0 && calm.warmth_k == 0.0);
    CHECK(recolor_climate(rain, 10.0, 10.0));
    CHECK(rain.weather && rain.colors != calm_rain);
    CHECK(recolor_climate(rain, 10.0));
    CHECK(rain.colors == calm_rain);
    CHECK(recolor_climate(seasonal, 0.0, 0.0) && seasonal.colors != winter);
    CHECK(recolor_climate(seasonal, 0.0) && seasonal.colors == winter);
    CHECK(!recolor_climate(terrain, 10.0, 10.0) && terrain.weather && terrain.color_time_days == 10.0);
    CHECK(std::ranges::any_of(terrain.geometry.cells, [&](const SceneCell& cell) { return mentions(cell, terrain, "storm "); }));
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
