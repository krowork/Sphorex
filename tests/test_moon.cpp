// Tests of the moon: that it moves and shines as the real Moon does.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <cmath>
#include <string>

using namespace sphorex;
using namespace sphorex::star;
using namespace sphorex_test;

namespace {

constexpr double kEarthRadiusKm = 6371.0;

MoonParams fixed_moon() {
    MoonParams p;
    p.random = false;
    return p;
}

/// The Earth's Moon around the Earth.
Moon the_moon(MoonParams p = fixed_moon()) { return Moon(p, StarSystem(fixed_star_system()), kEarthRadiusKm); }

/// The first time after t0 (days) when the phase crosses `phase`, to a second.
double next_phase(const Moon& m, double t0, double phase) {
    auto past = [&](double t) { return std::remainder(m.phase(t) - phase, 1.0); };
    double t = t0;
    while (!(past(t) < 0.0 && past(t + 0.25) >= 0.0)) t += 0.25;
    double lo = t, hi = t + 0.25;
    for (int i = 0; i < 40; ++i) {
        const double mid = 0.5 * (lo + hi);
        (past(mid) < 0.0 ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

}  // namespace

TEST_CASE(moon_has_the_moons_months) {
    const Moon m = the_moon();
    // Mass from radius and density: 7.35e22 kg and 5.97e24 kg.
    CHECK_NEAR(m.mass_kg() / 7.346e22, 1.0, 0.01);
    CHECK_NEAR(m.planet_mass_kg() / 5.972e24, 1.0, 0.01);
    // Newton's third law gives the sidereal month, and the planet's year the
    // synodic one: 27.28 and 29.49 days for two bodies alone. (The Sun's pull
    // makes the Moon's own 27.32 and 29.53, which is not modelled.)
    CHECK_NEAR(m.sidereal_month_days(), 27.28, 0.01);
    CHECK_NEAR(m.synodic_month_days(), 29.49, 0.01);
    // A nearer moon goes round faster: T ∝ a^1.5.
    MoonParams near = fixed_moon();
    near.semi_major_axis_km /= 4.0;
    CHECK_NEAR(the_moon(near).sidereal_month_days(), m.sidereal_month_days() / 8.0, 1e-9);
}

TEST_CASE(moon_follows_kepler) {
    const Moon m = the_moon();
    const MoonParams& p = m.params();
    double nearest = 1e300, farthest = 0.0;
    for (int i = 0; i < 4000; ++i) {
        const double d = m.distance_km(m.sidereal_month_days() * i / 4000.0);
        nearest = std::min(nearest, d);
        farthest = std::max(farthest, d);
    }
    CHECK_NEAR(nearest, p.semi_major_axis_km * (1.0 - p.eccentricity), 50.0);
    CHECK_NEAR(farthest, p.semi_major_axis_km * (1.0 + p.eccentricity), 50.0);
    // Tilted by the inclination from the planet's orbit: its height over it.
    double highest = 0.0;
    for (int i = 0; i < 4000; ++i) {
        const Vec3 r = m.orbital_position_km(m.sidereal_month_days() * i / 4000.0);
        highest = std::max(highest, std::asin(r.z / r.length()));
    }
    CHECK_NEAR(highest / kPi * 180.0, p.inclination_deg, 0.01);
    // Back where it was among the stars after a sidereal month (without the slow turns).
    MoonParams still = fixed_moon();
    still.node_regression_years = still.apsidal_precession_years = 0.0;
    const Moon s = the_moon(still);
    CHECK(((s.orbital_position_km(s.sidereal_month_days()) - s.orbital_position_km(0.0)).length()) < 1e-3);
}

TEST_CASE(moon_phases_follow_the_star) {
    const Moon m = the_moon();
    const double t_new = next_phase(m, 0.0, 0.0);
    const double t_full = next_phase(m, t_new, 0.5);
    const double t_next_new = next_phase(m, t_new + 1.0, 0.0);
    // From new moon to new moon: a synodic month (the eccentricity moves each
    // new moon by hours).
    CHECK_NEAR(t_next_new - t_new, m.synodic_month_days(), 0.6);
    // New: dark, towards the star. Full: lit, opposite it.
    CHECK(m.illuminated_fraction(t_new) < 0.01);
    CHECK(m.illuminated_fraction(t_full) > 0.99);
    CHECK(dot(m.position_km(t_new).normalized(), m.star_system().star_direction(t_new)) > 0.99);
    CHECK(dot(m.position_km(t_full).normalized(), m.star_system().star_direction(t_full)) < -0.99);
    // Waxing in between: half lit at the first quarter.
    const double t_quarter = next_phase(m, t_new, 0.25);
    CHECK(t_quarter > t_new && t_quarter < t_full);
    CHECK_NEAR(m.illuminated_fraction(t_quarter), 0.5, 0.01);
}

TEST_CASE(moon_can_go_round_the_other_way) {
    const Moon ahead = the_moon();
    MoonParams p = fixed_moon();
    p.retrograde = true;
    const Moon back = the_moon(p);
    // It turns about the other pole of the planet's orbit, as far tilted.
    auto turn = [](const Moon& m) { return cross(m.orbital_position_km(0.0), m.orbital_position_km(0.5)).z; };
    CHECK(turn(ahead) > 0.0);
    CHECK(turn(back) < 0.0);
    double highest = 0.0;
    for (int k = 0; k < 400; ++k) {
        const Vec3 at = back.orbital_position_km(k * back.sidereal_month_days() / 400.0);
        highest = std::max(highest, std::asin(std::abs(at.z) / at.length()));
    }
    CHECK_NEAR(highest / kPi * 180.0, p.inclination_deg, 0.01);
    // Same sidereal month, but it meets the star again sooner: 1/27.28 + 1/365.25.
    CHECK_NEAR(back.sidereal_month_days(), ahead.sidereal_month_days(), 1e-12);
    const double synodic = 1.0 / (1.0 / back.sidereal_month_days() + 1.0 / back.star_system().year_days());
    CHECK_NEAR(back.synodic_month_days(), synodic, 1e-9);
    // Twelve full moons on, the hours the eccentricity moves each one average
    // out, and the turns of the nodes and the periapsis do not change the month.
    auto lunation = [](const Moon& m) {
        const double first = next_phase(m, 0.0, 0.5);
        double full = first;
        for (int k = 0; k < 12; ++k) full = next_phase(m, full + 1.0, 0.5);
        return (full - first) / 12.0;
    };
    CHECK_NEAR(lunation(back), synodic, 0.05);
    CHECK_NEAR(lunation(ahead), ahead.synodic_month_days(), 0.05);
}

TEST_CASE(moon_shows_one_face_and_librates) {
    const Moon m = the_moon();
    double most = 0.0;
    for (int i = 0; i < 2000; ++i) {
        const double t = m.sidereal_month_days() * i / 2000.0;
        const Vec3 to_planet = -m.position_km(t).normalized();
        const StarSystem::BodyAxes a = m.axes(t);
        // The near side faces the planet, to within the libration.
        most = std::max(most, std::acos(std::min(1.0, dot(to_planet, a.x))));
        CHECK_NEAR(dot(a.x, a.z), 0.0, 1e-12);
        CHECK_NEAR(dot(a.y, a.z), 0.0, 1e-12);
    }
    // Longitude up to about 2e (6.3 deg); latitude up to the inclination.
    CHECK(most > 5.0 * kPi / 180.0);
    CHECK(most < 9.0 * kPi / 180.0);
}

TEST_CASE(disc_seen_is_the_overlap_of_discs) {
    CHECK_NEAR(disc_seen(1.0, 1.0, 2.5), 1.0, 1e-15);
    CHECK_NEAR(disc_seen(1.0, 2.0, 0.5), 0.0, 1e-15);
    CHECK_NEAR(disc_seen(1.0, 0.5, 0.0), 0.75, 1e-12);  // an annulus
    CHECK_NEAR(disc_seen(1.0, 1.0, 0.0), 0.0, 1e-12);
    // Half a disc behind a much larger one whose edge goes through its centre.
    CHECK_NEAR(disc_seen(1.0e-3, 1.0, 1.0), 0.5, 1e-3);
    // Seen less as the blocker comes nearer.
    double before = 1.0;
    for (double d = 2.0; d >= 0.0; d -= 0.05) {
        const double seen = disc_seen(1.0, 0.8, d);
        CHECK(seen <= before + 1e-12);
        before = seen;
    }
}

TEST_CASE(moon_eclipses_happen_at_the_nodes) {
    // In the planet's orbital plane every full moon eclipses the moon and every
    // new moon the star; tilted 5 degrees, nearly none do.
    MoonParams flat = fixed_moon();
    flat.inclination_deg = 0.0;
    flat.eccentricity = 0.0;
    const Moon f = the_moon(flat);
    const double t_new = next_phase(f, 0.0, 0.0);
    const double t_full = next_phase(f, t_new, 0.5);
    CHECK(f.starlight_on_moon(t_full) < 1e-9);  // total: the Earth's shadow is wider than the Moon
    CHECK(f.starlight_on_moon(t_new) == 1.0);
    // The moon's shadow: under it, at the point of the planet nearest it. Near
    // the periapsis of the planet the star looks larger than the moon: a ring
    // of it is left (an annular eclipse).
    const Vec3 under = f.position_km(t_new).normalized() * kEarthRadiusKm;
    const double seen = f.starlight_at(t_new, under);
    const double ring = f.star_system().star_angular_radius(t_new);
    const double moon = f.params().radius_km / (f.distance_km(t_new) - kEarthRadiusKm);
    CHECK_NEAR(seen, 1.0 - (moon / ring) * (moon / ring), 1e-3);
    CHECK(seen < 0.1);
    // A quarter of the way round the planet the star stands on the horizon, clear.
    const Vec3 aside = cross(under, Vec3{0.0, 0.0, 1.0}).normalized() * kEarthRadiusKm;
    CHECK(f.starlight_at(t_new, aside) == 1.0);
    CHECK(f.starlight_at(t_full, under) == 1.0);

    const Moon m = the_moon();
    int eclipses = 0;
    for (int i = 0; i < 12; ++i) {
        const double t = next_phase(m, m.synodic_month_days() * i, 0.5);
        if (m.starlight_on_moon(t) < 1.0) ++eclipses;
    }
    CHECK(eclipses <= 3);
}

TEST_CASE(moon_must_be_where_it_can_stay) {
    const StarSystem star(fixed_star_system());
    CHECK(moon_fate(fixed_moon(), star, kEarthRadiusKm) == MoonFate::Kept);
    MoonParams p = fixed_moon();
    p.present = false;
    CHECK(moon_fate(p, star, kEarthRadiusKm) == MoonFate::None);
    p = fixed_moon();
    p.semi_major_axis_km = 9000.0;  // inside the Roche limit (~9500 km)
    CHECK(moon_fate(p, star, kEarthRadiusKm) == MoonFate::Torn);
    CHECK_THROWS(Moon(p, star, kEarthRadiusKm));
    p.semi_major_axis_km = 1.0e6;  // past half the Earth's Hill sphere (~740 000 km)
    CHECK(moon_fate(p, star, kEarthRadiusKm) == MoonFate::Escaped);
    p = fixed_moon();
    p.eccentricity = 1.0;
    CHECK_THROWS((void)moon_fate(p, star, kEarthRadiusKm));
}

TEST_CASE(moon_phases_have_names) {
    CHECK(std::string(phase_name(0.0)) == "new");
    CHECK(std::string(phase_name(0.99)) == "new");
    CHECK(std::string(phase_name(0.14)) == "waxing crescent");
    CHECK(std::string(phase_name(0.25)) == "first quarter");
    CHECK(std::string(phase_name(0.5)) == "full");
    CHECK(std::string(phase_name(0.75)) == "last quarter");
    CHECK(std::string(phase_name(0.85)) == "waning crescent");
}

TEST_CASE(moon_is_drawn_from_the_seed) {
    const MoonParams a = resolve_moon(MoonParams{}, 1);
    const MoonParams b = resolve_moon(MoonParams{}, 2);
    CHECK(!a.random);
    CHECK(a == resolve_moon(MoonParams{}, 1));
    CHECK(a.mean_anomaly_deg != b.mean_anomaly_deg);
    CHECK(a.radius_km == MoonParams{}.radius_km);
}

TEST_CASE(planet_models_have_a_moon_that_does_not_change_the_climate) {
    procgen::PlanetConfig c;
    c.voxels.grid.depth = 4;
    c.voxels.grid.num_shells = 12;
    c.climate.steps_per_year = 24;
    const procgen::PlanetModels a = procgen::build_planet_models(c);
    CHECK(a.moon_fate == MoonFate::Kept);
    CHECK(a.moon.has_value());
    procgen::PlanetConfig far = c;
    far.moon.semi_major_axis_km = 2.0e6;
    CHECK(procgen::same_climate(c, far));
    const procgen::PlanetModels b = procgen::build_planet_models(far, 0.0, &a);
    CHECK(b.moon_fate == MoonFate::Escaped);
    CHECK(!b.moon.has_value());
    CHECK(b.climate == a.climate);  // reused, not solved again
}
