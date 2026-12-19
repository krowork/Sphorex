// Tests of the zonal climate.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>

using namespace sphorex;
using namespace sphorex::climate;
using namespace sphorex::star;
using namespace sphorex_test;

namespace {

/// The zonal model has no sea ice (no latent heat), so ice reacts faster:
/// it is tuned with darker ice and a weaker greenhouse than the map.
ClimateParams zonal_params() {
    ClimateParams p;
    p.albedo_ice = 0.65;
    p.olr_a_wm2 = 207.0;
    p.tolerance_k = 1e-3;  // finer than the default, for the energy balance and the symmetry
    return p;
}

}  // namespace

TEST_CASE(climate_earth_like) {
    const ZonalClimate z(StarSystem(fixed_star_system()), zonal_params());
    CHECK(z.converged());
    // Energy balance of the periodic state; the transport conserves energy.
    CHECK_NEAR(z.absorbed_wm2(), z.emitted_wm2(), 0.01);
    const double t = z.global_annual_mean_temperature();
    CHECK(t > 8.0 && t < 20.0);
    // Warm tropics, frozen poles, ice caps on a small share of the surface.
    const int n = z.bands();
    CHECK(z.annual_mean(n / 2) > 20.0);
    CHECK(z.ice_season(0) == 1.0 || z.ice_season(0) > 0.99);
    CHECK(z.ice_season(n - 1) > 0.99);
    CHECK(z.ice_season(n / 2) < 1e-6);
    CHECK(z.permanent_ice_area() > 0.01 && z.permanent_ice_area() < 0.2);
    // Areas sum to one; interpolation agrees with the samples.
    double area = 0.0;
    for (int j = 0; j < n; ++j) area += z.band_area(j);
    CHECK_NEAR(area, 1.0, 1e-12);
    CHECK_NEAR(z.temperature(0.0, z.band_latitude(10)), z.sample(0, 10), 1e-12);
    CHECK_NEAR(z.temperature(z.year_days() * 3.0, z.band_latitude(10)), z.sample(0, 10), 1e-9);
    // Lapse rate above the sea only.
    CHECK_NEAR(z.surface_temperature(5.0, 0.3, 2.0), z.temperature(5.0, 0.3) - 13.0, 1e-12);
    CHECK_NEAR(z.surface_temperature(5.0, 0.3, -3.0), z.temperature(5.0, 0.3), 1e-12);
}

TEST_CASE(climate_seasons_follow_the_star) {
    // Circular orbit: the south is the north half a year later.
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    const ZonalClimate z(StarSystem(p), zonal_params());
    const int n = z.bands();
    const int steps = z.samples_per_year();
    for (int k = 0; k < steps; k += 7) {
        for (int j = 0; j < n; j += 5) {
            CHECK_NEAR(z.sample(k, j), z.sample((k + steps / 2) % steps, n - 1 - j), 0.01);
        }
    }
    // Mid-latitudes have seasons (mild ones over the deep mixed layer of the
    // sea); ice caps grow in winter and shrink in summer.
    CHECK(z.annual_max(n / 4) - z.annual_min(n / 4) > 3.0);
    // (Checked on the northern hemisphere: with a circular orbit the global
    // ice area hardly changes, one cap grows as the other shrinks.)
    double lo = 1.0;
    double hi = 0.0;
    for (int k = 0; k < steps; ++k) {
        double ice = 0.0;
        for (int j = n / 2; j < n; ++j) ice += z.band_area(j) * z.ice_cover(z.sample(k, j));
        lo = std::min(lo, ice);
        hi = std::max(hi, ice);
    }
    CHECK(hi > lo + 0.005);

    // Without obliquity nor eccentricity there are no seasons.
    p.obliquity_deg = 0.0;
    const ZonalClimate flat(StarSystem(p), zonal_params());
    for (int j = 0; j < n; ++j) CHECK(flat.annual_max(j) - flat.annual_min(j) < 0.01);

    // A strongly tilted planet is warmer at the poles than at the equator.
    p.obliquity_deg = 80.0;
    const ZonalClimate tilted(StarSystem(p), zonal_params());
    CHECK(tilted.annual_mean(0) > tilted.annual_mean(n / 2));
    CHECK(tilted.annual_mean(n - 1) > tilted.annual_mean(n / 2));
}

TEST_CASE(climate_ice_albedo_hysteresis) {
    const StarSystem earth(fixed_star_system());
    ClimateParams cold = zonal_params();
    cold.initial_temperature_c = -50.0;
    // The same star allows a partly frozen planet and a snowball.
    const ZonalClimate warm(earth, zonal_params());
    const ZonalClimate snowball(earth, cold);
    CHECK(snowball.converged());
    CHECK(snowball.permanent_ice_area() > 0.999);
    CHECK(snowball.global_annual_mean_temperature() < warm.global_annual_mean_temperature() - 30.0);
    CHECK_NEAR(snowball.absorbed_wm2(), snowball.emitted_wm2(), 0.01);

    // A dimmer star freezes the planet, a brighter one melts all the ice.
    StarSystemParams p = fixed_star_system();
    p.star_luminosity_solar = 0.9;
    CHECK(ZonalClimate(StarSystem(p), zonal_params()).permanent_ice_area() > 0.999);
    p.star_luminosity_solar = 1.15;
    CHECK(ZonalClimate(StarSystem(p), zonal_params()).ice_area(0.0) < 1e-3);
    // So does a stronger greenhouse.
    ClimateParams greenhouse = zonal_params();
    greenhouse.olr_a_wm2 = 180.0;
    CHECK(ZonalClimate(earth, greenhouse).ice_area(0.0) < 1e-3);
}

TEST_CASE(climate_rejects_invalid_parameters) {
    const StarSystem earth(fixed_star_system());
    ClimateParams p = zonal_params();
    p.bands = 2;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.steps_per_year = 4;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.olr_b_wm2k = 0.0;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.mixed_layer_depth_m = -1.0;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.albedo_ice = 1.5;
    CHECK_THROWS(ZonalClimate(earth, p));
}
