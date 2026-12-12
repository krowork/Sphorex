#include "sphorex/star/star_system.hpp"
#include "detail.hpp"

#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>

namespace sphorex::star {

namespace {

constexpr std::uint64_t kStarStream = 0x5354415253595354ull;  // "STARSYST"

using detail::fraction;
using detail::kDeg;
constexpr detail::Require require{"star system"};

}  // namespace

StarSystemParams resolve_star_system(const StarSystemParams& params, std::uint64_t seed) {
    StarSystemParams p = params;
    if (!p.random) return p;
    require(p.max_eccentricity >= 0.0 && p.max_eccentricity < 1.0, "max_eccentricity must be in [0, 1)");
    require(p.max_obliquity_deg >= 0.0 && p.max_obliquity_deg <= 180.0, "max_obliquity_deg must be in [0, 180]");
    std::mt19937_64 rng(derive_seed(seed, kStarStream));
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const double u = unit(rng);
    p.eccentricity = p.max_eccentricity * u * u;  // biased towards round orbits
    unit(rng);  // once the direction of the periapsis: the draws after it stay the same
    p.mean_anomaly_deg = 360.0 * unit(rng);
    // Uniform over the spherical cap of the allowed axes (uniform in cos ε).
    const double cos_max = std::cos(p.max_obliquity_deg * kDeg);
    p.obliquity_deg = std::acos(1.0 - unit(rng) * (1.0 - cos_max)) / kDeg;
    p.axis_azimuth_deg = 360.0 * unit(rng);
    p.rotation_deg = 360.0 * unit(rng);
    p.random = false;
    return p;
}

double main_sequence_luminosity(double mass_solar) { return std::pow(mass_solar, 3.5); }

double main_sequence_radius(double mass_solar) {
    return mass_solar <= 1.0 ? std::pow(mass_solar, 0.8) : std::pow(mass_solar, 0.57);
}

double solve_kepler(double mean_anomaly, double e) {
    // Newton's method from a starting point that converges for all e < 1.
    double E = e < 0.8 ? mean_anomaly : (mean_anomaly >= 0.0 ? kPi : -kPi);
    for (int i = 0; i < 50; ++i) {
        const double f = E - e * std::sin(E) - mean_anomaly;
        const double step = f / (1.0 - e * std::cos(E));
        E -= step;
        if (std::abs(step) < 1e-15) break;
    }
    return E;
}

double daily_mean_insolation_factor(double latitude, double declination) {
    return detail::insolation_factor(std::sin(latitude), std::cos(latitude), std::sin(declination),
                                     std::cos(declination));
}

StarSystem::StarSystem(const StarSystemParams& params, std::uint64_t seed)
    : params_(resolve_star_system(params, seed)) {
    const StarSystemParams& p = params_;
    require(p.star_mass_solar > 0.0, "star mass must be positive");
    require(p.star_luminosity_solar >= 0.0, "star luminosity must not be negative");
    if (p.star_luminosity_solar == 0.0) params_.star_luminosity_solar = main_sequence_luminosity(p.star_mass_solar);
    require(p.star_radius_solar >= 0.0, "star radius must not be negative");
    if (p.star_radius_solar == 0.0) params_.star_radius_solar = main_sequence_radius(p.star_mass_solar);
    require(p.semi_major_axis_au > 0.0, "semi-major axis must be positive");
    require(p.eccentricity >= 0.0 && p.eccentricity < 1.0, "eccentricity must be in [0, 1)");
    require(p.obliquity_deg >= 0.0 && p.obliquity_deg <= 180.0, "obliquity must be in [0, 180] degrees");
    require(p.sidereal_day_hours > 0.0, "sidereal day must be positive");

    // Third law: T [years] = sqrt(a³ / M).
    year_days_ = kSiderealYearDays *
                 std::sqrt(p.semi_major_axis_au * p.semi_major_axis_au * p.semi_major_axis_au / p.star_mass_solar);
    mean_motion_ = 2.0 * kPi / year_days_;

    // The axis leans towards the side of the orbit opposite the periapsis, plus
    // the azimuth: with azimuth 0 the north pole faces the star at periapsis.
    const double eps = p.obliquity_deg * kDeg;
    const double phi = (180.0 + p.axis_azimuth_deg) * kDeg;
    axis_ = {std::sin(eps) * std::cos(phi), std::sin(eps) * std::sin(phi), std::cos(eps)};
    // Equinox line: normal × axis, normalised; defined for every obliquity.
    equinox_ = {-std::sin(phi), std::cos(phi), 0.0};
    equinox_normal_ = cross(axis_, equinox_);
}

double StarSystem::solar_day_hours() const noexcept {
    const double year_hours = 24.0 * year_days_;
    const double sense = params_.obliquity_deg <= 90.0 ? 1.0 : -1.0;
    const double rate = 1.0 / params_.sidereal_day_hours - sense / year_hours;  // solar days per hour
    if (std::abs(rate) < 1e-12 / params_.sidereal_day_hours) return std::numeric_limits<double>::infinity();
    return 1.0 / std::abs(rate);
}

OrbitState StarSystem::orbit_state(double t_days) const {
    const double e = params_.eccentricity;
    OrbitState s;
    // Reduce through the fraction of the orbit to keep precision for large t.
    const double turns = fraction(t_days / year_days_ + params_.mean_anomaly_deg / 360.0 + 0.5);
    s.mean_anomaly = 2.0 * kPi * turns - kPi;
    s.eccentric_anomaly = solve_kepler(s.mean_anomaly, e);
    const double half = 0.5 * s.eccentric_anomaly;
    s.true_anomaly = 2.0 * std::atan2(std::sqrt(1.0 + e) * std::sin(half), std::sqrt(1.0 - e) * std::cos(half));
    s.distance_au = params_.semi_major_axis_au * (1.0 - e * std::cos(s.eccentric_anomaly));
    return s;
}

Vec3 StarSystem::planet_position_au(double t_days) const {
    const OrbitState s = orbit_state(t_days);
    return {s.distance_au * std::cos(s.true_anomaly), s.distance_au * std::sin(s.true_anomaly), 0.0};
}

StarSystem::BodyAxes StarSystem::body_axes(double t_days) const {
    const double theta =
        2.0 * kPi * fraction(t_days * 24.0 / params_.sidereal_day_hours) + params_.rotation_deg * kDeg;
    const double c = std::cos(theta);
    const double sn = std::sin(theta);
    return {c * equinox_ + sn * equinox_normal_, -sn * equinox_ + c * equinox_normal_, axis_};
}

Vec3 StarSystem::star_direction(double t_days) const {
    const OrbitState s = orbit_state(t_days);
    const Vec3 to_star{-std::cos(s.true_anomaly), -std::sin(s.true_anomaly), 0.0};
    const BodyAxes body = body_axes(t_days);
    return Vec3{dot(to_star, body.x), dot(to_star, body.y), dot(to_star, body.z)}.normalized();
}

double StarSystem::subsolar_latitude(double t_days) const {
    return latitude(star_direction(t_days));
}

double StarSystem::season(double t_days) const {
    const double turns = (orbit_state(t_days).true_anomaly - params_.axis_azimuth_deg * kDeg) / (2.0 * kPi);
    return 2.0 * kPi * fraction(turns);
}

double StarSystem::day_of_season(double season) const {
    // True, eccentric and then mean anomaly (Kepler's equation).
    const double e = params_.eccentricity;
    const double half = 0.5 * (season + params_.axis_azimuth_deg * kDeg);
    const double eccentric = 2.0 * std::atan2(std::sqrt(1.0 - e) * std::sin(half), std::sqrt(1.0 + e) * std::cos(half));
    const double mean = eccentric - e * std::sin(eccentric);
    return year_days_ * fraction(mean / (2.0 * kPi) - params_.mean_anomaly_deg / 360.0);
}

double StarSystem::star_angular_radius(double t_days) const {
    const double ratio = params_.star_radius_solar * kSolarRadiusKm / (star_distance_au(t_days) * kAuKm);
    return std::asin(std::min(ratio, 1.0));
}

double StarSystem::flux(double t_days) const {
    const double r = star_distance_au(t_days);
    return kSolarConstant * params_.star_luminosity_solar / (r * r);
}

double StarSystem::irradiance(double t_days, const Vec3& surface_dir) const {
    const double c = dot(surface_dir.normalized(), star_direction(t_days));
    return c > 0.0 ? flux(t_days) * c : 0.0;
}

double StarSystem::daily_mean_irradiance(double t_days, double latitude) const {
    return flux(t_days) * daily_mean_insolation_factor(latitude, subsolar_latitude(t_days));
}

}  // namespace sphorex::star
