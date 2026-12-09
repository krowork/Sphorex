#include "sphorex/procgen/clouds.hpp"
#include "detail.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace sphorex::procgen {

namespace {

constexpr double kSecondsPerDay = 86400.0;
constexpr std::uint64_t kCloudStream = 0xC10D5ull;
constexpr int kQuantileSamples = 4096;

using detail::arc;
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

double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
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

    const double radius_km = precipitation_->params().planet_radius_km;
    radius_m_ = radius_km * 1000.0;
    frequency_ = radius_km / params.scale_km;

    const std::size_t n = climate_->cell_count();
    ids_.resize(n);
    centre_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        ids_[i] = climate_->cell_id(i);
        centre_[i] = surface_triangle(ids_[i]).centroid().normalized();
    }

    // Distribution of the pattern: random points at random weather times.
    quantile_.resize(kQuantileSamples);
    std::uint64_t h = mix64(seed_ ^ 0x5EEDull);
    for (int s = 0; s < kQuantileSamples; ++s) {
        Vec3 dir;
        do {
            dir = random_vector(h);
        } while (dir.length_squared() > 1.0 || dir.length_squared() < 1e-6);
        const double weather = 100.0 * (0.5 + 0.5 * unit(h = mix64(h)));
        quantile_[static_cast<std::size_t>(s)] = pattern(dir.normalized(), Vec3{}, weather);
    }
    std::sort(quantile_.begin(), quantile_.end());
    spread_ = std::max(1e-6, 0.5 * (threshold(0.16) - threshold(0.84)));
}

CloudField::Probe CloudField::probe(const Vec3& dir_in) const {
    Probe pr;
    pr.dir = dir_in.normalized();
    const CellId id = locate_surface(pr.dir, climate_->mesh_depth());
    const auto it = std::lower_bound(ids_.begin(), ids_.end(), id);
    const std::size_t i = std::min(static_cast<std::size_t>(it - ids_.begin()), ids_.size() - 1);
    const std::array<std::uint32_t, 3>& nb = climate_->cell_neighbors(i);
    pr.cell = {static_cast<std::uint32_t>(i), nb[0], nb[1], nb[2]};
    // Inverse squared distance, softened by a fraction of the cell spacing.
    double spacing = 0.0;
    for (std::size_t e = 1; e < 4; ++e) spacing += arc(centre_[i], centre_[pr.cell[e]]) / 3.0;
    const double soft = 0.3 * spacing;
    double sum = 0.0;
    for (std::size_t e = 0; e < 4; ++e) {
        const double d = arc(pr.dir, centre_[pr.cell[e]]);
        pr.weight[e] = 1.0 / (d * d + soft * soft);
        sum += pr.weight[e];
    }
    for (double& w : pr.weight) w /= sum;
    return pr;
}

CloudField::Frame CloudField::frame(double t_days, double weather_days) const {
    Frame f;
    f.t_days = t_days;
    f.weather_days = weather_days;
    f.cover = precipitation_->cloud_cover_field(t_days);
    f.rain = precipitation_->precipitation_field(t_days);
    f.wind = precipitation_->cloud_wind_field(t_days);
    f.cloud_water = precipitation_->cloud_water_field(t_days);
    f.humidity = precipitation_->humidity_field(t_days);
    return f;
}

double CloudField::pattern(const Vec3& dir, const Vec3& wind_ms, double weather_days) const {
    const double lifetime_days = params_.lifetime_hours / 24.0;
    const double x = weather_days / lifetime_days;
    double sum = 0.0;
    double sum_w2 = 0.0;
    for (int j = 0; j < 2; ++j) {
        const double y = x + 0.5 * j;
        const double cycle = std::floor(y);
        const double f = y - cycle;
        const double weight = 1.0 - std::abs(2.0 * f - 1.0);
        if (weight <= 0.0) continue;
        // Carried by the wind since the pattern was born, f lifetimes ago.
        const double age_s = f * lifetime_days * kSecondsPerDay;
        const Vec3 at = dir - wind_ms * (age_s / radius_m_);
        // Each pattern elsewhere in the noise.
        std::uint64_t h = mix64(seed_ ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(cycle) * 2 + j));
        const Vec3 offset = random_vector(h) * 500.0;
        sum += weight * noise_.fbm(at * frequency_ + offset, params_.octaves);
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

CloudField::Sample CloudField::sample(const Probe& pr, const Frame& f) const {
    Sample s;
    Vec3 wind;
    for (std::size_t e = 0; e < 4; ++e) {
        const std::size_t i = pr.cell[e];
        s.cell_cover += pr.weight[e] * f.cover[i];
        s.rain_mm_day += pr.weight[e] * f.rain[i];
        s.cloud_water_mm += pr.weight[e] * f.cloud_water[i];
        s.humidity += pr.weight[e] * f.humidity[i];
        wind += f.wind[i] * pr.weight[e];
    }
    s.wind = wind - pr.dir * dot(wind, pr.dir);
    if (s.cell_cover <= 1e-4) return s;
    const double thr = threshold(s.cell_cover);
    const double soft = params_.softness * spread_;
    const double n = pattern(pr.dir, s.wind, f.weather_days);
    if (std::isinf(thr)) {
        s.cover = thr < 0.0 ? 1.0 : 0.0;
    } else {
        s.cover = smoothstep(thr - soft, thr + soft, n);
    }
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
    return std::clamp(sample.cover, 0.0, 1.0) * in_cloud_mm / params_.water_content_g_m3;
}

double CloudField::cover(const Vec3& dir, double t_days) const {
    return sample(probe(dir), frame(t_days)).cover;
}

}  // namespace sphorex::procgen
