// CloudField: the pattern of the clouds, its motion and what is read from it. Its
// storms are in clouds_storms.cpp.
#include "sphorex/clouds/clouds.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace sphorex::clouds {

namespace {

constexpr std::uint64_t kCloudStream = 0xC10D5ull;
constexpr int kQuantileSamples = 4096;
/// Longest step when following the wind back (hours): a fraction of a cell
/// of the default climate mesh.
constexpr double kTraceStepHours = 3.0;
/// Bisection depth of the clouds' mesh (cells of about 200 km): fine enough
/// for the storms' winds.
constexpr int kMeshDepth = 8;
/// How much the storms change the odds of a cloudy sky.
constexpr double kStormClouds = 3.5;
/// The high clouds' pattern: finer than the others', and elsewhere in the noise.
constexpr double kHighFrequency = 1.7;
constexpr std::uint64_t kHighLayer = 0x1CEull;
/// Octaves of the patterns of the single clouds and of their bases.
constexpr int kSingleOctaves = 2;
constexpr detail::Require require{"clouds"};

/// A vector with components uniform in [-1, 1), advancing the hash state.
Vec3 random_vector(std::uint64_t& h) {
    using detail::unit;
    const double x = unit(h = mix64(h));
    const double y = unit(h = mix64(h));
    const double z = unit(h = mix64(h));
    return {x, y, z};
}

}  // namespace

CloudField::CloudField(CloudyClimate climate, const CloudParams& params, std::uint64_t seed)
    : climate_(std::move(climate)), params_(params), seed_(derive_seed(seed, kCloudStream)), noise_(seed_) {
    require(static_cast<bool>(climate_), "no climate");
    require(params.scale_km > 0.0, "scale_km must be positive");
    require(params.octaves >= 1 && params.octaves <= 12, "octaves must be in [1, 12]");
    require(params.lifetime_hours > 0.0, "lifetime_hours must be positive");
    require(params.softness > 0.0 && params.softness <= 1.0, "softness must be in (0, 1]");
    require(params.water_content_g_m3 > 0.0, "water_content_g_m3 must be positive");
    require(params.lowest_base_km >= 0.0, "lowest_base_km must not be negative");
    require(params.base_relief_km >= 0.0, "base_relief_km must not be negative");
    require(params.cloud_km >= 0.0, "cloud_km must not be negative");
    require(params.tropopause_km > 0.0, "tropopause_km must be positive");
    require(params.rain_from_mm_day >= 0.0, "rain_from_mm_day must not be negative");
    require(params.storms >= 0 && params.storms <= 40, "storms must be in [0, 40]");
    require(params.storm_radius_km > 0.0, "storm_radius_km must be positive");
    require(params.storm_wind_ms >= 0.0, "storm_wind_ms must not be negative");
    require(params.storm_days > 0.0, "storm_days must be positive");
    require(params.storm_air_hours >= 0.0, "storm_air_hours must not be negative");
    require(params.high_depth_km >= 0.0, "high_depth_km must not be negative");
    require(params.genus_feedback >= 0.0 && params.genus_feedback <= 1.0, "genus_feedback must be in [0, 1]");
    mesh_ = climate_.map().mesh_depth() >= kMeshDepth ? std::make_shared<const SurfaceMesh>(climate_.map().mesh())
                                                 : std::make_shared<const SurfaceMesh>(kMeshDepth);
    vertex_probes_.reserve(mesh_->vertices().size());
    for (const Vec3& v : mesh_->vertices()) vertex_probes_.push_back(probe_on(climate_.map().mesh(), v));

    const climate::ClimateMap& map = climate_.map();
    std::vector<double> ground(map.mesh().size());
    for (std::size_t i = 0; i < ground.size(); ++i) {
        ground[i] = map.land_fraction(i) * (map.land_height_km(i) + map.land_ice_m(i) / 1000.0);
    }
    ground = map.mesh().at_vertices(ground);
    ground_km_.reserve(vertex_probes_.size());
    for (const Probe& p : vertex_probes_) ground_km_.push_back(at(p, ground));

    const double radius_km = climate_.map().planet_radius_km();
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
        const double weather = 100.0 * (0.5 + 0.5 * detail::unit(h = mix64(h)));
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

CloudField::Model CloudField::model(double t_days) const {
    const SurfaceMesh& mesh = climate_.map().mesh();
    const std::vector<double> cover = climate_.precipitation().cloud_cover().field(t_days);
    const std::vector<double> water = climate_.precipitation().cloud_water().field(t_days);
    const std::vector<double> humidity = climate_.precipitation().humidity().field(t_days);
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
    m.rain = mesh.at_vertices(climate_.precipitation().precipitation().field(t_days));
    m.cloud_water = mesh.at_vertices(water);
    m.humidity = mesh.at_vertices(humidity);
    // The air over the land (at its height) and the sea of each cell.
    const climate::ClimateMap& map = climate_.map();
    const detail::Moment moment = detail::Moment::between_states(t_days, map.year_days(), map.samples_per_year());
    std::vector<double> temperature(cover.size());
    for (std::size_t i = 0; i < temperature.size(); ++i) {
        const double f = map.land_fraction(i);
        temperature[i] = moment([&](int k) { return f * map.land_surface_sample(k, i) + (1.0 - f) * map.sea().sample(k, i); });
    }
    m.temperature = mesh.at_vertices(temperature);
    m.ascent = mesh.at_vertices(climate_.precipitation().ascent().field(t_days));
    m.wind = mesh.at_vertices(climate_.precipitation().wind_aloft_field(t_days, height));
    // Per km, between the surface and kSteeringKm.
    const std::vector<Vec3> low = mesh.at_vertices(
        climate_.precipitation().wind_aloft_field(t_days, std::vector<double>(cover.size(), 0.0)));
    m.steering = mesh.at_vertices(
        climate_.precipitation().wind_aloft_field(t_days, std::vector<double>(cover.size(), kSteeringKm)));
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
    f.temperature_c.assign(vertices.size(), 0.0);
    f.ascent_ms.assign(vertices.size(), 0.0);
    f.wind.resize(vertices.size());
    detail::in_parallel(vertices.size(), [&](const detail::Part& part) {
        for (std::size_t v = part.first(); v < part.last(); ++v) {
            f.wind[v] = at(vertex_probes_[v], now.wind) + storm_wind(storms, vertices[v]);
            // The air brings the model's state along from its origins.
            for (std::size_t j = 0; j < 2; ++j) {
                const Probe from = probe_on(climate_.map().mesh(), f.origin[v][j]);
                f.cover[v] += share[j] * at(from, now.cover);
                f.rain[v] += share[j] * at(from, now.rain);
                f.cloud_water[v] += share[j] * at(from, now.cloud_water);
                f.humidity[v] += share[j] * at(from, now.humidity);
                f.temperature_c[v] += share[j] * at(from, now.temperature);
                f.ascent_ms[v] += share[j] * at(from, now.ascent);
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
                        return CloudField::at(probe_on(climate_.map().mesh(), dir), wind) + storm_wind(lows, dir);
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

double CloudField::pattern(const Origins& origins, double weather_days, int layer, double scale_km) const {
    // The single clouds are smooth: a few octaves, else they would not be
    // round but ragged from one column to the next.
    const int octaves = scale_km > 0.0 ? std::min(params_.octaves, kSingleOctaves) : params_.octaves;
    const double frequency = scale_km > 0.0   ? radius_m_ / 1000.0 / scale_km
                             : layer != 0 ? kHighFrequency * frequency_
                                          : frequency_;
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
        if (layer != 0) h = mix64(h ^ (kHighLayer + static_cast<std::uint64_t>(layer)));
        const Vec3 offset = random_vector(h) * 500.0;
        sum += weight * noise_.fbm(origins[at] * frequency + offset, octaves);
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

double CloudField::small_share(CloudGenus genus) {
    switch (genus) {
        case CloudGenus::Cirrus: return 0.35;
        case CloudGenus::Cirrocumulus: return 0.45;
        case CloudGenus::Altocumulus: return 0.55;
        case CloudGenus::Stratocumulus: return 0.6;
        case CloudGenus::Cumulus: return 0.4;
        case CloudGenus::Cumulonimbus: return 0.7;
        default: return 1.0;
    }
}

bool CloudField::is_sheet(CloudGenus genus) {
    return genus == CloudGenus::Stratus || genus == CloudGenus::Nimbostratus || genus == CloudGenus::Altostratus ||
           genus == CloudGenus::Cirrostratus;
}

CloudField::Sample CloudField::sample(const Probe& pr, const Frame& f) const {
    Sample s;
    s.temperature_c = 0.0;
    Vec3 wind;
    for (std::size_t e = 0; e < 3; ++e) {
        const std::size_t i = pr.vertex[e];
        s.cell_cover += pr.weight[e] * f.cover[i];
        s.rain_mm_day += pr.weight[e] * f.rain[i];
        s.cloud_water_mm += pr.weight[e] * f.cloud_water[i];
        s.humidity += pr.weight[e] * f.humidity[i];
        s.warmth_k += pr.weight[e] * f.warmth_k[i];
        s.temperature_c += pr.weight[e] * f.temperature_c[i];
        s.ascent_ms += pr.weight[e] * f.ascent_ms[i];
        wind += f.wind[i] * pr.weight[e];
    }
    s.wind = wind - pr.dir * dot(wind, pr.dir);
    s.high_cell_cover = high_cell_cover(s);
    if (s.cell_cover <= 1e-4 && s.high_cell_cover <= 1e-4) return s;
    const Origins from = origins(pr, f);
    const double soft = params_.softness * spread_;
    // The cover of a pattern at the point, and its thickness.
    auto clouds = [&](double cell_cover, int layer, double& cover, double& thickness) {
        if (cell_cover <= 1e-4) return;
        const double thr = threshold(cell_cover);
        const double n = pattern(from, f.weather_days, layer);
        if (std::isinf(thr)) {
            cover = thr < 0.0 ? 1.0 : 0.0;
        } else {
            cover = detail::smoothstep(thr - soft, thr + soft, n);
        }
        // Ranked by their noise, the points in the clouds are spread evenly from
        // their edges to their cores: twice the rank has a mean of 1.
        thickness = std::clamp(2.0 * (1.0 - share_above(n) / cell_cover), 0.0, 2.0);
    };
    clouds(s.cell_cover, 0, s.cover, s.thickness);
    clouds(s.high_cell_cover, 1, s.high_cover, s.high_thickness);
    const double size_km = params_.cloud_km;
    if (size_km <= 0.0) return s;
    // The single clouds: of the points of a system, those a share `cover` of
    // whose own pattern is above; more of them in the sheets, and gaps
    // between the heaps and the ripples even where they fill the sky. Each
    // rises from its edge to its core, a dome.
    const CloudGenus low = genus(s), high = high_genus(s);
    auto single = [&](double& cover, double& puff, CloudGenus kind, int layer) {
        if (cover <= 1e-4) return;
        const double share = is_sheet(kind) ? 1.0 - (1.0 - cover) * (1.0 - cover) : cover * small_share(kind);
        const double n = pattern(from, f.weather_days, layer, size_km);
        const double thr = threshold(share);
        cover = std::isinf(thr) ? (thr < 0.0 ? 1.0 : 0.0) : detail::smoothstep(thr - soft, thr + soft, n);
        puff = std::clamp(2.0 * (1.0 - share_above(n) / share), 0.0, 2.0);
    };
    single(s.cover, s.puff, low, 2);
    single(s.high_cover, s.high_puff, high, 3);
    // Each its own base, about level across it: a pattern as large, apart.
    if (s.cover > 1e-4) s.base_shift = std::clamp(1.0 - 2.0 * share_above(pattern(from, f.weather_days, 4, 1.5 * size_km)), -1.0, 1.0);
    return s;
}

double CloudField::cloud_base_km(const Sample& sample) const {
    // The gap to the dew point, from W*(T) = W0·exp(a·T): W = W*(T_dew).
    const double a = climate_.precipitation().params().vapor_per_k;
    if (a <= 0.0) return params_.lowest_base_km;  // saturation does not change with the temperature
    const double humidity = std::clamp(sample.humidity, 0.01, 1.0);
    return params_.lowest_base_km + kCondensationKmPerK * (-std::log(humidity) / a);
}

double CloudField::local_base_km(const Sample& sample) const {
    // The cores of the systems lie a little lower; each single cloud is
    // higher or lower than its neighbours.
    const double thickness = std::clamp(sample.thickness, 0.0, 2.0);
    const double shift = std::clamp(sample.base_shift, -1.0, 1.0);
    return std::max(0.0, cloud_base_km(sample) + params_.base_relief_km * (0.5 * (1.0 - thickness) + shift));
}

double CloudField::dome(double thickness, double puff) const {
    if (params_.cloud_km <= 0.0) return thickness;
    // Both spread evenly over 0 … 2: the mean of the root of their product is
    // 8/9, and its most is 2.25 times that.
    return std::sqrt(std::max(0.0, thickness * puff)) * (9.0 / 8.0);
}

double CloudField::typical_depth_km(CloudGenus genus) {
    switch (genus) {
        case CloudGenus::Stratus: return 0.5;
        case CloudGenus::Stratocumulus: return 0.8;
        case CloudGenus::Altocumulus: return 0.8;
        case CloudGenus::Cumulus: return 1.5;
        case CloudGenus::Altostratus: return 2.0;
        case CloudGenus::Nimbostratus: return 3.5;
        case CloudGenus::Cumulonimbus: return 10.0;
        case CloudGenus::Cirrus: return 1.0;
        case CloudGenus::Cirrocumulus: return 0.5;
        case CloudGenus::Cirrostratus: return 1.0;
        default: return 1.0;
    }
}

double CloudField::body_depth_km(const Sample& sample) const {
    // Their water sets their genus, but what makes a cloud deeper is how its
    // air rises: the layers are thin, the heaps grow. Around its genus'
    // typical depth a cloud is as deep as the square root of its water's
    // depth: four times the water, twice the depth, so that each keeps
    // its dome and the clouds of a genus are still of many depths.
    const double depth = std::max(0.0, cloud_depth_km(sample));
    if (params_.cloud_km <= 0.0) return depth;  // whole systems, as their water says
    const double typical = typical_depth_km(genus(sample));
    return typical * std::sqrt(depth / typical);
}

double CloudField::top_limit_km(const Sample& sample) const {
    const double most = params_.cloud_km > 0.0 ? 2.25 : 2.0;  // dome() at its most
    const double strength = std::clamp(dome(sample.thickness, sample.puff) / most, 0.0, 1.0);
    return params_.tropopause_km * (1.0 - kTopSpread * (1.0 - strength));
}

double CloudField::top_km(const Sample& sample, double base_km) const {
    // A smooth minimum: the free top up to kTopSoftKm under the limit; past
    // that, k²/(k + past) under it, which goes on with the same slope and
    // only nears the limit as the free top rises further.
    const double limit = top_limit_km(sample);
    const double free_top = base_km + body_depth_km(sample);
    const double past = free_top - (limit - kTopSoftKm);
    if (past <= 0.0) return free_top;
    return limit - kTopSoftKm * kTopSoftKm / (kTopSoftKm + past);
}

double CloudField::cloud_depth_km(const Sample& sample) const {
    // The water of the sky gathered under the share of it the clouds cover.
    const double in_cloud_mm = std::max(0.0, sample.cloud_water_mm) / std::max(sample.cell_cover, 0.05);
    return std::clamp(sample.cover, 0.0, 1.0) * dome(sample.thickness, sample.puff) * in_cloud_mm /
           params_.water_content_g_m3;
}

double CloudField::local_rain_mm_day(const Sample& sample) const {
    // The thickness is spread evenly over 0 … 2 in the clouds, so the mean of
    // its square is 4/3 there.
    const double core = 0.75 * sample.thickness * sample.thickness * std::clamp(sample.cover, 0.0, 1.0);
    return std::max(0.0, sample.rain_mm_day) * core / std::max(sample.cell_cover, 0.05);
}

double CloudField::instability(const Sample& sample) const {
    return (sample.temperature_c - kUnstableFromC) / kUnstableK + sample.ascent_ms / kUnstableAscentMs -
           sample.warmth_k / kUnstableK;
}

CloudGenus CloudField::genus(const Sample& s) const {
    if (s.cover <= 0.0) return CloudGenus::None;
    const double base = cloud_base_km(s);
    const double depth = cloud_depth_km(s);
    const double base_c = s.temperature_c + s.warmth_k - climate_.map().params().lapse_rate_k_per_km * base;
    const bool heaps = instability(s) > 0.0;
    const bool layer = s.cell_cover >= kLayerCover;
    const double rain = local_rain_mm_day(s);
    // Ice: high, or thin and cold.
    if (base >= kHighBaseKm || (depth < kThinKm && base_c <= kIceC)) {
        return layer ? CloudGenus::Cirrostratus : heaps ? CloudGenus::Cirrocumulus : CloudGenus::Cirrus;
    }
    // Towers, from low bases.
    if (depth >= kDeepKm && base < kMiddleBaseKm) {
        if (heaps) return rain >= kStormRainMmDay ? CloudGenus::Cumulonimbus : CloudGenus::Cumulus;
        return rain >= kRainingMmDay ? CloudGenus::Nimbostratus : CloudGenus::Altostratus;
    }
    if (base >= kMiddleBaseKm || depth >= kDeepKm) {
        return s.cell_cover >= kSheetCover ? CloudGenus::Altostratus : CloudGenus::Altocumulus;
    }
    if (heaps) return CloudGenus::Cumulus;
    return layer && base < params_.lowest_base_km + kStratusBaseKm ? CloudGenus::Stratus : CloudGenus::Stratocumulus;
}

double CloudField::anvil(const Sample& s) const {
    return std::clamp(instability(s), 0.0, 1.0) * std::clamp(s.rain_mm_day / kAnvilRainMmDay, 0.0, 1.0);
}

double CloudField::high_cell_cover(const Sample& s) const {
    if (params_.high_depth_km <= 0.0) return 0.0;
    const double front = kFrontCover * std::clamp(s.warmth_k / kFrontWarmthK, 0.0, 1.0);
    const double anvils = kAnvilCover * anvil(s);
    const double damp = kDampCover * std::clamp(s.humidity, 0.0, 1.0);
    return 1.0 - (1.0 - front) * (1.0 - anvils) * (1.0 - damp);
}

double CloudField::high_base_km(const Sample& s) const {
    // The air cools with height from that of the ground around it.
    const double lapse = climate_.map().params().lapse_rate_k_per_km;
    const double cold_km = lapse > 0.0 ? (s.temperature_c + s.warmth_k - kIceC) / lapse : kHighBaseKm;
    return std::max(kHighBaseKm, cold_km);
}

double CloudField::high_depth_km(const Sample& s) const {
    return params_.high_depth_km * std::clamp(s.high_cover, 0.0, 1.0) * dome(s.high_thickness, s.high_puff) *
           (1.0 + (kAnvilDepth - 1.0) * anvil(s));
}

CloudGenus CloudField::high_genus(const Sample& s) const {
    if (s.high_cover <= 0.0) return CloudGenus::None;
    if (s.high_cell_cover >= kLayerCover) return CloudGenus::Cirrostratus;
    if (instability(s) > 0.0 && anvil(s) < 0.25) return CloudGenus::Cirrocumulus;
    return CloudGenus::Cirrus;
}

CloudRadiation radiation(CloudGenus genus) {
    // Against the climate's mean deck: the low layers' tops are nearly as
    // warm as the ground, the ice's cold; thick clouds are brighter. Scaled
    // so that the genera of an Earth-like planet, with their high clouds,
    // shade and warm about as much as its cover of mean decks would: the
    // climate's calibration (cloud_reference_cover) holds.
    switch (genus) {
        case CloudGenus::Cirrus: return {0.25, 1.2};
        case CloudGenus::Cirrocumulus: return {0.35, 1.05};
        case CloudGenus::Cirrostratus: return {0.45, 1.3};
        case CloudGenus::Altocumulus: return {0.75, 0.65};
        case CloudGenus::Altostratus: return {1.0, 0.9};
        case CloudGenus::Nimbostratus: return {1.35, 1.05};
        case CloudGenus::Stratocumulus: return {1.0, 0.3};
        case CloudGenus::Stratus: return {1.05, 0.2};
        case CloudGenus::Cumulus: return {0.8, 0.33};
        case CloudGenus::Cumulonimbus: return {1.5, 1.55};
        default: return {0.0, 0.0};
    }
}

CloudField::Sample CloudField::mean_sample(int k, std::size_t i) const {
    const climate::Precipitation& pr = climate_.precipitation();
    const climate::ClimateMap& map = climate_.map();
    Sample s;
    s.cover = 1.0;
    s.thickness = 1.0;
    s.cell_cover = pr.cloud_cover().sample(k, i);
    s.rain_mm_day = pr.precipitation().sample(k, i);
    s.cloud_water_mm = pr.cloud_water().sample(k, i);
    s.humidity = pr.humidity().sample(k, i);
    const double f = map.land_fraction(i);
    s.temperature_c = f * map.land_surface_sample(k, i) + (1.0 - f) * map.sea().sample(k, i);
    s.ascent_ms = pr.ascent().sample(k, i);
    s.high_cell_cover = high_cell_cover(s);
    s.high_cover = 1.0;
    return s;
}

CloudField::RadiativeCover CloudField::radiative_cover() const {
    const climate::Precipitation& pr = climate_.precipitation();
    const std::size_t cells = climate_.map().cell_count();
    const int steps = climate_.map().samples_per_year();
    const double mix = params_.genus_feedback;
    const double albedo = climate_.map().params().cloud_albedo;
    RadiativeCover out{{steps, cells, climate_.map().year_days(), climate::SampleKind::Mean},
                       {steps, cells, climate_.map().year_days(), climate::SampleKind::Mean}};
    detail::in_parallel(out.shade.samples().size(), [&](const detail::Part& part) {
        for (std::size_t j = part.first(); j < part.last(); ++j) {
            const int k = static_cast<int>(j / cells);
            const std::size_t i = j % cells;
            const double cover = std::clamp(pr.cloud_cover().sample(k, i), 0.0, 1.0);
            double shade = cover, warm = cover;
            if (mix > 0.0) {
                const Sample s = mean_sample(k, i);
                const CloudRadiation low = radiation(cover > 0.0 ? genus(s) : CloudGenus::None);
                const CloudRadiation high = radiation(high_genus(s));
                const double h = std::clamp(s.high_cell_cover, 0.0, 1.0);
                // The high clouds shade what the others let through, and over
                // them hold back what their colder tops add.
                const double genera_shade = cover * low.shade + h * high.shade * (1.0 - albedo * cover * low.shade);
                const double genera_warm =
                    cover * low.greenhouse + h * (high.greenhouse - cover * std::min(low.greenhouse, high.greenhouse));
                shade = (1.0 - mix) * cover + mix * genera_shade;
                warm = (1.0 - mix) * cover + mix * genera_warm;
            }
            out.shade.sample(k, i) = shade;
            out.greenhouse.sample(k, i) = warm;
        }
    });
    return out;
}

const char* to_string(CloudGenus genus) {
    static constexpr const char* kNames[kCloudGenusCount] = {
        "none",        "cirrus",       "cirrocumulus",  "cirrostratus", "altocumulus", "altostratus",
        "nimbostratus", "stratocumulus", "stratus",     "cumulus",      "cumulonimbus"};
    return kNames[static_cast<std::size_t>(genus)];
}

const char* abbreviation(CloudGenus genus) {
    static constexpr const char* kNames[kCloudGenusCount] = {"-",  "Ci", "Cc", "Cs", "Ac", "As",
                                                             "Ns", "Sc", "St", "Cu", "Cb"};
    return kNames[static_cast<std::size_t>(genus)];
}

double CloudField::cover(const Vec3& dir, double t_days) const {
    return sample(probe(dir), frame(t_days)).cover;
}

}  // namespace sphorex::clouds
