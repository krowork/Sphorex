// Sphorex star — a star seen from the planet: Keplerian orbit and spin.
//
// The planet stays still in its own frame (the grid frame, with the rotation
// axis along +z) and the star moves across its sky. Everything is a pure
// function of the time t, in days, so a viewer can run time at any speed (or
// stop it) and a climate model can sample any instant.
//
// Frames:
//  * Orbital (inertial) frame: the star is at the origin and the orbit lies in
//    the xy plane, with the periapsis on the x axis; the planet moves
//    counter-clockwise seen from +z.
//  * Body frame: z is the spin axis (tilted `obliquity` from the orbit normal
//    towards `axis_azimuth`, measured in the orbital plane from the periapsis);
//    x is the prime meridian, which turns once per sidereal day.
//
// The orbit follows Kepler's laws: the period comes from the third law
// (T² = a³ / M in years, AU and solar masses), and the position from Kepler's
// equation M = E − e sin E, so the planet sweeps equal areas in equal times.
// The solar day is not a parameter: it results from the sidereal day and the
// orbital motion.
#pragma once

#include "sphorex/types.hpp"

#include <cstdint>

namespace sphorex::star {

struct StarSystemParams {
    // Star.
    double star_mass_solar = 1.0;        ///< sets the year (third law)
    /// Sets the irradiance (≥ 0); 0 = that of a main-sequence star of this
    /// mass (main_sequence_luminosity).
    double star_luminosity_solar = 0.0;
    /// Sets the size of its disc (≥ 0); 0 = that of a main-sequence star of
    /// this mass (main_sequence_radius). Only eclipses depend on it.
    double star_radius_solar = 0.0;

    // Orbit.
    double semi_major_axis_au = 1.0;
    double eccentricity = 0.0167;         ///< [0, 1)
    double mean_anomaly_deg = 0.0;         ///< mean anomaly at t = 0 (0 = at periapsis)

    // Spin.
    double obliquity_deg = 23.44;     ///< tilt of the spin axis from the orbit normal; > 90 = retrograde
    double axis_azimuth_deg = 0.0;    ///< direction of the tilt, from the periapsis (0 = northern summer at periapsis)
    double sidereal_day_hours = 23.934;  ///< rotation period relative to the stars (> 0)
    double rotation_deg = 0.0;        ///< rotation angle of the prime meridian at t = 0

    // Randomisation.
    /// true: eccentricity, mean anomaly, obliquity, axis azimuth and rotation
    /// phase are drawn from the seed (the values above are ignored).
    bool random = true;
    double max_eccentricity = 0.1;   ///< upper bound of the random eccentricity
    double max_obliquity_deg = 45.0;  ///< upper bound of the random obliquity

    friend bool operator==(const StarSystemParams&, const StarSystemParams&) = default;
};

/// The same parameters with the random values drawn from `seed` (unchanged if
/// params.random is false). The result has random = false.
[[nodiscard]] StarSystemParams resolve_star_system(const StarSystemParams& params, std::uint64_t seed);

/// Luminosity of a main-sequence star (solar units) from its mass: M^3.5.
[[nodiscard]] double main_sequence_luminosity(double mass_solar);

/// Radius of a main-sequence star (solar units) from its mass: M^0.8 up to
/// one solar mass, M^0.57 above.
[[nodiscard]] double main_sequence_radius(double mass_solar);

/// Solves Kepler's equation M = E − e sin E for the eccentric anomaly E
/// (radians, same turn as M). Requires 0 ≤ e < 1.
[[nodiscard]] double solve_kepler(double mean_anomaly, double eccentricity);

/// Fraction of the normal-incidence flux received, on average over one turn,
/// by a horizontal surface at latitude φ when the star is at declination δ:
///   (h₀ sin φ sin δ + cos φ cos δ sin h₀) / π,  cos h₀ = −tan φ tan δ,
/// where h₀ is the half-length of the day (0 = polar night, π = polar day).
[[nodiscard]] double daily_mean_insolation_factor(double latitude, double declination);

/// Position of the planet on its orbit at one instant.
struct OrbitState {
    double mean_anomaly = 0.0;       ///< radians, [-π, π)
    double eccentric_anomaly = 0.0;  ///< radians
    double true_anomaly = 0.0;       ///< radians, angle from the periapsis
    double distance_au = 0.0;        ///< star–planet distance
};

class StarSystem {
public:
    /// Solar constant: irradiance at 1 AU from a star of 1 solar luminosity (W/m²).
    static constexpr double kSolarConstant = 1361.0;
    /// The Sun's radius (km) and the astronomical unit (km).
    static constexpr double kSolarRadiusKm = 695700.0;
    static constexpr double kAuKm = 149597870.7;
    /// Earth's sidereal year for a = 1 AU around 1 solar mass (days).
    static constexpr double kSiderealYearDays = 365.256363;

    /// Resolves the random values with `seed` (see resolve_star_system).
    /// Throws std::invalid_argument for a non-positive mass, semi-major axis
    /// or day, a negative luminosity, or an eccentricity outside [0, 1).
    explicit StarSystem(const StarSystemParams& params, std::uint64_t seed = 0);

    /// Resolved parameters (random = false, the luminosity and the radius > 0).
    [[nodiscard]] const StarSystemParams& params() const noexcept { return params_; }

    /// Orbital period (days), from Kepler's third law.
    [[nodiscard]] double year_days() const noexcept { return year_days_; }
    [[nodiscard]] double sidereal_day_hours() const noexcept { return params_.sidereal_day_hours; }
    /// Mean solar day (hours): 1/P_sol = 1/P_sid ∓ 1/T (− prograde, + retrograde).
    /// Infinite for a tidally locked planet (P_sid = T, prograde).
    [[nodiscard]] double solar_day_hours() const noexcept;

    [[nodiscard]] OrbitState orbit_state(double t_days) const;
    /// Planet position in the orbital frame (AU).
    [[nodiscard]] Vec3 planet_position_au(double t_days) const;
    /// Spin axis in the orbital frame (unit vector).
    [[nodiscard]] Vec3 spin_axis() const noexcept { return axis_; }

    /// The axes of the body frame (x, y and the spin axis z) at time t, as unit
    /// vectors of the orbital frame: a direction d of the body frame is
    /// d.x·x + d.y·y + d.z·z there. The orbital frame does not turn, so what
    /// is fixed in it (the far stars) turns once per sidereal day around the
    /// planet.
    struct BodyAxes {
        Vec3 x, y, z;
    };
    [[nodiscard]] BodyAxes body_axes(double t_days) const;

    /// Unit direction from the planet's centre to the star, in the body frame.
    [[nodiscard]] Vec3 star_direction(double t_days) const;
    [[nodiscard]] double star_distance_au(double t_days) const { return orbit_state(t_days).distance_au; }
    /// Latitude (radians) of the point where the star is at the zenith.
    [[nodiscard]] double subsolar_latitude(double t_days) const;
    /// Season at t: the angle (radians, [0, 2π)) the planet has turned around
    /// the star since the northern summer solstice.
    [[nodiscard]] double season(double t_days) const;
    /// The first time from t = 0 (days, [0, year)) with that season.
    [[nodiscard]] double day_of_season(double season) const;
    /// Angular radius (radians) of the star's disc seen from the planet at t.
    [[nodiscard]] double star_angular_radius(double t_days) const;
    /// Irradiance at normal incidence (W/m²) at the current distance.
    [[nodiscard]] double flux(double t_days) const;
    /// Irradiance on a horizontal surface whose outward direction (body
    /// frame, need not be unit) is `surface_dir`; 0 on the night side.
    [[nodiscard]] double irradiance(double t_days, const Vec3& surface_dir) const;
    /// Irradiance on a horizontal surface at `latitude` (radians), averaged
    /// over one turn of the planet (W/m²), with the star's declination and
    /// distance taken at t. It is also the mean over all longitudes at t, so
    /// it stays meaningful for a tidally locked planet. Includes polar day
    /// and polar night; its area-weighted mean over the sphere is flux / 4.
    [[nodiscard]] double daily_mean_irradiance(double t_days, double latitude) const;

private:
    StarSystemParams params_;
    double year_days_ = 0.0;
    double mean_motion_ = 0.0;   ///< radians per day
    Vec3 axis_;                  ///< spin axis (orbital frame)
    Vec3 equinox_;               ///< body x at rotation 0 (orbital frame), ⟂ axis
    Vec3 equinox_normal_;        ///< axis × equinox
};

}  // namespace sphorex::star
