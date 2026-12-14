// Tests of the viewer's scene model with a planet: its terrain, its sea, its
// star and the climate they are rebuilt with (no window or GPU required).
#include "planet_scene_fixtures.hpp"
#include "scene.hpp"
#include "test_framework.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>

using namespace sphorex;
using namespace sphorex::viewer;
using namespace sphorex::viewer::test;

TEST_CASE(planet_shows_rock_and_water) {
    const Scene& scene = base_scene();
    CHECK(scene.models.planet != nullptr);
    CHECK(!scene.geometry.cells.empty());
    // Only rock and water are drawn, and fewer cells than the full volume.
    CHECK(scene.geometry.cells.size() < scene.geometry.total_cells);
    for (const SceneCell& c : scene.geometry.cells) {
        const terrain::Column& col = scene.models.planet->columns()[c.column];
        CHECK(col.surface.id == c.cell.id.surface());
        CHECK(scene.models.planet->material(col, c.cell.id.shell()) != terrain::Material::Air);
    }
    // Every column shows its top cell.
    CHECK(scene.geometry.cells.size() >= scene.models.planet->columns().size());
    CHECK(mentions(scene.geometry.cells.front(), scene, "plate"));
}

TEST_CASE(planet_hides_its_water_and_is_cut) {
    const Scene& scene = base_scene();
    ViewSettings s = scene.settings;
    // Hiding the water exposes the sea floor; the cut shows the interior.
    s.show_water = false;
    for (const SceneCell& c : build_scene(s).geometry.cells) {
        CHECK(scene.models.planet->material(scene.models.planet->columns()[c.column], c.cell.id.shell()) == terrain::Material::Rock);
    }
    s.cut = HemisphereCut::PositiveZ;
    CHECK(build_scene(s).geometry.cells.size() > scene.geometry.cells.size() / 2);
    for (int m = 0; m < kColorModeCount; ++m) {
        s.color_mode = static_cast<ColorMode>(m);
        CHECK(!build_scene(s).geometry.cells.empty());
    }
}

TEST_CASE(planet_keeps_the_terrain_when_the_sea_moves) {
    const Scene& scene = base_scene();
    // Changing only the sea reuses the terrain; changing anything else does not.
    ViewSettings s = scene.settings;
    s.config.sea = terrain::SeaLevel::ocean_fraction(0.8);
    const Scene flooded = build_scene(s, &scene);
    CHECK(flooded.models.planet->ocean_fraction() > scene.models.planet->ocean_fraction());
    for (std::size_t i = 0; i < flooded.models.planet->columns().size(); ++i) {
        CHECK(flooded.models.planet->columns()[i].rock_shells == scene.models.planet->columns()[i].rock_shells);
    }
    CHECK(scene.models.planet->ocean_fraction() < 0.8);  // the previous planet is untouched
    CHECK(same_terrain(planet_config(s), planet_config(scene.settings)));
}

TEST_CASE(planet_star_system_keeps_the_terrain) {
    const Scene& scene = base_scene();
    ViewSettings s = scene.settings;
    // The star system comes with the planet and does not touch the terrain.
    CHECK(scene.models.star_system != nullptr);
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
    CHECK(static_cast<bool>(scene.models.climate));
    CHECK(build_scene(scene.settings, &scene).models.climate == scene.models.climate);
    ViewSettings s = scene.settings;
    s.config.sea = terrain::SeaLevel::ocean_fraction(0.8);
    const Scene wetter = build_scene(s, &scene);
    CHECK(wetter.models.climate != scene.models.climate);
    CHECK(wetter.models.climate.map().land_area() < scene.models.climate.map().land_area());
    s = scene.settings;
    s.config.climate.olr_a_wm2 = 190.0;
    CHECK(same_terrain(planet_config(s), planet_config(scene.settings)));
    CHECK(!same_climate(planet_config(s), planet_config(scene.settings)));
    const Scene warmer = build_scene(s, &scene);
    CHECK(warmer.models.climate != scene.models.climate && warmer.models.planet != nullptr);
    CHECK(warmer.models.climate.map().global_annual_mean_temperature() > scene.models.climate.map().global_annual_mean_temperature());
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
        coarser.config.climate.grid_depth = seasonal.models.climate.map().mesh_depth() - 1;
        coarser.config.climate.diffusion_wm2k += 0.1;
        CHECK(same_terrain(planet_config(seasonal.settings), planet_config(coarser)));
        const Scene recast = build_scene(coarser, &seasonal);
        CHECK(recast.models.climate != seasonal.models.climate && recast.models.climate.map().mesh_depth() == seasonal.models.climate.map().mesh_depth() - 1);
        CHECK(recast.models.climate.precipitation().cell_count() == recast.models.climate.map().cell_count());
        CHECK(recast.models.clouds != seasonal.models.clouds && recast.models.rivers != seasonal.models.rivers);
        CHECK(recast.models.rivers->column_count() == recast.models.planet->columns().size());
    }

    // Rain parameters keep the terrain and solve the climate again.
    procgen::PlanetConfig drier = planet_config(seasonal.settings);
    drier.precipitation.soil_capacity_mm *= 0.5;
    CHECK(same_terrain(planet_config(seasonal.settings), drier));
    CHECK(!same_climate(planet_config(seasonal.settings), drier));
}
