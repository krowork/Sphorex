// CloudField: the travelling lows, their winds and clouds, and the weather they make.
#include "sphorex/clouds/clouds.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace sphorex::clouds {

namespace {

/// Westerly shear (m/s per km, times the sine of the latitude) that feeds
/// storms of full strength.
constexpr double kStormShear = 1.0;
/// Storms are born within these latitudes (degrees).
constexpr double kStormLow = 25.0;
constexpr double kStormHigh = 70.0;
/// How much they change the rain (log of the factor where they add most
/// clouds), and how far around them it is drier for it (storm radii).
constexpr double kStormRain = 2.0;
constexpr double kStormReach = 2.2;
/// Where they reach less than this the rain stays as it is.
constexpr double kLeastReach = 1e-3;
/// Where the model already rains this much (mm per day) they add half as
/// much: there is little water left to fall.
constexpr double kHeavyRain = 10.0;

/// A vertex whose rain the storms change, to exp(gain − b·reach) times it.
struct Touched {
    std::size_t vertex;
    double gain, reach;
};

/// The b that keeps the total of the rain (per vertex) over the touched ones,
/// `before` (> 0).
double drying(const std::vector<Touched>& touched, const std::vector<double>& rain, double before) {
    double b = 0.0;
    for (int i = 0; i < 50; ++i) {  // Newton: the total is convex and falls with b
        double total = 0.0;
        double slope = 0.0;
        for (const Touched& t : touched) {
            const double r = rain[t.vertex] * std::exp(t.gain - b * t.reach);
            total += r;
            slope += r * t.reach;
        }
        if (std::abs(total - before) <= 1e-12 * before || slope <= 0.0) break;
        b += (total - before) / slope;
    }
    return b;
}

/// The climate's mean temperature by latitude (radians) at one time: that of
/// bands of latitude, interpolated between their middles.
class ZonalTemperature {
public:
    static constexpr std::size_t kBands = 18;
    static constexpr double kBand = kPi / kBands;

    ZonalTemperature(const climate::ClimateMap& climate, double t_days) {
        std::array<double, kBands> area{};
        for (std::size_t i = 0; i < climate.cell_count(); ++i) {
            const auto b = static_cast<std::size_t>(
                std::clamp((climate.cell_latitude(i) + 0.5 * kPi) / kBand, 0.0, static_cast<double>(kBands - 1)));
            mean_[b] += climate.cell_area(i) * climate.cell_temperature(t_days, i);
            area[b] += climate.cell_area(i);
        }
        for (std::size_t b = 0; b < kBands; ++b) {
            if (area[b] > 0.0) mean_[b] /= area[b];
            else if (b > 0) mean_[b] = mean_[b - 1];
        }
    }

    double operator()(double latitude) const {
        const double x = std::clamp((latitude + 0.5 * kPi) / kBand - 0.5, 0.0, static_cast<double>(kBands - 1));
        const std::size_t b = std::min(static_cast<std::size_t>(x), kBands - 2);
        const double w = x - static_cast<double>(b);
        return mean_[b] * (1.0 - w) + mean_[b + 1] * w;
    }

private:
    std::array<double, kBands> mean_{};
};

}  // namespace

std::vector<CloudField::Track> CloudField::tracks(const Model& now, double first, double last) const {
    using detail::unit;
    std::vector<Track> out;
    if (params_.storms == 0) return out;
    const SurfaceMesh& mesh = climate_.map().mesh();
    // The shear that feeds the storms, by latitude: its mean around the
    // planet in each of kBands bands per hemisphere.
    constexpr std::size_t kBands = 9;
    constexpr double kBand = (kStormHigh - kStormLow) / kBands;
    const std::vector<Vec3>& vertices = mesh.vertices();
    std::array<std::array<double, kBands>, 2> shear{};
    std::array<std::array<double, kBands>, 2> area{};
    for (std::size_t v = 0; v < vertices.size(); ++v) {
        const double latitude = std::asin(std::clamp(vertices[v].z, -1.0, 1.0)) * 180.0 / kPi;
        const double band = (std::abs(latitude) - kStormLow) / kBand;
        if (band < 0.0 || band >= static_cast<double>(kBands)) continue;
        const auto b = static_cast<std::size_t>(band);
        const std::size_t side = latitude >= 0.0 ? 0 : 1;
        shear[side][b] += mesh.vertex_area(v) * now.shear[v] * std::abs(vertices[v].z);
        area[side][b] += mesh.vertex_area(v);
    }
    const double step_s = kTrackStepDays * detail::kSecondsPerDay;
    for (std::size_t side = 0; side < 2; ++side) {
        std::array<double, kBands> feed{};
        double sum = 0.0;
        double peak = 0.0;
        for (std::size_t b = 0; b < kBands; ++b) {
            feed[b] = area[side][b] > 0.0 ? shear[side][b] / area[side][b] : 0.0;
            peak = std::max(peak, feed[b]);
            feed[b] = feed[b] * feed[b] + 1e-9;
            sum += feed[b];
        }
        for (int s = 0; s < params_.storms; ++s) {
            // Each place in the series has one low after another, the places
            // evenly out of step.
            const double phase = (s + 0.5 * static_cast<double>(side)) / params_.storms;
            const auto from = static_cast<std::int64_t>(std::floor(first / params_.storm_days - phase));
            const auto to = static_cast<std::int64_t>(std::floor(last / params_.storm_days - phase));
            for (std::int64_t cycle = from; cycle <= to; ++cycle) {
                std::uint64_t h = mix64(seed_ ^ mix64(0x57021ull + 2u * static_cast<std::uint64_t>(s) + side) ^
                                        static_cast<std::uint64_t>(cycle));
                // Spread around the planet, not to pile up.
                const double longitude = 2.0 * kPi * ((s * 0.618034) + 0.15 * unit(h = mix64(h)) + 0.381966 * static_cast<double>(cycle % 1000));
                double pick = (0.5 + 0.5 * unit(h = mix64(h))) * sum;
                std::size_t b = 0;
                while (b + 1 < kBands && pick > feed[b]) pick -= feed[b++];
                const double latitude =
                    (kStormLow + kBand * (static_cast<double>(b) + std::clamp(pick / feed[b], 0.0, 1.0))) * kPi / 180.0;
                Track t;
                t.birth_days = (static_cast<double>(cycle) + phase) * params_.storm_days;
                t.turn = side == 0 ? 1.0 : -1.0;
                t.strength = std::min(1.2, peak / kStormShear) * (0.85 + 0.25 * unit(h = mix64(h)));
                Vec3 at{std::cos(latitude) * std::cos(longitude), std::cos(latitude) * std::sin(longitude),
                        t.turn * std::sin(latitude)};
                const double end = std::min(last, t.birth_days + params_.storm_days);
                t.places.push_back(at);
                for (double d = t.birth_days; d < end; d += kTrackStepDays) {
                    at = (at + CloudField::at(probe_on(mesh, at), now.steering) * (step_s / radius_m_)).normalized();
                    t.places.push_back(at);
                }
                out.push_back(std::move(t));
            }
        }
    }
    return out;
}

std::vector<CloudField::Storm> CloudField::storms_at(const std::vector<Track>& tracks, double weather_days) const {
    std::vector<Storm> out;
    for (const Track& t : tracks) {
        const double days = weather_days - t.birth_days;
        if (days <= 0.0 || days >= params_.storm_days) continue;
        const double x = days / kTrackStepDays;
        const std::size_t i = std::min(static_cast<std::size_t>(x), t.places.size() - 2);
        const double w = std::min(1.0, x - static_cast<double>(i));
        const double grown = std::sin(kPi * days / params_.storm_days);
        out.push_back({(t.places[i] * (1.0 - w) + t.places[i + 1] * w).normalized(), t.strength * grown, t.turn});
    }
    return out;
}

std::vector<CloudField::Storm> CloudField::storms(double t_days, double weather_days) const {
    return storms_at(tracks(model(t_days), weather_days, weather_days), weather_days);
}

Vec3 CloudField::storm_wind(const std::vector<Storm>& storms, const Vec3& dir) const {
    // A vortex: the wind grows with the distance to storm_radius_km and
    // falls off beyond.
    const double radius = params_.storm_radius_km * 1000.0 / radius_m_;  // radians
    Vec3 wind;
    for (const Storm& s : storms) {
        const double r2 = (dir - s.center).length_squared() / (radius * radius);
        if (r2 > 12.0) continue;
        // |center × dir| is the sine of the distance.
        wind += cross(s.center, dir) * (s.turn * s.strength * params_.storm_wind_ms / radius * std::exp(0.5 * (1.0 - r2)));
    }
    return wind;
}

double CloudField::storm_clouds(const std::vector<Storm>& storms, const Vec3& dir) const {
    const double radius = params_.storm_radius_km * 1000.0 / radius_m_;
    double change = 0.0;
    for (const Storm& s : storms) {
        const Vec3 offset = dir - s.center;
        if (offset.length_squared() > 20.0 * radius * radius) continue;
        const TangentFrame f = tangent_frame(s.center);
        const double east = dot(offset, f.east) / radius;
        const double pole = s.turn * dot(offset, f.north) / radius;
        auto bump = [&](double x, double y, double size) {
            return std::exp(-((east - x) * (east - x) + (pole - y) * (pole - y)) / (size * size));
        };
        change += s.strength * (bump(0.4, 0.3, 1.1) - bump(-1.3, -0.7, 1.1));
    }
    return change;
}

CloudField::Weather CloudField::weather(double t_days, double weather_days) const {
    const Model now = model(t_days);
    return weather_of(now, storms_at(tracks(now, weather_days, weather_days), weather_days), t_days, weather_days);
}

CloudField::Weather CloudField::weather_of(const Model& now, const std::vector<Storm>& storms, double t_days,
                                           double weather_days) const {
    return {t_days, weather_days, storm_rain(now, storms), storm_warmth(storms, t_days)};
}

std::vector<double> CloudField::storm_rain(const Model& now, const std::vector<Storm>& storms) const {
    // Each hemisphere's storms multiply the rain by exp(gain − b·reach): the
    // gain follows their clouds, and b, the same around all of them, is what
    // keeps the total.
    const std::vector<Vec3>& vertices = mesh_->vertices();
    std::vector<double> factors(vertices.size(), 1.0);
    if (storms.empty()) return factors;
    std::vector<double> rain(vertices.size());
    for (std::size_t v = 0; v < vertices.size(); ++v) {
        rain[v] = mesh_->vertex_area(v) * at(vertex_probes_[v], now.rain);
    }
    const double reach_radius = kStormReach * params_.storm_radius_km * 1000.0 / radius_m_;
    std::vector<double> gains(vertices.size());
    std::vector<double> reaches(vertices.size());
    for (const double side : {1.0, -1.0}) {
        std::vector<Storm> lows;
        for (const Storm& s : storms) {
            if (s.turn == side) lows.push_back(s);
        }
        detail::in_parallel(vertices.size(), [&](const detail::Part& part) {
            for (std::size_t v = part.first(); v < part.last(); ++v) {
                double reach = 0.0;
                for (const Storm& s : lows) {
                    reach += s.strength *
                             std::exp(-(vertices[v] - s.center).length_squared() / (reach_radius * reach_radius));
                }
                reaches[v] = reach;
                if (reach < kLeastReach) continue;
                double gain = kStormRain * std::tanh(storm_clouds(lows, vertices[v]));
                if (gain > 0.0) gain /= 1.0 + rain[v] / mesh_->vertex_area(v) / kHeavyRain;
                gains[v] = gain;
            }
        });
        std::vector<Touched> touched;
        double before = 0.0;
        for (std::size_t v = 0; v < vertices.size(); ++v) {
            if (reaches[v] < kLeastReach) continue;
            touched.push_back({v, gains[v], reaches[v]});
            before += rain[v];
        }
        if (before <= 0.0) continue;
        const double b = drying(touched, rain, before);
        for (const Touched& t : touched) {
            const double factor = std::exp(t.gain - b * t.reach);
            rain[t.vertex] *= factor;
            factors[t.vertex] *= factor;
        }
    }
    return factors;
}

std::vector<double> CloudField::storm_warmth(const std::vector<Storm>& storms, double t_days) const {
    // The air their winds bring, along the zonal mean temperature (its slope
    // over 20° of latitude).
    const std::vector<Vec3>& vertices = mesh_->vertices();
    std::vector<double> warmth_k(vertices.size(), 0.0);
    if (storms.empty() || params_.storm_air_hours <= 0.0) return warmth_k;
    const ZonalTemperature zonal(climate_.map(), t_days);
    constexpr double kBand = ZonalTemperature::kBand;
    const double seconds = params_.storm_air_hours * 3600.0;
    detail::in_parallel(vertices.size(), [&](const detail::Part& part) {
        for (std::size_t v = part.first(); v < part.last(); ++v) {
            const Vec3 wind = storm_wind(storms, vertices[v]);
            if (wind.length_squared() == 0.0) continue;
            const double latitude = std::asin(std::clamp(vertices[v].z, -1.0, 1.0));
            const double per_m = (zonal(latitude + kBand) - zonal(latitude - kBand)) / (2.0 * kBand * radius_m_);
            const double warmth = -dot(wind, tangent_frame(vertices[v]).north) * seconds * per_m;
            warmth_k[v] = kMaxStormWarmth * std::tanh(warmth / kMaxStormWarmth);
        }
    });
    return warmth_k;
}

}  // namespace sphorex::clouds
