// Sphorex star — a moon of the planet, as it really moves and shines.
//
// Nothing about it is made up for the picture: what is seen follows from the
// bodies and their orbits.
//
//  * Orbit: Keplerian around the planet, in the orbital (inertial) frame of
//    the star system, tilted `inclination_deg` from the planet's orbit, either way round. Its
//    period comes from Newton's form of the third law with the masses of the
//    planet and the moon (each from its radius and density), so a heavier
//    planet or a nearer moon goes round faster. Its nodes and its periapsis
//    turn slowly, as the star's pull makes them do (the Moon's in 18.6 and
//    8.85 years).
//  * Spin: tidally locked. It turns once per orbit at a steady rate while it
//    goes round at Kepler's changing speed, so it rocks a little to and fro
//    (libration in longitude, up to about 2e radians) and, as its axis is the
//    normal of its orbit, nods north and south by the inclination seen from
//    the planet's equator (libration in latitude).
//  * Phases: lit by the star from where it really is: the lit share of its
//    disc is (1 + cos i) / 2, where i is the phase angle (star–moon–planet).
//    The month of the phases (synodic) is longer than the turn among the
//    stars (sidereal), as the planet goes on round its star meanwhile.
//  * Eclipses: the share of the star's disc that the planet hides from the
//    moon (eclipse of the moon) or that the moon hides from a point (eclipse
//    of the star), from the true sizes and distances of the three discs.
//  * Left out: the planet's own small turn around their common centre, and
//    of the star's pull all but the slow turns of the orbit: it also makes
//    the Moon's month 27.32 days instead of the 27.28 of the third law.
//  * It can only be where a moon can stay: not inside the Roche limit (the
//    planet's tides would tear it into a ring) nor past half the Hill sphere
//    (the star would pull it away). moon_fate() says which.
//
// The planet's frame is the body frame of star_system.hpp, in km.
#pragma once

#include "sphorex/star/star_system.hpp"
#include "sphorex/types.hpp"

#include <cstdint>
#include <vector>

namespace sphorex::star {

/// Defaults are those of the Moon and the Earth.
struct MoonParams {
    bool present = true;  ///< false = the planet has no moon

    // The bodies.
    double radius_km = 1737.4;
    double density_g_cm3 = 3.344;
    double albedo = 0.12;                ///< geometric albedo (the Moon is as dark as old asphalt)
    double planet_density_g_cm3 = 5.514;  ///< with the planet's radius, its mass

    // Orbit around the planet.
    double semi_major_axis_km = 384399.0;
    double eccentricity = 0.0549;       ///< [0, 1)
    double inclination_deg = 5.145;     ///< tilt from the planet's orbital plane, [0, 90]
    /// Which way it goes round: false = the way the planet goes round the star
    /// (prograde), true = the other way (retrograde, as Triton round Neptune).
    bool retrograde = false;
    double node_longitude_deg = 0.0;    ///< ascending node, from the planet's periapsis
    double periapsis_argument_deg = 0.0;  ///< from the ascending node
    double mean_anomaly_deg = 0.0;      ///< at t = 0
    /// Periods (years of the planet) of the turns that the star drives, among the stars:
    /// of the nodes (against the moon's motion) and of the periapsis (with
    /// it); 0 = none.
    double node_regression_years = 18.6;
    double apsidal_precession_years = 8.85;

    /// true: the node, the periapsis and the mean anomaly are drawn from the
    /// seed (the values above are ignored).
    bool random = true;

    friend bool operator==(const MoonParams&, const MoonParams&) = default;
};

/// The same parameters with the random values drawn from `seed` (unchanged if
/// params.random is false). The result has random = false.
[[nodiscard]] MoonParams resolve_moon(const MoonParams& params, std::uint64_t seed);

/// Share (0..1) of a disc of angular radius `light` that is still seen when a
/// disc of angular radius `blocker` stands `separation` from its centre
/// (radians; the discs are taken as flat).
[[nodiscard]] double disc_seen(double light, double blocker, double separation);

/// The name of a phase of the moon (Moon::phase(), 0..1): new, waxing
/// crescent, first quarter, waxing gibbous, full, waning gibbous, last
/// quarter or waning crescent, the nearest of the eight.
[[nodiscard]] const char* phase_name(double phase);

/// Whether a moon can be where its parameters put it.
enum class MoonFate {
    None,     ///< present = false
    Kept,     ///< it goes round the planet
    Torn,     ///< its periapsis is inside the Roche limit: the tides tear it into a ring
    Escaped,  ///< its apoapsis is past half the Hill sphere: the star takes it
};
/// Throws std::invalid_argument for parameters out of range.
[[nodiscard]] MoonFate moon_fate(const MoonParams& params, const StarSystem& star, double planet_radius_km);

class Moon {
public:
    /// Newton's constant (m³ kg⁻¹ s⁻²).
    static constexpr double kGravitation = 6.6743e-11;

    /// Resolves the random values with `seed`. Throws std::invalid_argument
    /// for parameters out of range or a moon that cannot stay there
    /// (moon_fate() is not Kept). Keeps a copy of the star system.
    Moon(const MoonParams& params, const StarSystem& star, double planet_radius_km, std::uint64_t seed = 0);

    /// Resolved parameters (random = false).
    [[nodiscard]] const MoonParams& params() const noexcept { return params_; }
    [[nodiscard]] const StarSystem& star_system() const noexcept { return star_; }
    [[nodiscard]] double planet_radius_km() const noexcept { return planet_radius_km_; }
    [[nodiscard]] double planet_mass_kg() const noexcept { return planet_mass_kg_; }
    [[nodiscard]] double mass_kg() const noexcept { return mass_kg_; }

    /// Turn among the stars (days): T = 2π √(a³ / G(M + m)).
    [[nodiscard]] double sidereal_month_days() const noexcept { return month_days_; }
    /// From new moon to new moon (days): 1/S = 1/T ∓ 1/year.
    [[nodiscard]] double synodic_month_days() const noexcept;
    /// Roche limit of a rigid moon (km): R (2 M / m)^(1/3).
    [[nodiscard]] double roche_limit_km() const noexcept;

    /// Where it is at t, from the planet's centre (km): in the orbital frame
    /// and in the body frame of the planet.
    [[nodiscard]] Vec3 orbital_position_km(double t_days) const;
    [[nodiscard]] Vec3 position_km(double t_days) const;
    [[nodiscard]] double distance_km(double t_days) const { return orbital_position_km(t_days).length(); }
    /// `count` points round its orbit as it lies at t (body frame, km), from
    /// the periapsis on, in the moon's sense.
    [[nodiscard]] std::vector<Vec3> orbit_km(double t_days, int count) const;
    /// Its own axes at t in the body frame of the planet: x towards where the
    /// planet stands on average in its sky (the centre of the near side), z
    /// its spin axis (the normal of its orbit).
    [[nodiscard]] StarSystem::BodyAxes axes(double t_days) const;

    /// Unit direction from the moon to the star at t, body frame.
    [[nodiscard]] Vec3 star_direction(double t_days) const;
    /// Phase angle (radians, [0, π]): between the star and the planet seen
    /// from the moon. 0 = full, π = new.
    [[nodiscard]] double phase_angle(double t_days) const;
    /// Lit share of its disc seen from the planet: (1 + cos i) / 2.
    [[nodiscard]] double illuminated_fraction(double t_days) const;
    /// Phase in the month (0..1): 0 = new, 0.25 = first quarter, 0.5 = full,
    /// 0.75 = last quarter. It grows as it waxes.
    [[nodiscard]] double phase(double t_days) const;
    /// Angular radius (radians) seen from the planet's centre.
    [[nodiscard]] double angular_radius(double t_days) const;

    /// Share of the star's disc that the planet leaves seen from the moon's
    /// centre: 1 = no eclipse, 0 = total.
    [[nodiscard]] double starlight_on_moon(double t_days) const;
    /// Share of the star's disc that the moon leaves seen from a point of the
    /// planet (body frame, km): 1 = no eclipse, 0 = total. The planet itself
    /// is not counted: on its night side it hides the star anyway.
    [[nodiscard]] double starlight_at(double t_days, const Vec3& point_km) const;

private:
    /// The orbit's plane at t: towards the periapsis, 90° ahead, the normal
    /// (orbital frame).
    struct OrbitPlane {
        Vec3 p, q, n;
    };
    [[nodiscard]] OrbitPlane plane(double t_days) const;
    [[nodiscard]] double mean_anomaly(double t_days) const;
    /// From the orbital frame to the body frame at t.
    [[nodiscard]] Vec3 to_body(const Vec3& v, double t_days) const;

    MoonParams params_;
    StarSystem star_;
    double planet_radius_km_ = 0.0;
    double planet_mass_kg_ = 0.0;
    double mass_kg_ = 0.0;
    double month_days_ = 0.0;
};

}  // namespace sphorex::star
