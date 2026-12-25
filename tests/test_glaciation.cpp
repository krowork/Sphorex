// Tests of the ice ages.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <cstddef>
#include <memory>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::surface;
using namespace sphorex::star;
using namespace sphorex_test;

TEST_CASE(glaciation) {
    const auto planet = std::make_shared<const ColumnPlanet>(climate_test_planet(0.7));
    ClimateParams climate;
    climate.grid_depth = 3;
    GlacialParams params;  // snow from the precipitation model

    // A dim star: ice sheets grow, cool the planet and lower the sea. How dim
    // depends on the planet: the brightest of these under which they grow
    // (much dimmer turns some planets into snowballs).
    StarSystemParams dim = fixed_star_system();
    for (const double luminosity : {0.95, 0.94, 0.93, 0.92, 0.91, 0.9}) {
        dim.star_luminosity_solar = luminosity;
        Glaciation trial(planet, StarSystem(dim), climate, params);
        trial.advance(9500.0);
        if (trial.ice_volume_m() > 0.0) break;
    }
    Glaciation cold(planet, StarSystem(dim), climate, params);
    CHECK(cold.years() == 0.0 && cold.history().size() == 1u);
    CHECK(cold.ice_volume_m() == 0.0 && cold.sea_level_change_m() == 0.0);
    cold.advance(9500.0);  // whole steps
    CHECK(cold.years() == 10000.0);
    CHECK(cold.history().size() == 11u);
    CHECK(cold.ice_volume_m() > 0.0 && cold.ice_sheet_area() > 0.0);
    CHECK(cold.climate());
    const ClimateMap& m = cold.climate().map();
    CHECK(m.has_clouds());  // the previous step's clouds shade and warm it
    CHECK(m.converged());
    double volume = 0.0;
    for (const MeshCellIndex i : m.cells()) {
        const double ice = cold.land_ice_m()[i];
        CHECK(ice >= 0.0 && ice <= params.max_ice_m);
        if (m.land_fraction(i) == 0.0) CHECK(ice == 0.0);
        CHECK(m.land_ice_m(i) == ice);  // the climate sees the ice
        volume += m.cell_area(i) * m.land_fraction(i) * ice;
    }
    CHECK_NEAR(cold.ice_volume_m(), volume, 1e-9);
    CHECK_NEAR(cold.sea_level_change_m(), -0.917 * volume / (1.0 - m.land_area()), 1e-9);
    CHECK(cold.history().back().sea_level_change_m == cold.sea_level_change_m());
    CHECK(cold.history().back().global_temperature_c < cold.history().front().global_temperature_c);
    // A copy goes on by itself.
    Glaciation later = cold;
    later.step();
    CHECK(later.years() == 11000.0 && cold.years() == 10000.0);
    CHECK(later.climate().map().land_ice_m(MeshCellIndex{0}) == later.land_ice_m()[0]);
    // The orbit moves with the time.
    CHECK_NEAR(cold.star().params().axis_azimuth_deg, orbital_state(StarSystem(dim).params(), params.cycles, 10000.0).axis_azimuth_deg, 1e-9);

    // A bright star melts all but the ice of the highest mountains (some
    // planets have tropical peaks of 6 km and more, which keep theirs): far
    // less than under the dim one.
    StarSystemParams bright = fixed_star_system();
    bright.star_luminosity_solar = 1.15;
    Glaciation warm(planet, StarSystem(bright), climate, params);
    warm.advance(3000.0);
    CHECK(warm.ice_volume_m() < 0.5 * cold.ice_volume_m());

    // The snowfall formula instead of the precipitation model, under a star
    // dim enough for it on every planet.
    GlacialParams formula = params;
    formula.snowfall_from_precipitation = false;
    formula.snowfall_m_per_year = 1.0;
    StarSystemParams dimmer = fixed_star_system();
    dimmer.star_luminosity_solar = 0.9;
    Glaciation dry(planet, StarSystem(dimmer), climate, formula);
    // Its precipitation is solved on the climate, which it does not feed.
    CHECK(dry.climate() && !dry.climate().map().has_clouds());
    dry.advance(5000.0);
    CHECK(dry.ice_volume_m() > 0.0);
    CHECK(dry.climate() && dry.climate().precipitation().cell_count() == dry.climate().map().cell_count());
    // As after one step at a time.
    Glaciation stepped = dry;
    stepped.step();
    CHECK(stepped.climate() && stepped.climate() != dry.climate());

    GlacialParams bad = params;
    bad.step_years = 0.0;
    CHECK_THROWS(Glaciation(planet, StarSystem(dim), climate, bad));
    bad = params;
    bad.ice_flow_per_kyr = 2.0;
    CHECK_THROWS(Glaciation(planet, StarSystem(dim), climate, bad));
}

TEST_CASE(glaciation_reports_its_steps_and_stops_between_them) {
    const auto planet = std::make_shared<const ColumnPlanet>(climate_test_planet(0.7));
    ClimateParams climate;
    climate.grid_depth = 3;
    Glaciation ice(planet, StarSystem(fixed_star_system()), climate, GlacialParams{});
    Progress p;
    ice.advance(2000.0, ProgressSpan(&p));
    CHECK(ice.years() == 2000.0);
    CHECK(p.fraction() == 1.0);
    // Cancelled, it stays at its last whole step.
    Progress stop;
    stop.cancel();
    bool cancelled = false;
    try {
        ice.advance(3000.0, ProgressSpan(&stop));
    } catch (const Cancelled&) {
        cancelled = true;
    }
    CHECK(cancelled);
    CHECK(ice.years() == 2000.0);
}
