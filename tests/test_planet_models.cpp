// Tests of the whole planet built from its configuration.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::procgen;
using namespace sphorex_test;

namespace {

/// A coarse planet, quick to build, with marked seasons.
PlanetConfig coarse_config() {
    PlanetConfig c;
    c.voxels.grid.depth = 5;
    c.voxels.grid.num_shells = 24;
    c.climate.grid_depth = 3;
    c.star_system = fixed_star_system();
    c.star_system.obliquity_deg = 40.0;
    return c;
}

/// Its models. Built by the first test that asks for them, as those of the
/// ice age below, and shared by the others.
const PlanetModels& coarse_models() {
    static const PlanetModels models = build_planet_models(coarse_config());
    return models;
}

/// The same planet after an ice age of 2000 years.
const PlanetModels& ice_age_models() {
    static const PlanetModels models = build_planet_models(coarse_config(), 2000.0, &coarse_models());
    return models;
}

/// Whether two planets have the same climate, rain and rivers, bit by bit.
bool same_results(const PlanetModels& a, const PlanetModels& b) {
    if (a.climate.map().cell_count() != b.climate.map().cell_count()) return false;
    for (const MeshCellIndex i : a.climate.map().cells()) {
        if (a.climate.map().cell_temperature(33.0, i) != b.climate.map().cell_temperature(33.0, i)) return false;
        if (a.climate.precipitation().annual_precipitation_m(i) != b.climate.precipitation().annual_precipitation_m(i)) return false;
    }
    if (a.rivers->column_count() != b.rivers->column_count()) return false;
    for (std::size_t c = 0; c < a.rivers->column_count(); ++c) {
        if (a.rivers->discharge_m3s(c) != b.rivers->discharge_m3s(c)) return false;
    }
    return true;
}

}  // namespace

TEST_CASE(planet_models_fit_together) {
    const PlanetModels& m = coarse_models();
    CHECK(m.config == coarse_config() && m.ice_age_years == 0.0);
    CHECK(m.planet && m.star_system && m.climate && m.clouds && m.rivers);
    CHECK(m.glaciation == nullptr);
    CHECK(m.climate.precipitation().cell_count() == m.climate.map().cell_count());
    CHECK(m.rivers->planet() == *m.planet);
    // The cells take them all.
    const PlanetCells cells(m.planet, m.rivers, m.clouds, m.climate.shared_map());
    CHECK(cells.column_count() == m.planet->columns().size());
}

TEST_CASE(planet_models_report_their_progress) {
    // As far as the end, and what they build is the same.
    Progress p;
    const PlanetModels m = build_planet_models(coarse_config(), 0.0, nullptr, ProgressSpan(&p));
    CHECK(p.fraction() == 1.0);
    CHECK(same_results(m, coarse_models()));
    Progress q;
    const PlanetModels ice = build_planet_models(coarse_config(), 2000.0, nullptr, ProgressSpan(&q));
    CHECK(q.fraction() == 1.0);
    CHECK(same_results(ice, ice_age_models()));
    CHECK(planet_models_cost(coarse_config(), 2000.0) > planet_models_cost(coarse_config()));
}

TEST_CASE(planet_models_stop_when_cancelled) {
    Progress p;
    p.cancel();
    bool cancelled = false;
    try {
        (void)build_planet_models(coarse_config(), 2000.0, nullptr, ProgressSpan(&p));
    } catch (const Cancelled&) {
        cancelled = true;
    }
    CHECK(cancelled);
    CHECK(p.fraction() == 0.0);
}

TEST_CASE(planet_models_are_kept_while_nothing_changes) {
    const PlanetModels& m = coarse_models();
    const PlanetModels same = build_planet_models(m.config, 0.0, &m);
    CHECK(same.planet == m.planet && same.climate_planet == m.climate_planet && same.climate == m.climate);
    CHECK(same.star_system == m.star_system && same.moon_fate == m.moon_fate && same.moon == m.moon);
    CHECK(same.clouds == m.clouds && same.rivers == m.rivers && same.biomes == m.biomes);
    // Models without a planet are no planet to go on from.
    const PlanetModels none;
    const PlanetModels fresh = build_planet_models(m.config, 0.0, &none);
    CHECK(fresh.climate != m.climate && same_results(fresh, m));
}

TEST_CASE(planet_models_run_only_what_depends_on_the_change) {
    const PlanetModels& m = coarse_models();
    PlanetConfig c = m.config;
    c.clouds.octaves -= 1;
    const PlanetModels other_clouds = build_planet_models(c, 0.0, &m);
    CHECK(other_clouds.clouds != m.clouds);
    CHECK(other_clouds.climate == m.climate && other_clouds.rivers == m.rivers);

    c = m.config;
    c.rivers.budyko_omega += 0.5;
    const PlanetModels other_rivers = build_planet_models(c, 0.0, &m);
    CHECK(other_rivers.rivers != m.rivers && other_rivers.rivers->planet() == *other_rivers.planet);
    CHECK(other_rivers.climate == m.climate && other_rivers.clouds == m.clouds && other_rivers.biomes == m.biomes);

    // The rivers' evaporation is the biomes' too.
    c = m.config;
    c.rivers.pet_mm_per_day_per_k += 0.1;
    const PlanetModels thirstier = build_planet_models(c, 0.0, &m);
    CHECK(thirstier.rivers != m.rivers && thirstier.biomes != m.biomes && thirstier.climate == m.climate);

    c = m.config;
    c.climate.olr_a_wm2 = 190.0;
    const PlanetModels warmer = build_planet_models(c, 0.0, &m);
    CHECK(warmer.climate.shared_map() != m.climate.shared_map() &&
          warmer.climate.shared_precipitation() != m.climate.shared_precipitation());
    CHECK(warmer.clouds != m.clouds && warmer.rivers != m.rivers && warmer.biomes != m.biomes);
    CHECK(warmer.climate.map().global_annual_mean_temperature() > m.climate.map().global_annual_mean_temperature());
    // Nothing of the previous planet is left in it.
    CHECK(same_results(warmer, build_planet_models(c)));
}

TEST_CASE(planet_models_melt_the_snow_again_without_the_climate) {
    // The melt of snow and ice is the snowpack's: the climate stays, and the
    // rivers are those of a planet built with it from the start.
    const PlanetModels& m = coarse_models();
    PlanetConfig c = m.config;
    c.precipitation.snow.melt_mm_per_degree_day *= 2.0;
    const PlanetModels faster = build_planet_models(c, 0.0, &m);
    CHECK(faster.climate == m.climate && faster.clouds == m.clouds && faster.biomes == m.biomes);
    CHECK(faster.rivers != m.rivers && faster.rivers->snow() == c.precipitation.snow);
    CHECK(same_results(faster, build_planet_models(c)));
    // It melts sooner: the snowpack peaks lower somewhere.
    bool lower = false;
    for (std::size_t col = 0; col < m.rivers->column_count(); ++col) {
        lower = lower || faster.rivers->peak_snowpack_m(col) < m.rivers->peak_snowpack_m(col);
    }
    CHECK(lower);
}

TEST_CASE(planet_models_solve_the_climate_again_for_the_clouds_genera) {
    // Whole cloud systems (cloud_km 0) are shallower than single clouds:
    // other genera, which shade and warm the climate otherwise.
    const PlanetModels& m = coarse_models();
    PlanetConfig c = m.config;
    c.clouds.cloud_km = 0.0;
    const PlanetModels whole = build_planet_models(c, 0.0, &m);
    CHECK(whole.climate != m.climate && whole.clouds != m.clouds);
    CHECK(!same_results(whole, m));
}

namespace {

/// Whether two climates are the same, bit by bit.
bool same_climate_results(const climate::SurfaceClimate& a, const climate::SurfaceClimate& b) {
    const climate::ClimateMap& ma = a.map();
    const climate::ClimateMap& mb = b.map();
    if (ma.cell_count() != mb.cell_count()) return false;
    for (const MeshCellIndex i : ma.cells()) {
        for (const double t : {0.0, 100.0, 200.0, 300.0}) {
            if (ma.cell_temperature(t, i) != mb.cell_temperature(t, i)) return false;
        }
        if (a.precipitation().annual_precipitation_m(i) != b.precipitation().annual_precipitation_m(i)) return false;
    }
    return std::ranges::equal(a.precipitation().cloud_cover().samples(), b.precipitation().cloud_cover().samples());
}

/// Values to try for a parameter instead of `text`: 0, half, double and one
/// more, as integers for an integer.
std::vector<std::string> other_values(const std::string& text) {
    if (text.find_first_of(".e") == std::string::npos) {
        const long v = std::stol(text);
        return {"0", std::to_string(v / 2), std::to_string(2 * v), std::to_string(v + 1)};
    }
    const double v = std::stod(text);
    std::vector<std::string> out;
    for (const double x : {0.0, 0.5 * v, 2.0 * v, v + 1.0}) out.push_back(std::to_string(x));
    return out;
}

}  // namespace

TEST_CASE(only_the_clouds_genera_reach_the_climate) {
    // Of clouds.*, which alone go into the climate besides its own
    // parameters, those not tagged CloudGenera must leave it as it is, bit
    // by bit; and each of those tagged so changes it for some value.
    const PlanetModels& m = coarse_models();
    for (const ParameterInfo& p : list_parameters(m.config)) {
        if (!p.name.starts_with("clouds.")) continue;
        const bool genera = any(p.affects & Affects::CloudGenera);
        bool changes = false;
        for (const std::string& value : other_values(p.value)) {
            PlanetConfig c = m.config;
            set_parameter(c, p.name, value);
            climate::SurfaceClimate solved;
            try {
                solved = clouds::solve_cloudy_climate(*m.planet, *m.star_system, c.climate, c.precipitation, {}, {},
                                                      c.clouds);
            } catch (const std::invalid_argument&) {
                continue;  // out of its range
            }
            const bool same = same_climate_results(solved, m.climate);
            if (!genera && !same) std::fprintf(stderr, "  %s = %s changes the climate\n", p.name.c_str(), value.c_str());
            CHECK(genera || same);
            changes = changes || !same;
        }
        if (genera && !changes) std::fprintf(stderr, "  %s never changes the climate\n", p.name.c_str());
        CHECK(!genera || changes);
    }
}

TEST_CASE(planet_models_keep_the_terrain_when_the_sea_moves) {
    const PlanetModels& m = coarse_models();
    const double sea_before = m.planet->sea_level_km();
    PlanetConfig c = m.config;
    c.sea = SeaLevel::ocean_fraction(0.8);
    const PlanetModels wetter = build_planet_models(c, 0.0, &m);
    CHECK(wetter.planet->ocean_fraction() > m.planet->ocean_fraction());
    CHECK(wetter.climate.map().land_area() < m.climate.map().land_area());
    CHECK(&wetter.planet->columns() == &m.planet->columns());
    CHECK(m.planet->sea_level_km() == sea_before);  // the previous planet is untouched
}

TEST_CASE(planet_models_after_an_ice_age) {
    const PlanetModels& ice = ice_age_models();
    CHECK(ice.ice_age_years == 2000.0 && ice.glaciation && ice.glaciation->years() == 2000.0);
    CHECK(ice.climate == ice.glaciation->climate() && ice.star_system == ice.glaciation->shared_star());
    CHECK(ice.climate_planet == ice.glaciation->planet() && ice.planet->sea_shells() <= ice.climate_planet->sea_shells());
    // The ice sheets lower the sea the rivers run to, in whole shells; the
    // climate keeps the sea of the configuration.
    const VoxelPlanet& before = *ice.glaciation->planet();
    CHECK(ice.planet->sea_level_km() <= before.sea_level_km());
    CHECK(std::abs(1000.0 * (ice.planet->sea_level_km() - before.sea_level_km()) -
                   ice.glaciation->sea_level_change_m()) <= 500.0 * ice.planet->terrain().km_per_shell() + 1e-6);
    CHECK(ice.rivers->planet() == *ice.planet);
    // It is no start for a planet without one.
    const PlanetModels thawed = build_planet_models(ice.config, 0.0, &ice);
    CHECK(thawed.glaciation == nullptr && same_results(thawed, coarse_models()));
}

TEST_CASE(planet_models_go_on_with_the_ice_age) {
    const PlanetModels& ice = ice_age_models();
    const PlanetModels later = build_planet_models(ice.config, 3000.0, &ice);
    CHECK(later.glaciation->years() == 3000.0 && later.glaciation->history().size() == 4u);
    CHECK(ice.glaciation->years() == 2000.0);  // left untouched
    CHECK(same_results(later, build_planet_models(ice.config, 3000.0)));
    // Back in time, it starts again.
    const PlanetModels earlier = build_planet_models(ice.config, 2000.0, &later);
    CHECK(earlier.glaciation->years() == 2000.0 && same_results(earlier, ice));
}

TEST_CASE(planet_models_with_the_snowfall_formula) {
    // The ice age solves the precipitation on its last climate then.
    PlanetConfig c = coarse_config();
    c.glacial.snowfall_from_precipitation = false;
    const PlanetModels m = build_planet_models(c, 1000.0);
    CHECK(m.climate && m.climate == m.glaciation->climate() && !m.climate.map().has_clouds());
    CHECK(m.clouds && m.rivers);
    // Built again with nothing changed, it keeps every model.
    const PlanetModels same = build_planet_models(c, 1000.0, &m);
    CHECK(same.climate == m.climate && same.clouds == m.clouds && same.rivers == m.rivers);
}

TEST_CASE(planet_models_reject_bad_values) {
    CHECK_THROWS(build_planet_models(coarse_config(), -1.0));
    CHECK_THROWS(build_planet_models(coarse_config(), std::numeric_limits<double>::quiet_NaN()));
    PlanetConfig c = coarse_config();
    c.star_system.eccentricity = 1.5;
    CHECK_THROWS(build_planet_models(c, 0.0, &coarse_models()));
}

TEST_CASE(same_terrain_and_climate) {
    const PlanetConfig base = coarse_config();
    PlanetConfig c = base;
    c.sea = SeaLevel::ocean_fraction(0.8);
    CHECK(same_terrain(base, c) && !same_climate(base, c));
    c = base;
    c.star_system.star_mass_solar = 1.5;
    CHECK(same_terrain(base, c) && !same_climate(base, c));
    c = base;
    c.precipitation.soil_capacity_mm *= 0.5;
    CHECK(same_terrain(base, c) && !same_climate(base, c));
    c = base;
    c.clouds.octaves -= 1;
    c.clouds.storms += 2;
    c.rivers.budyko_omega += 0.5;
    CHECK(same_terrain(base, c) && same_climate(base, c));
    // What makes the clouds' genera changes the climate they shade and warm.
    for (double clouds::CloudParams::*field :
         {&clouds::CloudParams::lowest_base_km, &clouds::CloudParams::water_content_g_m3,
          &clouds::CloudParams::cloud_km, &clouds::CloudParams::high_depth_km, &clouds::CloudParams::genus_feedback}) {
        c = base;
        c.clouds.*field *= 0.5;
        CHECK(same_terrain(base, c) && !same_climate(base, c));
    }
    // So does a field without a name: it may feed anything.
    c = base;
    c.climate.tolerance_k *= 0.5;
    CHECK(!same_terrain(base, c) && !same_climate(base, c, false));
    c = base;
    c.glacial.ice_flow_per_kyr *= 2.0;
    CHECK(!same_climate(base, c) && same_climate(base, c, false));
    c = base;
    c.tectonics.relief.collision_height_km += 1.0;
    CHECK(!same_terrain(base, c) && !same_climate(base, c));
    c = base;
    c.tectonics.roughness_km += 0.5;
    CHECK(!same_terrain(base, c));
}
