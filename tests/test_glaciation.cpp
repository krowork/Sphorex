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
using namespace sphorex_test;

TEST_CASE(orbital_cycles) {
    const StarSystemParams now = fixed_star_system();
    const OrbitalCycleParams cycles;
    const StarSystemParams same = orbital_state(now, cycles, 0.0);
    CHECK_NEAR(same.obliquity_deg, now.obliquity_deg, 1e-12);
    CHECK_NEAR(same.eccentricity, now.eccentricity, 1e-12);
    CHECK_NEAR(same.axis_azimuth_deg, now.axis_azimuth_deg, 1e-12);
    // Precession turns the axis once per period; the obliquity and the
    // eccentricity peak a quarter of their periods in.
    CHECK_NEAR(orbital_state(now, cycles, 0.5 * cycles.precession_kyr * 1000.0).axis_azimuth_deg,
               now.axis_azimuth_deg + 180.0, 1e-9);
    CHECK_NEAR(orbital_state(now, cycles, 0.25 * cycles.obliquity_kyr * 1000.0).obliquity_deg,
               now.obliquity_deg + cycles.obliquity_amplitude_deg, 1e-9);
    CHECK_NEAR(orbital_state(now, cycles, 0.25 * cycles.eccentricity_kyr * 1000.0).eccentricity,
               now.eccentricity + cycles.eccentricity_amplitude, 1e-9);
    // The eccentricity never goes negative.
    CHECK(orbital_state(now, cycles, 0.75 * cycles.eccentricity_kyr * 1000.0).eccentricity == 0.0);
    CHECK(StarSystem(orbital_state(now, cycles, 12345.0)).year_days() > 0.0);
}

TEST_CASE(glaciation) {
    const auto planet = std::make_shared<const VoxelPlanet>(climate_test_planet(0.7));
    ClimateParams climate;
    climate.grid_depth = 3;
    GlacialParams params;  // snow from the precipitation model

    // A dim star: ice sheets grow, cool the planet and lower the sea.
    StarSystemParams dim = fixed_star_system();
    dim.star_luminosity_solar = 0.95;
    Glaciation cold(planet, StarSystem(dim), climate, params);
    CHECK(cold.years() == 0.0 && cold.history().size() == 1u);
    CHECK(cold.ice_volume_m() == 0.0 && cold.sea_level_change_m() == 0.0);
    cold.advance(9500.0);  // whole steps
    CHECK(cold.years() == 10000.0);
    CHECK(cold.history().size() == 11u);
    CHECK(cold.ice_volume_m() > 0.0 && cold.ice_sheet_area() > 0.0);
    const ClimateMap& m = cold.climate();
    CHECK(cold.shared_precipitation() && cold.shared_precipitation()->cell_count() == m.cell_count());
    CHECK(m.has_clouds());  // the previous step's clouds shade and warm it
    CHECK(m.converged());
    double volume = 0.0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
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
    CHECK(later.climate().land_ice_m(0) == later.land_ice_m()[0]);
    // The orbit moves with the time.
    CHECK_NEAR(cold.star_params().axis_azimuth_deg, orbital_state(StarSystem(dim).params(), params.cycles, 10000.0).axis_azimuth_deg, 1e-9);

    // A bright star melts every flake.
    StarSystemParams bright = fixed_star_system();
    bright.star_luminosity_solar = 1.08;
    Glaciation warm(planet, StarSystem(bright), climate, params);
    warm.advance(3000.0);
    CHECK(warm.ice_volume_m() == 0.0);

    // The snowfall formula instead of the precipitation model.
    GlacialParams formula = params;
    formula.snowfall_from_precipitation = false;
    formula.snowfall_m_per_year = 1.0;
    Glaciation dry(planet, StarSystem(dim), climate, formula);
    CHECK(dry.shared_precipitation() == nullptr);
    dry.advance(5000.0);
    CHECK(dry.ice_volume_m() > 0.0);

    GlacialParams bad = params;
    bad.step_years = 0.0;
    CHECK_THROWS(Glaciation(planet, StarSystem(dim), climate, bad));
    bad = params;
    bad.ice_flow_per_kyr = 2.0;
    CHECK_THROWS(Glaciation(planet, StarSystem(dim), climate, bad));
}
