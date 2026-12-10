#include "sphorex/climate/clouds.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace sphorex::climate {

namespace {

constexpr std::uint64_t kCloudStream = 0xC10D5ull;
constexpr int kQuantileSamples = 4096;
/// Longest step when following the wind back (hours): a fraction of a cell
/// of the default climate mesh.
constexpr double kTraceStepHours = 3.0;
/// Bisection depth of the clouds' mesh (cells of about 200 km): fine enough
/// for the storms' winds.
constexpr int kMeshDepth = 8;
/// Westerly shear (m/s per km, times the sine of the latitude) that feeds
/// storms of full strength.
constexpr double kStormShear = 1.0;
/// Storms are born within these latitudes (degrees).
constexpr double kStormLow = 25.0;
constexpr double kStormHigh = 70.0;
/// How much the storms change the odds of a cloudy sky.
constexpr double kStormClouds = 3.5;
/// How much they change the rain (log of the factor where they add most
/// clouds), and how far around them it is drier for it (storm radii).
constexpr double kStormRain = 2.0;
constexpr double kStormReach = 2.2;
/// Where they reach less than this the rain stays as it is.
constexpr double kLeastReach = 1e-3;
/// Where the model already rains this much (mm per day) they add half as
/// much: there is little water left to fall.
constexpr double kHeavyRain = 10.0;

constexpr detail::Require require{"clouds"};

/// Uniform in [-1, 1) from a hash.
double unit(std::uint64_t h) { return static_cast<double>(h >> 11) * 0x1.0p-52 - 1.0; }

/// A vector with components uniform in [-1, 1), advancing the hash state.
Vec3 random_vector(std::uint64_t& h) {
    const double x = unit(h = mix64(h));
    const double y = unit(h = mix64(h));
    const double z = unit(h = mix64(h));
    return {x, y, z};
}

}  // namespace

CloudField::CloudField(std::shared_ptr<const ClimateMap> climate, std::shared_ptr<const Precipitation> precipitation,
                       const CloudParams& params, std::uint64_t seed)
    : climate_(std::move(climate)), precipitation_(std::move(precipitation)), params_(params),
      seed_(derive_seed(seed, kCloudStream)), noise_(seed_) {
    require(climate_ != nullptr && precipitation_ != nullptr, "no climate or precipitation");
    require(climate_->cell_count() == precipitation_->cell_count(), "the precipitation is not on the climate's mesh");
    require(params.scale_km > 0.0, "scale_km must be positive");
    require(params.octaves >= 1 && params.octaves <= 12, "octaves must be in [1, 12]");
    require(params.lifetime_hours > 0.0, "lifetime_hours must be positive");
    require(params.softness > 0.0 && params.softness <= 1.0, "softness must be in (0, 1]");
    require(params.water_content_g_m3 > 0.0, "water_content_g_m3 must be positive");
    require(params.tropopause_km > 0.0, "tropopause_km must be positive");
    require(params.rain_from_mm_day >= 0.0, "rain_from_mm_day must not be negative");
    require(params.storms >= 0 && params.storms <= 40, "storms must be in [0, 40]");
    require(params.storm_radius_km > 0.0, "storm_radius_km must be positive");
    require(params.storm_wind_ms >= 0.0, "storm_wind_ms must not be negative");
    require(params.storm_days > 0.0, "storm_days must be positive");
    require(params.storm_air_hours >= 0.0, "storm_air_hours must not be negative");
    mesh_ = climate_->mesh_depth() >= kMeshDepth ? std::make_shared<const SurfaceMesh>(climate_->mesh())
                                                 : std::make_shared<const SurfaceMesh>(kMeshDepth);
    vertex_probes_.reserve(mesh_->vertices().size());
    for (const Vec3& v : mesh_->vertices()) vertex_probes_.push_back(probe_on(climate_->mesh(), v));

    const double radius_km = climate_->planet_radius_km();
    radius_m_ = radius_km * 1000.0;
    frequency_ = radius_km / params.scale_km;

    // Distribution of the pattern: random points at random weather times.
    quantile_.resize(kQuantileSamples);
    std::uint64_t h = mix64(seed_ ^ 0x5EEDull);
    for (int s = 0; s < kQuantileSamples; ++s) {
        Vec3 dir;
        do {
            dir = random_vector(h);
        } while (dir.length_squared() > 1.0 || dir.length_squared() < 1e-6);
        const double weather = 100.0 * (0.5 + 0.5 * unit(h = mix64(h)));
        quantile_[static_cast<std::size_t>(s)] = pattern({dir.normalized(), dir.normalized()}, weather);
    }
    std::sort(quantile_.begin(), quantile_.end());
    spread_ = std::max(1e-6, 0.5 * (threshold(0.16) - threshold(0.84)));
}

CloudField::Probe CloudField::probe_on(const SurfaceMesh& mesh, const Vec3& dir) {
    const std::size_t i = mesh.cell_at(dir);
    return {dir, mesh.cell_vertices(i), mesh.vertex_weights(i, dir)};
}

CloudField::Probe CloudField::probe(const Vec3& dir) const { return probe_on(*mesh_, dir.normalized()); }

namespace {

/// A field of a mesh's vertices at a point on it.
template <class T>
T at_point(const CloudField::Probe& p, const std::vector<T>& field) {
    return field[p.vertex[0]] * p.weight[0] + field[p.vertex[1]] * p.weight[1] + field[p.vertex[2]] * p.weight[2];
}

}  // namespace

CloudField::Model CloudField::model(double t_days) const {
    const SurfaceMesh& mesh = climate_->mesh();
    const std::vector<double> cover = precipitation_->cloud_cover_field(t_days);
    const std::vector<double> water = precipitation_->cloud_water_field(t_days);
    const std::vector<double> humidity = precipitation_->humidity_field(t_days);
    // The clouds' wind is that of the middle of their depth.
    std::vector<double> height(cover.size());
    for (std::size_t i = 0; i < height.size(); ++i) {
        Sample s;
        s.cover = 1.0;
        s.cell_cover = cover[i];
        s.cloud_water_mm = water[i];
        s.humidity = humidity[i];
        height[i] = std::min(cloud_base_km(s) + 0.5 * cloud_depth_km(s), params_.tropopause_km);
    }
    Model m;
    m.cover = mesh.at_vertices(cover);
    m.rain = mesh.at_vertices(precipitation_->precipitation_field(t_days));
    m.cloud_water = mesh.at_vertices(water);
    m.humidity = mesh.at_vertices(humidity);
    m.wind = mesh.at_vertices(precipitation_->wind_aloft_field(t_days, height));
    // Per km, between the surface and kSteeringKm.
    const std::vector<Vec3> low = mesh.at_vertices(
        precipitation_->wind_aloft_field(t_days, std::vector<double>(cover.size(), 0.0)));
    m.steering = mesh.at_vertices(
        precipitation_->wind_aloft_field(t_days, std::vector<double>(cover.size(), kSteeringKm)));
    m.shear.resize(low.size());
    for (std::size_t v = 0; v < low.size(); ++v) m.shear[v] = (m.steering[v] - low[v]).length() / kSteeringKm;
    return m;
}

CloudField::Frame CloudField::frame(double t_days, double weather_days) const {
    const Model now = model(t_days);
    const double half_life = 0.5 * params_.lifetime_hours / 24.0;
    const std::vector<Track> lows = tracks(now, weather_days - half_life, weather_days + half_life);
    const std::vector<Storm> storms = storms_at(lows, weather_days);
    const std::vector<Vec3>& vertices = mesh_->vertices();
    const std::array<double, 2> age = ages(weather_days);
    const std::array<double, 2> share{presence(age[0]), presence(age[1])};

    Frame f;
    f.t_days = t_days;
    f.weather_days = weather_days;
    f.origin = trace_origins(now.wind, lows, weather_days);
    f.cover.assign(vertices.size(), 0.0);
    f.rain.assign(vertices.size(), 0.0);
    f.cloud_water.assign(vertices.size(), 0.0);
    f.humidity.assign(vertices.size(), 0.0);
    f.wind.resize(vertices.size());
    detail::in_parallel(vertices.size(), [&](const detail::Part& part) {
        for (std::size_t v = part.first(); v < part.last(); ++v) {
            f.wind[v] = at_point(vertex_probes_[v], now.wind) + storm_wind(storms, vertices[v]);
            // The air brings the model's state along from its origins.
            for (std::size_t j = 0; j < 2; ++j) {
                const Probe from = probe_on(climate_->mesh(), f.origin[v][j]);
                f.cover[v] += share[j] * at_point(from, now.cover);
                f.rain[v] += share[j] * at_point(from, now.rain);
                f.cloud_water[v] += share[j] * at_point(from, now.cloud_water);
                f.humidity[v] += share[j] * at_point(from, now.humidity);
            }
            // The storms change the odds of a cloud, and the water with them.
            const double change = storm_clouds(storms, vertices[v]);
            if (change != 0.0 && f.cover[v] > 0.0) {
                const double odds = std::exp(kStormClouds * change);
                const double cover = f.cover[v] * odds / (1.0 - f.cover[v] + f.cover[v] * odds);
                f.cloud_water[v] *= cover / f.cover[v];
                f.cover[v] = cover;
            }
        }
    });
    Weather weather = weather_of(now, storms, t_days, weather_days);
    for (std::size_t v = 0; v < vertices.size(); ++v) f.rain[v] *= weather.rain[v];
    f.warmth_k = std::move(weather.warmth_k);
    return f;
}

CloudField::Weather CloudField::weather(double t_days, double weather_days) const {
    const Model now = model(t_days);
    return weather_of(now, storms_at(tracks(now, weather_days, weather_days), weather_days), t_days, weather_days);
}

CloudField::Weather CloudField::weather_of(const Model& now, const std::vector<Storm>& storms, double t_days,
                                           double weather_days) const {
    const std::vector<Vec3>& vertices = mesh_->vertices();
    Weather out;
    out.t_days = t_days;
    out.weather_days = weather_days;
    out.rain.assign(vertices.size(), 1.0);
    out.warmth_k.assign(vertices.size(), 0.0);
    if (storms.empty()) return out;

    // Rain. Each hemisphere's storms multiply it by exp(gain − b·reach): the
    // gain follows their clouds, and b, the same around all of them, is what
    // keeps the total.
    std::vector<double> rain(vertices.size());
    for (std::size_t v = 0; v < vertices.size(); ++v) {
        rain[v] = mesh_->vertex_area(v) * at_point(vertex_probes_[v], now.rain);
    }
    const double reach_radius = kStormReach * params_.storm_radius_km * 1000.0 / radius_m_;
    struct Touched {
        std::size_t vertex;
        double gain, reach;
    };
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
        for (const Touched& t : touched) {
            const double factor = std::exp(t.gain - b * t.reach);
            rain[t.vertex] *= factor;
            out.rain[t.vertex] *= factor;
        }
    }

    // Temperature: the air their winds bring, along the zonal mean
    // temperature (its slope over 20° of latitude).
    if (params_.storm_air_hours <= 0.0) return out;
    constexpr std::size_t kBands = 18;
    constexpr double kBand = kPi / kBands;
    std::array<double, kBands> sum{};
    std::array<double, kBands> area{};
    for (std::size_t i = 0; i < climate_->cell_count(); ++i) {
        const auto b = static_cast<std::size_t>(
            std::clamp((climate_->cell_latitude(i) + 0.5 * kPi) / kBand, 0.0, static_cast<double>(kBands - 1)));
        sum[b] += climate_->cell_area(i) * climate_->cell_temperature(t_days, i);
        area[b] += climate_->cell_area(i);
    }
    for (std::size_t b = 0; b < kBands; ++b) {
        if (area[b] > 0.0) sum[b] /= area[b];
        else if (b > 0) sum[b] = sum[b - 1];
    }
    auto zonal = [&](double latitude) {
        const double x = std::clamp((latitude + 0.5 * kPi) / kBand - 0.5, 0.0, static_cast<double>(kBands - 1));
        const std::size_t b = std::min(static_cast<std::size_t>(x), kBands - 2);
        const double w = x - static_cast<double>(b);
        return sum[b] * (1.0 - w) + sum[b + 1] * w;
    };
    const double seconds = params_.storm_air_hours * 3600.0;
    detail::in_parallel(vertices.size(), [&](const detail::Part& part) {
        for (std::size_t v = part.first(); v < part.last(); ++v) {
            const Vec3 wind = storm_wind(storms, vertices[v]);
            if (wind.length_squared() == 0.0) continue;
            const double latitude = std::asin(std::clamp(vertices[v].z, -1.0, 1.0));
            const double per_m = (zonal(latitude + kBand) - zonal(latitude - kBand)) / (2.0 * kBand * radius_m_);
            const double warmth = -dot(wind, tangent_frame(vertices[v]).north) * seconds * per_m;
            out.warmth_k[v] = kMaxStormWarmth * std::tanh(warmth / kMaxStormWarmth);
        }
    });
    return out;
}

std::vector<CloudField::Track> CloudField::tracks(const Model& now, double first, double last) const {
    std::vector<Track> out;
    if (params_.storms == 0) return out;
    const SurfaceMesh& mesh = climate_->mesh();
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
                    at = (at + at_point(probe_on(mesh, at), now.steering) * (step_s / radius_m_)).normalized();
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

std::array<double, 2> CloudField::ages(double weather_days) const {
    const double x = weather_days * 24.0 / params_.lifetime_hours;
    const double y = x + 0.5;
    return {x - std::floor(x), y - std::floor(y)};
}

double CloudField::presence(double age) { return 1.0 - std::abs(2.0 * age - 1.0); }

std::vector<CloudField::Origins> CloudField::trace_origins(const std::vector<Vec3>& wind,
                                                            const std::vector<Track>& tracks,
                                                            double weather_days) const {
    const std::vector<Vec3>& vertices = mesh_->vertices();
    const std::array<double, 2> age = ages(weather_days);
    std::vector<Origins> out(vertices.size());
    for (std::size_t j = 0; j < 2; ++j) {
        // To the middle of the pattern's life: ahead while it forms (> 0),
        // back while it dissolves (< 0).
        const double span_hours = (0.5 - age[j]) * params_.lifetime_hours;
        const int count = static_cast<int>(std::ceil(std::abs(span_hours) / kTraceStepHours));
        const double step_hours = count > 0 ? span_hours / count : 0.0;
        const double reach = step_hours * 3600.0 / radius_m_;
        std::vector<std::vector<Storm>> storms;  // per step, at its middle
        for (int s = 0; s < count; ++s) {
            storms.push_back(storms_at(tracks, weather_days + (s + 0.5) * step_hours / 24.0));
        }
        detail::in_parallel(vertices.size(), [&](const detail::Part& part) {
            for (std::size_t v = part.first(); v < part.last(); ++v) {
                Vec3 at = vertices[v];
                for (const std::vector<Storm>& lows : storms) {
                    // Midpoint rule.
                    auto wind_at = [&](const Vec3& dir) {
                        return at_point(probe_on(climate_->mesh(), dir), wind) + storm_wind(lows, dir);
                    };
                    const Vec3 half = (at + wind_at(at) * (0.5 * reach)).normalized();
                    at = (at + wind_at(half) * reach).normalized();
                }
                out[v][j] = at;
            }
        });
    }
    return out;
}

CloudField::Origins CloudField::origins(const Probe& pr, const Frame& f) const {
    Origins out;
    for (std::size_t j = 0; j < 2; ++j) {
        Vec3 at;
        for (std::size_t v = 0; v < 3; ++v) at += f.origin[pr.vertex[v]][j] * pr.weight[v];
        out[j] = at.normalized();
    }
    return out;
}

double CloudField::pattern(const Origins& origins, double weather_days) const {
    const double x = weather_days * 24.0 / params_.lifetime_hours;
    const std::array<double, 2> age = ages(weather_days);
    double sum = 0.0;
    double sum_w2 = 0.0;
    for (int j = 0; j < 2; ++j) {
        const auto at = static_cast<std::size_t>(j);
        const double cycle = std::floor(x + 0.5 * j);
        const double weight = presence(age[at]);
        if (weight <= 0.0) continue;
        // Each pattern elsewhere in the noise.
        std::uint64_t h = mix64(seed_ ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(cycle) * 2 + j));
        const Vec3 offset = random_vector(h) * 500.0;
        sum += weight * noise_.fbm(origins[at] * frequency_ + offset, params_.octaves);
        sum_w2 += weight * weight;
    }
    return sum_w2 > 0.0 ? sum / std::sqrt(sum_w2) : 0.0;
}

double CloudField::threshold(double cover) const {
    if (quantile_.empty()) return 0.0;
    if (cover <= 0.0) return std::numeric_limits<double>::infinity();
    if (cover >= 1.0) return -std::numeric_limits<double>::infinity();
    const double x = (1.0 - cover) * static_cast<double>(quantile_.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(x), quantile_.size() - 2);
    const double w = x - static_cast<double>(i);
    return (1.0 - w) * quantile_[i] + w * quantile_[i + 1];
}

double CloudField::share_above(double noise) const {
    const auto above = std::upper_bound(quantile_.begin(), quantile_.end(), noise);
    if (above == quantile_.begin()) return 1.0;
    if (above == quantile_.end()) return 0.0;
    const double low = *(above - 1);
    const double x = static_cast<double>(above - quantile_.begin() - 1) + (noise - low) / (*above - low);
    return 1.0 - x / static_cast<double>(quantile_.size() - 1);
}

CloudField::Sample CloudField::sample(const Probe& pr, const Frame& f) const {
    Sample s;
    Vec3 wind;
    for (std::size_t e = 0; e < 3; ++e) {
        const std::size_t i = pr.vertex[e];
        s.cell_cover += pr.weight[e] * f.cover[i];
        s.rain_mm_day += pr.weight[e] * f.rain[i];
        s.cloud_water_mm += pr.weight[e] * f.cloud_water[i];
        s.humidity += pr.weight[e] * f.humidity[i];
        s.warmth_k += pr.weight[e] * f.warmth_k[i];
        wind += f.wind[i] * pr.weight[e];
    }
    s.wind = wind - pr.dir * dot(wind, pr.dir);
    if (s.cell_cover <= 1e-4) return s;
    const double thr = threshold(s.cell_cover);
    const double soft = params_.softness * spread_;
    const double n = pattern(origins(pr, f), f.weather_days);
    if (std::isinf(thr)) {
        s.cover = thr < 0.0 ? 1.0 : 0.0;
    } else {
        s.cover = detail::smoothstep(thr - soft, thr + soft, n);
    }
    // Ranked by their noise, the points in the clouds are spread evenly from
    // their edges to their cores: twice the rank has a mean of 1.
    s.thickness = std::clamp(2.0 * (1.0 - share_above(n) / s.cell_cover), 0.0, 2.0);
    return s;
}

double CloudField::cloud_base_km(const Sample& sample) const {
    // The gap to the dew point, from W*(T) = W0·exp(a·T): W = W*(T_dew).
    const double a = precipitation_->params().vapor_per_k;
    if (a <= 0.0) return 0.0;  // saturation does not change with the temperature
    const double humidity = std::clamp(sample.humidity, 0.01, 1.0);
    return kCondensationKmPerK * (-std::log(humidity) / a);
}

double CloudField::cloud_depth_km(const Sample& sample) const {
    // The water of the sky gathered under the share of it the clouds cover.
    const double in_cloud_mm = std::max(0.0, sample.cloud_water_mm) / std::max(sample.cell_cover, 0.05);
    return std::clamp(sample.cover, 0.0, 1.0) * sample.thickness * in_cloud_mm / params_.water_content_g_m3;
}

double CloudField::local_rain_mm_day(const Sample& sample) const {
    // The thickness is spread evenly over 0 … 2 in the clouds, so the mean of
    // its square is 4/3 there.
    const double core = 0.75 * sample.thickness * sample.thickness * std::clamp(sample.cover, 0.0, 1.0);
    return std::max(0.0, sample.rain_mm_day) * core / std::max(sample.cell_cover, 0.05);
}

double CloudField::cover(const Vec3& dir, double t_days) const {
    return sample(probe(dir), frame(t_days)).cover;
}

}  // namespace sphorex::climate
