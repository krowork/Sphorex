#include "sphorex/star/moon.hpp"
#include "detail.hpp"

#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace sphorex::star {

namespace {

constexpr std::uint64_t kMoonStream = 0x4D4F4F4E4D4F4F4Eull;  // "MOONMOON"
constexpr double kSolarMassKg = 1.98847e30;
constexpr double kSecondsPerDay = 86400.0;
constexpr double kDaysPerYear = 365.25;

using detail::fraction;
using detail::kDeg;
constexpr detail::Require require{"moon"};

/// Mass (kg) of a ball of this radius (km) and density (g/cm³).
double ball_mass_kg(double radius_km, double density_g_cm3) {
    const double r = radius_km * 1000.0;
    return 4.0 / 3.0 * kPi * r * r * r * density_g_cm3 * 1000.0;
}

/// Angular radius (radians) of a ball of this radius seen from this far.
double angular_radius_of(double radius, double distance) { return std::asin(std::min(radius / distance, 1.0)); }

void check(const MoonParams& p, double planet_radius_km) {
    require(planet_radius_km > 0.0, "the planet's radius must be positive");
    require(p.radius_km > 0.0, "radius must be positive");
    require(p.density_g_cm3 > 0.0, "density must be positive");
    require(p.planet_density_g_cm3 > 0.0, "the planet's density must be positive");
    require(p.albedo >= 0.0 && p.albedo <= 1.0, "albedo must be in [0, 1]");
    require(p.semi_major_axis_km > 0.0, "semi-major axis must be positive");
    require(p.eccentricity >= 0.0 && p.eccentricity < 1.0, "eccentricity must be in [0, 1)");
    require(p.inclination_deg >= 0.0 && p.inclination_deg <= 90.0, "inclination must be in [0, 90] degrees");
    require(p.node_regression_years >= 0.0, "the period of the nodes must not be negative");
    require(p.apsidal_precession_years >= 0.0, "the period of the periapsis must not be negative");
}

}  // namespace

MoonParams resolve_moon(const MoonParams& params, std::uint64_t seed) {
    MoonParams p = params;
    if (!p.random) return p;
    std::mt19937_64 rng(derive_seed(seed, kMoonStream));
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    p.node_longitude_deg = 360.0 * unit(rng);
    p.periapsis_argument_deg = 360.0 * unit(rng);
    p.mean_anomaly_deg = 360.0 * unit(rng);
    p.random = false;
    return p;
}

double disc_seen(double light, double blocker, double d) {
    d = std::abs(d);
    if (blocker <= 0.0 || d >= light + blocker) return 1.0;
    if (light <= 0.0) return d < blocker ? 0.0 : 1.0;  // a point
    if (d <= blocker - light) return 0.0;               // all of it behind
    const double a2 = light * light, b2 = blocker * blocker;
    double covered;
    if (d <= light - blocker) {
        covered = kPi * b2;  // all of the blocker in front of it
    } else {
        // The lens where the two discs overlap.
        const double ca = std::clamp((d * d + a2 - b2) / (2.0 * d * light), -1.0, 1.0);
        const double cb = std::clamp((d * d + b2 - a2) / (2.0 * d * blocker), -1.0, 1.0);
        const double k = (-d + light + blocker) * (d + light - blocker) * (d - light + blocker) * (d + light + blocker);
        covered = a2 * std::acos(ca) + b2 * std::acos(cb) - 0.5 * std::sqrt(std::max(k, 0.0));
    }
    return std::clamp(1.0 - covered / (kPi * a2), 0.0, 1.0);
}

const char* phase_name(double phase) {
    constexpr const char* kNames[] = {"new",  "waxing crescent", "first quarter", "waxing gibbous",
                                      "full", "waning gibbous",  "last quarter",  "waning crescent"};
    return kNames[static_cast<int>(std::floor(fraction(phase) * 8.0 + 0.5)) % 8];
}

MoonFate moon_fate(const MoonParams& params, const StarSystem& star, double planet_radius_km) {
    if (!params.present) return MoonFate::None;
    check(params, planet_radius_km);
    const double planet_mass = ball_mass_kg(planet_radius_km, params.planet_density_g_cm3);
    const double mass = ball_mass_kg(params.radius_km, params.density_g_cm3);
    const double roche = params.radius_km * std::cbrt(2.0 * planet_mass / mass);
    const double periapsis = params.semi_major_axis_km * (1.0 - params.eccentricity);
    if (periapsis < std::max(roche, planet_radius_km + params.radius_km)) return MoonFate::Torn;
    // Hill sphere at the planet's periapsis, where it is smallest.
    const StarSystemParams& s = star.params();
    const double hill = s.semi_major_axis_au * (1.0 - s.eccentricity) * StarSystem::kAuKm *
                        std::cbrt(planet_mass / (3.0 * s.star_mass_solar * kSolarMassKg));
    if (params.semi_major_axis_km * (1.0 + params.eccentricity) > 0.5 * hill) return MoonFate::Escaped;
    return MoonFate::Kept;
}

Moon::Moon(const MoonParams& params, const StarSystem& star, double planet_radius_km, std::uint64_t seed)
    : params_(resolve_moon(params, seed)), star_(star), planet_radius_km_(planet_radius_km) {
    require(params_.present, "the planet has no moon (present = false)");
    switch (moon_fate(params_, star_, planet_radius_km)) {
        case MoonFate::Torn: require(false, "inside the Roche limit: the planet's tides would tear it apart"); break;
        case MoonFate::Escaped: require(false, "past half the Hill sphere: the star would take it away"); break;
        default: break;
    }
    planet_mass_kg_ = ball_mass_kg(planet_radius_km, params_.planet_density_g_cm3);
    mass_kg_ = ball_mass_kg(params_.radius_km, params_.density_g_cm3);
    const double a = params_.semi_major_axis_km * 1000.0;
    month_days_ = 2.0 * kPi * std::sqrt(a * a * a / (kGravitation * (planet_mass_kg_ + mass_kg_))) / kSecondsPerDay;
}

double Moon::synodic_month_days() const noexcept {
    // Prograde orbits lag behind the star that the planet's own orbit moves.
    const double sense = params_.retrograde ? -1.0 : 1.0;
    return 1.0 / std::abs(1.0 / month_days_ - sense / star_.year_days());
}

double Moon::roche_limit_km() const noexcept { return params_.radius_km * std::cbrt(2.0 * planet_mass_kg_ / mass_kg_); }

double Moon::mean_anomaly(double t_days) const {
    // The third law gives the turn among the stars; the periapsis runs ahead
    // of it, so the moon comes back to it a little later (the anomalistic
    // month, 27.55 days for the Moon).
    double turns = t_days / month_days_ + params_.mean_anomaly_deg / 360.0;
    if (params_.apsidal_precession_years > 0.0) turns -= t_days / kDaysPerYear / params_.apsidal_precession_years;
    return 2.0 * kPi * fraction(turns);
}

Moon::OrbitPlane Moon::plane(double t_days) const {
    const MoonParams& p = params_;
    const double years = t_days / kDaysPerYear;
    // The star drives the nodes against the moon's motion and the periapsis
    // with it: a retrograde orbit turns them the other way round the pole.
    // The argument is measured the way the moon goes, from the node, so it
    // gains both turns whichever way that is.
    const double regression = p.node_regression_years > 0.0 ? 2.0 * kPi * fraction(years / p.node_regression_years) : 0.0;
    const double precession =
        p.apsidal_precession_years > 0.0 ? 2.0 * kPi * fraction(years / p.apsidal_precession_years) : 0.0;
    const double node = p.node_longitude_deg * kDeg - (p.retrograde ? -regression : regression);
    const double argument = p.periapsis_argument_deg * kDeg + precession + regression;
    // Retrograde: the same plane, gone round the other way (its pole flipped).
    const double i = (p.retrograde ? 180.0 - p.inclination_deg : p.inclination_deg) * kDeg;
    const Vec3 ascending{std::cos(node), std::sin(node), 0.0};
    const Vec3 n{std::sin(i) * std::sin(node), -std::sin(i) * std::cos(node), std::cos(i)};
    const Vec3 ahead = cross(n, ascending);
    const Vec3 to_periapsis = std::cos(argument) * ascending + std::sin(argument) * ahead;
    return {to_periapsis, cross(n, to_periapsis), n};
}

Vec3 Moon::to_body(const Vec3& v, double t_days) const {
    const StarSystem::BodyAxes b = star_.body_axes(t_days);
    return {dot(v, b.x), dot(v, b.y), dot(v, b.z)};
}

Vec3 Moon::orbital_position_km(double t_days) const {
    const double e = params_.eccentricity;
    const double a = params_.semi_major_axis_km;
    const double m = mean_anomaly(t_days);
    const double E = solve_kepler(m < kPi ? m : m - 2.0 * kPi, e);  // the same turn, in [-π, π)
    const OrbitPlane o = plane(t_days);
    return a * (std::cos(E) - e) * o.p + a * std::sqrt(1.0 - e * e) * std::sin(E) * o.q;
}

std::vector<Vec3> Moon::orbit_km(double t_days, int count) const {
    const double e = params_.eccentricity;
    const double a = params_.semi_major_axis_km;
    const OrbitPlane o = plane(t_days);
    std::vector<Vec3> points;
    points.reserve(static_cast<std::size_t>(std::max(count, 0)));
    for (int i = 0; i < count; ++i) {
        const double E = 2.0 * kPi * i / count;
        points.push_back(to_body(a * (std::cos(E) - e) * o.p + a * std::sqrt(1.0 - e * e) * std::sin(E) * o.q, t_days));
    }
    return points;
}

Vec3 Moon::position_km(double t_days) const { return to_body(orbital_position_km(t_days), t_days); }

StarSystem::BodyAxes Moon::axes(double t_days) const {
    // A steady turn, once per orbit: it faces the planet when it is at its
    // mean place, and rocks around that as it runs ahead or lags behind.
    const OrbitPlane o = plane(t_days);
    const double m = mean_anomaly(t_days);
    const Vec3 x = -(std::cos(m) * o.p + std::sin(m) * o.q);
    const Vec3 z = o.n;
    return {to_body(x, t_days), to_body(cross(z, x), t_days), to_body(z, t_days)};
}

Vec3 Moon::star_direction(double t_days) const {
    const Vec3 from_star = star_.planet_position_au(t_days) * StarSystem::kAuKm + orbital_position_km(t_days);
    return to_body(-from_star.normalized(), t_days);
}

double Moon::phase_angle(double t_days) const {
    return angle_between(star_direction(t_days), -position_km(t_days).normalized());
}

double Moon::illuminated_fraction(double t_days) const { return 0.5 * (1.0 + std::cos(phase_angle(t_days))); }

double Moon::phase(double t_days) const {
    // Elongation from the star seen from the planet, along the moon's own way round.
    const Vec3 to_star = -star_.planet_position_au(t_days).normalized();
    const Vec3 to_moon = orbital_position_km(t_days).normalized();
    const double ahead = dot(cross(to_star, to_moon), plane(t_days).n);
    return fraction(std::atan2(ahead, dot(to_star, to_moon)) / (2.0 * kPi));
}

double Moon::angular_radius(double t_days) const { return angular_radius_of(params_.radius_km, distance_km(t_days)); }

double Moon::starlight_on_moon(double t_days) const {
    const Vec3 moon = orbital_position_km(t_days);
    const Vec3 from_star = star_.planet_position_au(t_days) * StarSystem::kAuKm + moon;
    const double star_radius = star_.params().star_radius_solar * StarSystem::kSolarRadiusKm;
    const double d = moon.length();
    return disc_seen(angular_radius_of(star_radius, from_star.length()), angular_radius_of(planet_radius_km_, d),
                     angle_between(-from_star.normalized(), -moon / d));
}

double Moon::starlight_at(double t_days, const Vec3& point_km) const {
    const Vec3 to_star =
        to_body(-star_.planet_position_au(t_days) * StarSystem::kAuKm, t_days) - point_km;
    const Vec3 to_moon = position_km(t_days) - point_km;
    if (dot(to_star, to_moon) <= 0.0) return 1.0;  // the moon is behind the point
    const double star_radius = star_.params().star_radius_solar * StarSystem::kSolarRadiusKm;
    return disc_seen(angular_radius_of(star_radius, to_star.length()),
                     angular_radius_of(params_.radius_km, to_moon.length()),
                     angle_between(to_star.normalized(), to_moon.normalized()));
}

}  // namespace sphorex::star
