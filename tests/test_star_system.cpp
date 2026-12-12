// Tests of the star, the orbit, the spin and their slow cycles.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

using namespace sphorex;
using namespace sphorex::star;
using namespace sphorex_test;

namespace {

/// Longitude (radians) of the star in the body frame.
double star_longitude(const StarSystem& s, double t) {
    const Vec3 d = s.star_direction(t);
    return std::atan2(d.y, d.x);
}

double wrap_angle(double a) { return std::remainder(a, 2.0 * kPi); }

}  // namespace

TEST_CASE(kepler_equation_is_solved) {
    for (double e : {0.0, 0.1, 0.5, 0.9, 0.99}) {
        for (int i = -50; i < 50; ++i) {
            const double M = kPi * i / 50.0;
            const double E = solve_kepler(M, e);
            CHECK_NEAR(E - e * std::sin(E), M, 1e-12);
        }
    }
    CHECK_NEAR(solve_kepler(1.234, 0.0), 1.234, 1e-15);
}

TEST_CASE(star_system_third_law) {
    StarSystemParams p = fixed_star_system();
    CHECK_NEAR(StarSystem(p).year_days(), StarSystem::kSiderealYearDays, 1e-9);
    p.semi_major_axis_au = 4.0;  // T ∝ a^1.5
    CHECK_NEAR(StarSystem(p).year_days(), 8.0 * StarSystem::kSiderealYearDays, 1e-6);
    p.star_mass_solar = 4.0;  // T ∝ M^-0.5
    CHECK_NEAR(StarSystem(p).year_days(), 4.0 * StarSystem::kSiderealYearDays, 1e-6);
}

TEST_CASE(star_system_second_law_and_distance) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.4;
    const StarSystem s(p);
    const double T = s.year_days();
    // At periapsis (t = 0) and apoapsis (t = T/2).
    CHECK_NEAR(s.star_distance_au(0.0), 0.6, 1e-12);
    CHECK_NEAR(s.star_distance_au(0.5 * T), 1.4, 1e-12);
    // Equal areas in equal times: area swept in [t, t + dt] (fan of thin triangles).
    auto swept = [&](double t0, double dt) {
        double area = 0.0;
        Vec3 prev = s.planet_position_au(t0);
        for (int i = 1; i <= 2000; ++i) {
            const Vec3 next = s.planet_position_au(t0 + dt * i / 2000.0);
            area += 0.5 * cross(prev, next).length();
            prev = next;
        }
        return area;
    };
    const double dt = 0.05 * T;
    const double a0 = swept(0.0, dt);
    for (double t0 : {0.13 * T, 0.4 * T, 0.47 * T, 0.8 * T}) CHECK_NEAR(swept(t0, dt) / a0, 1.0, 1e-5);
    // A whole orbit sweeps the ellipse: π a b.
    double total = 0.0;
    for (int k = 0; k < 20; ++k) total += swept(k * dt, dt);
    CHECK_NEAR(total, kPi * std::sqrt(1.0 - 0.16), 1e-5);
}

TEST_CASE(star_system_seasons_follow_the_obliquity) {
    for (double obliquity : {0.0, 23.44, 60.0, 120.0}) {
        StarSystemParams p = fixed_star_system();
        p.obliquity_deg = obliquity;
        p.eccentricity = 0.2;
        const StarSystem s(p);
        const double eps = std::min(obliquity, 180.0 - obliquity) * kPi / 180.0;
        double lo = 10.0, hi = -10.0;
        for (int i = 0; i < 20000; ++i) {
            const double t = s.year_days() * i / 20000.0;
            CHECK_NEAR(s.star_direction(t).length(), 1.0, 1e-12);
            const double lat = s.subsolar_latitude(t);
            lo = std::min(lo, lat);
            hi = std::max(hi, lat);
        }
        CHECK_NEAR(hi, eps, 1e-4);
        CHECK_NEAR(lo, -eps, 1e-4);
    }
    // Azimuth 0: northern summer solstice at periapsis.
    StarSystemParams p = fixed_star_system();
    p.obliquity_deg = 30.0;
    const StarSystem s(p);
    CHECK_NEAR(s.subsolar_latitude(0.0), 30.0 * kPi / 180.0, 1e-9);
    CHECK_NEAR(s.subsolar_latitude(0.5 * s.year_days()), -30.0 * kPi / 180.0, 1e-9);
}

TEST_CASE(star_system_day_of_a_season) {
    StarSystemParams p;
    p.random = false;
    p.eccentricity = 0.3;
    p.obliquity_deg = 25.0;
    p.mean_anomaly_deg = 70.0;
    p.axis_azimuth_deg = 200.0;
    const StarSystem s(p);
    p.axis_azimuth_deg = 216.0;  // a glacial step later
    const StarSystem later(p);
    for (int i = 0; i < 20; ++i) {
        const double t = s.year_days() * i / 20.0;
        CHECK_NEAR(s.day_of_season(s.season(t + 1.0)), t + 1.0, 1e-6);
        // The same season: the star over the same latitude.
        CHECK_NEAR(s.subsolar_latitude(s.day_of_season(later.season(t))), later.subsolar_latitude(t), 1e-9);
    }
    // The solstice of the north.
    CHECK_NEAR(s.subsolar_latitude(s.day_of_season(0.0)), 25.0 * kPi / 180.0, 1e-9);
}

TEST_CASE(star_system_solar_day) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    p.obliquity_deg = 0.0;
    p.sidereal_day_hours = 20.0;
    const StarSystem s(p);
    const double sol = s.solar_day_hours();
    CHECK_NEAR(1.0 / sol, 1.0 / 20.0 - 1.0 / (24.0 * s.year_days()), 1e-15);
    // The star comes back to the same longitude after one solar day, and is on
    // the opposite side after half of one; it moves westwards (−longitude).
    for (double t : {0.0, 17.3, 200.0}) {
        CHECK_NEAR(wrap_angle(star_longitude(s, t + sol / 24.0) - star_longitude(s, t)), 0.0, 1e-9);
        CHECK_NEAR(std::abs(wrap_angle(star_longitude(s, t + sol / 48.0) - star_longitude(s, t))), kPi, 1e-9);
        CHECK(wrap_angle(star_longitude(s, t + 0.01) - star_longitude(s, t)) < 0.0);
    }
    // Retrograde spin: the solar day is shorter than the sidereal one.
    p.obliquity_deg = 180.0;
    CHECK(StarSystem(p).solar_day_hours() < 20.0);
}

TEST_CASE(star_system_tidal_lock) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    p.obliquity_deg = 0.0;
    p.sidereal_day_hours = 24.0 * StarSystem(p).year_days();
    const StarSystem s(p);
    CHECK(std::isinf(s.solar_day_hours()));
    const Vec3 d0 = s.star_direction(0.0);
    for (double t : {1.0, 50.0, 123.4, 1000.0}) CHECK_NEAR((s.star_direction(t) - d0).length(), 0.0, 1e-9);
}

TEST_CASE(star_system_irradiance) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    const StarSystem s(p);
    const Vec3 d = s.star_direction(3.0);
    CHECK_NEAR(s.irradiance(3.0, d * 5.0), StarSystem::kSolarConstant, 1e-9);
    CHECK(s.irradiance(3.0, -d) == 0.0);
    p.semi_major_axis_au = 2.0;
    p.star_luminosity_solar = 2.0;
    CHECK_NEAR(StarSystem(p).flux(0.0), 0.5 * StarSystem::kSolarConstant, 1e-9);
    // Without a luminosity it comes from the mass; a given one is kept.
    p.semi_major_axis_au = 1.0;
    p.star_mass_solar = 0.8;
    CHECK(StarSystem(p).params().star_luminosity_solar == 2.0);
    p.star_luminosity_solar = 0.0;
    CHECK_NEAR(StarSystem(p).params().star_luminosity_solar, std::pow(0.8, 3.5), 1e-12);
    CHECK_NEAR(StarSystem(p).flux(0.0), std::pow(0.8, 3.5) * StarSystem::kSolarConstant, 1e-9);
    p.star_luminosity_solar = -1.0;
    CHECK_THROWS(StarSystem(p));
}

TEST_CASE(daily_mean_insolation) {
    constexpr double kD = kPi / 180.0;
    // Equinox: 1/π at the equator, nothing at the poles.
    CHECK_NEAR(daily_mean_insolation_factor(0.0, 0.0), 1.0 / kPi, 1e-15);
    CHECK_NEAR(daily_mean_insolation_factor(90.0 * kD, 0.0), 0.0, 1e-12);
    // Solstice: polar day (sin δ at the pole) and polar night.
    CHECK_NEAR(daily_mean_insolation_factor(90.0 * kD, 23.0 * kD), std::sin(23.0 * kD), 1e-12);
    CHECK(daily_mean_insolation_factor(-80.0 * kD, 23.0 * kD) == 0.0);
    CHECK(daily_mean_insolation_factor(80.0 * kD, 23.0 * kD) > daily_mean_insolation_factor(0.0, 23.0 * kD));
    // Energy balance: the area-weighted mean over the sphere is 1/4 for any declination.
    for (double d : {0.0, 10.0, 23.44, 60.0, 90.0}) {
        double sum = 0.0;
        constexpr int kSteps = 4000;
        for (int i = 0; i < kSteps; ++i) {
            const double phi = -0.5 * kPi + kPi * (i + 0.5) / kSteps;
            sum += daily_mean_insolation_factor(phi, d * kD) * std::cos(phi) * (kPi / kSteps);
        }
        CHECK_NEAR(0.5 * sum, 0.25, 1e-6);
    }

    // It matches the instantaneous irradiance averaged over one turn (a very
    // long year keeps the declination fixed during the day).
    StarSystemParams p = fixed_star_system();
    p.semi_major_axis_au = 100.0;
    p.eccentricity = 0.0;
    p.obliquity_deg = 30.0;
    p.mean_anomaly_deg = -60.0;  // declination ≈ 15°
    const StarSystem s(p);
    const double day = s.solar_day_hours() / 24.0;
    for (double lat : {-70.0, -20.0, 0.0, 45.0, 80.0}) {
        const double phi = lat * kD;
        const Vec3 point{std::cos(phi), 0.0, std::sin(phi)};
        double sum = 0.0;
        constexpr int kSamples = 20000;
        for (int i = 0; i < kSamples; ++i) sum += s.irradiance(day * (i + 0.5) / kSamples, point);
        CHECK_NEAR(sum / kSamples, s.daily_mean_irradiance(0.5 * day, phi), 0.05);
    }
}

TEST_CASE(star_system_random_values) {
    StarSystemParams p;  // random by default
    p.max_obliquity_deg = 40.0;
    p.max_eccentricity = 0.3;
    bool differs = false;
    const StarSystemParams first = resolve_star_system(p, 1);
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        const StarSystemParams r = resolve_star_system(p, seed);
        CHECK(!r.random);
        CHECK(r.obliquity_deg >= 0.0 && r.obliquity_deg <= 40.0);
        CHECK(r.eccentricity >= 0.0 && r.eccentricity <= 0.3);
        CHECK(r.axis_azimuth_deg >= 0.0 && r.axis_azimuth_deg < 360.0);
        if (r.obliquity_deg != first.obliquity_deg) differs = true;
    }
    CHECK(differs);
    CHECK(resolve_star_system(p, 7).obliquity_deg == resolve_star_system(p, 7).obliquity_deg);
    CHECK(StarSystem(p, 7).params().obliquity_deg == resolve_star_system(p, 7).obliquity_deg);
    // Fixed parameters are kept as they are.
    const StarSystemParams f = fixed_star_system();
    CHECK(resolve_star_system(f, 7).obliquity_deg == f.obliquity_deg);

    StarSystemParams bad = fixed_star_system();
    bad.eccentricity = 1.0;
    CHECK_THROWS(StarSystem(bad));
    bad = fixed_star_system();
    bad.sidereal_day_hours = 0.0;
    CHECK_THROWS(StarSystem(bad));
}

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

TEST_CASE(star_system_body_axes_turn_with_the_day) {
    StarSystemParams p;
    p.random = false;
    p.obliquity_deg = 30.0;
    p.sidereal_day_hours = 20.0;
    const StarSystem s(p);
    for (double t : {0.0, 0.3, 12.7, 200.0}) {
        const StarSystem::BodyAxes a = s.body_axes(t);
        CHECK_NEAR(a.x.length(), 1.0, 1e-12);
        CHECK_NEAR(a.y.length(), 1.0, 1e-12);
        CHECK_NEAR(dot(a.x, a.y), 0.0, 1e-12);
        CHECK_NEAR((cross(a.x, a.y) - a.z).length(), 0.0, 1e-12);
        CHECK_NEAR((a.z - s.spin_axis()).length(), 0.0, 1e-12);
        // The star, from the orbital frame into the body frame.
        const Vec3 p_au = s.planet_position_au(t);
        const Vec3 to_star = -p_au.normalized();
        const Vec3 d = s.star_direction(t);
        CHECK_NEAR((d.x * a.x + d.y * a.y + d.z * a.z - to_star).length(), 0.0, 1e-9);
        // After a sidereal day the planet faces the stars the same way again.
        CHECK_NEAR((s.body_axes(t + 20.0 / 24.0).x - a.x).length(), 0.0, 1e-9);
        CHECK((s.body_axes(t + 5.0 / 24.0).x - a.x).length() > 0.5);
    }
}
