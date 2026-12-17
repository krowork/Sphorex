// The weather of a deep planet as cells: see deep_weather.hpp.
#include "deep_weather.hpp"

#include <sphorex/math_geo.hpp>
#include <sphorex/random.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace sphorex::viewer {

namespace {

using clouds::CloudGenus;

/// Samples of the pattern that measure its spread.
constexpr int kQuantileSamples = 4096;
/// Stream of the planet's seed for the clouds' noise.
constexpr std::uint64_t kNoiseStream = 0xC10D'5EED;

/// How much a pattern of an age (in lifetimes, [0, 1)) shows: none at its
/// birth and its end, all at the middle of its life. Two half a lifetime
/// apart add up to 1.
double presence(double age) {
    const double s = std::sin(std::numbers::pi * age);
    return s * s;
}

/// A far place of the noise for each pattern and layer, so that they do not
/// look alike.
Vec3 pattern_offset(long long pattern, int layer) {
    Random random(derive_seed(static_cast<std::uint64_t>(pattern) * 4 + static_cast<std::uint64_t>(layer),
                              kNoiseStream));
    return {random.uniform(-1e4, 1e4), random.uniform(-1e4, 1e4), random.uniform(-1e4, 1e4)};
}

/// The heaps rise in domes; the sheets are even.
bool heaps(CloudGenus genus) { return !clouds::CloudGenera::is_sheet(genus); }

}  // namespace

// ---------------------------------------------------------------- WeatherMap

WeatherMap::WeatherMap(const clouds::CloudField& clouds, const Vec3& centre, double sea_radius_m, double t_days,
                       double weather_days)
    : centre_(centre.normalized()), sea_radius_m_(sea_radius_m), t_days_(t_days), weather_days_(weather_days) {
    const TangentFrame frame = tangent_frame(centre_);
    east_ = frame.east;
    north_ = frame.north;
    reach_ = std::atan(std::sqrt(2.0) * kHalfWidthM / sea_radius_m_);
    const clouds::CloudField::Frame now = clouds.frame(t_days, weather_days);
    const clouds::CloudGenera& genera = clouds.genera();
    const climate::SnowParams& snow = clouds.precipitation().params().snow;
    points_.resize(static_cast<std::size_t>(kPoints) * kPoints);
    for (int y = 0; y < kPoints; ++y) {
        for (int x = 0; x < kPoints; ++x) {
            const double east_m = (x - 0.5 * (kPoints - 1)) * kSpacingM;
            const double north_m = (y - 0.5 * (kPoints - 1)) * kSpacingM;
            const Vec3 dir = (centre_ * sea_radius_m_ + east_ * east_m + north_ * north_m).normalized();
            const clouds::CloudField::Probe probe = clouds.probe(dir);
            const clouds::CloudField::Sample s = clouds.sample(probe, now);
            WeatherPoint& p = points_[index(x, y)];
            const double ground_km = clouds.ground_km(probe);
            p.ground_m = 1000.0 * ground_km;
            // The single clouds of the heaps leave gaps between them even
            // where their systems fill the sky.
            p.genus = genera.genus(s);
            p.cover = std::clamp(s.cover, 0.0, 1.0) *
                      (p.genus == CloudGenus::None ? 1.0 : clouds::CloudGenera::small_share(p.genus));
            const double base_km = ground_km + genera.local_base_km(s);
            p.base_m = 1000.0 * base_km;
            p.top_m = 1000.0 * std::max(base_km, genera.top_km(s, base_km));
            p.high_genus = genera.high_genus(s);
            p.high_cover = std::clamp(s.high_cover, 0.0, 1.0) *
                           (p.high_genus == CloudGenus::None ? 1.0 : clouds::CloudGenera::small_share(p.high_genus));
            const double high_base_km = ground_km + genera.high_base_km(s);
            p.high_base_m = 1000.0 * high_base_km;
            p.high_top_m = 1000.0 * (high_base_km + genera.high_depth_km(s));
            p.rain_mm_day = genera.local_rain_mm_day(s);
            p.snow = snow.snows(s.temperature_c + s.warmth_k);
            p.wind = s.wind;
        }
    }
}

bool WeatherMap::place(const Vec3& dir, double& x, double& y) const {
    const double along = dot(dir, centre_);
    if (along <= 0.0) return false;
    const Vec3 on = dir * (sea_radius_m_ / along);  // on the plane that touches the planet at the centre
    x = dot(on, east_) / kSpacingM + 0.5 * (kPoints - 1);
    y = dot(on, north_) / kSpacingM + 0.5 * (kPoints - 1);
    return x >= 0.0 && y >= 0.0 && x <= kPoints - 1 && y <= kPoints - 1;
}

WeatherPoint WeatherMap::at(const Vec3& dir) const {
    double x = 0.0, y = 0.0;
    if (!place(dir, x, y)) return {};
    const int x0 = std::min(static_cast<int>(x), kPoints - 2);
    const int y0 = std::min(static_cast<int>(y), kPoints - 2);
    const double fx = x - x0, fy = y - y0;
    const std::array<const WeatherPoint*, 4> corner{
        &points_[index(x0, y0)], &points_[index(x0 + 1, y0)], &points_[index(x0, y0 + 1)], &points_[index(x0 + 1, y0 + 1)]};
    const std::array<double, 4> w{(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};

    WeatherPoint out;
    double low = 0.0, high = 0.0, most = -1.0, most_high = -1.0, nearest = -1.0;
    for (std::size_t i = 0; i < 4; ++i) {
        const WeatherPoint& p = *corner[i];
        out.cover += w[i] * p.cover;
        out.high_cover += w[i] * p.high_cover;
        out.ground_m += w[i] * p.ground_m;
        out.wind = out.wind + p.wind * w[i];
        // The heights and the rain of the clouds, weighted by their cover.
        const double c = w[i] * p.cover;
        out.base_m += c * p.base_m;
        out.top_m += c * p.top_m;
        out.rain_mm_day += c * p.rain_mm_day;
        low += c;
        if (c > most) {
            most = c;
            out.genus = p.genus;
        }
        const double h = w[i] * p.high_cover;
        out.high_base_m += h * p.high_base_m;
        out.high_top_m += h * p.high_top_m;
        high += h;
        if (h > most_high) {
            most_high = h;
            out.high_genus = p.high_genus;
        }
        if (w[i] > nearest) {
            nearest = w[i];
            out.snow = p.snow;
        }
    }
    if (low > 0.0) {
        out.base_m /= low;
        out.top_m /= low;
        out.rain_mm_day /= low;
    } else {
        out.genus = CloudGenus::None;
    }
    if (high > 0.0) {
        out.high_base_m /= high;
        out.high_top_m /= high;
    } else {
        out.high_genus = CloudGenus::None;
    }
    return out;
}

std::array<double, 2> WeatherMap::mean_cover(const Vec3& dir, double radius_m) const {
    const TangentFrame frame = tangent_frame(dir);
    const Vec3 at_dir = dir.normalized() * sea_radius_m_;
    constexpr int kSide = 5;
    std::array<double, 2> sum{0.0, 0.0};
    for (int i = 0; i < kSide; ++i) {
        for (int j = 0; j < kSide; ++j) {
            const double e = radius_m * (2.0 * i / (kSide - 1) - 1.0);
            const double n = radius_m * (2.0 * j / (kSide - 1) - 1.0);
            const WeatherPoint p = at(at_dir + frame.east * e + frame.north * n);
            sum[0] += p.cover;
            sum[1] += p.high_cover;
        }
    }
    return {sum[0] / (kSide * kSide), sum[1] / (kSide * kSide)};
}

// ---------------------------------------------------------------- CloudShape

CloudShape::CloudShape(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed, bool falling)
    : clouds_(std::move(clouds)), noise_(derive_seed(seed, kNoiseStream)), falling_(falling) {
    Random random(derive_seed(seed, kNoiseStream + 1));
    quantile_.reserve(kQuantileSamples);
    for (int i = 0; i < kQuantileSamples; ++i) {
        const Vec3 p{random.uniform(-500.0, 500.0), random.uniform(-500.0, 500.0), random.uniform(-500.0, 500.0)};
        quantile_.push_back(noise_.fbm(p, kOctaves));
    }
    std::sort(quantile_.begin(), quantile_.end());
}

double CloudShape::ceiling_m() const noexcept { return 1000.0 * clouds_->params().tropopause_km + 1000.0; }

double CloudShape::threshold(double cover) const {
    const double at = std::clamp(1.0 - cover, 0.0, 1.0) * static_cast<double>(quantile_.size() - 1);
    const auto i = static_cast<std::size_t>(at);
    if (i + 1 >= quantile_.size()) return quantile_.back();
    return quantile_[i] + (at - static_cast<double>(i)) * (quantile_[i + 1] - quantile_[i]);
}

double CloudShape::pattern(const Vec3& dir, double sea_radius_m, double weather_days, const Vec3& wind, int layer,
                           int detail) const {
    const double lifetime_days = kLifetimeHours / 24.0;
    const double scale = layer == 0 ? kCloudM : kHighCloudM;
    const Vec3 place = dir * sea_radius_m;
    double sum = 0.0, weights = 0.0;
    for (int half = 0; half < 2; ++half) {
        // Two patterns half a lifetime apart, each laid where the wind has
        // carried it since the middle of its life.
        const double u = weather_days / lifetime_days + 0.5 * half;
        const double born = std::floor(u);
        const double w = presence(u - born);
        if (w <= 0.0) continue;
        const double middle_days = (born + 0.5 - 0.5 * half) * lifetime_days;
        const Vec3 carried = place - wind * ((weather_days - middle_days) * 86400.0);
        const long long number = static_cast<long long>(born) * 2 + half;
        sum += w * noise_.fbm(carried / scale + pattern_offset(number, layer), std::clamp(detail, 1, kOctaves));
        weights += w * w;
    }
    return weights > 0.0 ? sum / std::sqrt(weights) : 0.0;
}

SkyColumn CloudShape::column(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days,
                             int detail) const {
    SkyColumn out;
    const WeatherPoint p = map.at(dir);
    const double ceiling = ceiling_m();
    // How far into the core of a cloud the noise is, from 0 at its edge to 1
    // at its peak: the share of its cover it stands over.
    const auto core = [&](double noise, double cover) {
        const double above = static_cast<double>(quantile_.end() - std::upper_bound(quantile_.begin(), quantile_.end(), noise)) /
                             static_cast<double>(quantile_.size());
        return std::clamp(1.0 - above / std::max(cover, 1e-9), 0.0, 1.0);
    };

    SkyColumn::Run cloud{};
    double cloud_core = 0.0;
    if (p.cover >= kMinCover && p.genus != CloudGenus::None && p.top_m > p.base_m) {
        const double noise = pattern(dir, sea_radius_m, weather_days, p.wind, 0, detail);
        if (noise > threshold(p.cover)) {
            cloud_core = core(noise, p.cover);
            const double depth = p.top_m - p.base_m;
            const double rise = heaps(p.genus) ? 0.1 + 0.9 * cloud_core : 0.75 + 0.25 * cloud_core;
            cloud = {p.base_m, std::min(ceiling, p.base_m + std::max(1.0, depth * rise)), cloud_contents(p.genus)};
        }
    }
    // The heaps rain from their cores, the sheets all over. Whether a heap's
    // core rains is told by the pattern without its finest octaves, so
    // that the rain falls in wide curtains, not in ragged threads.
    bool rains = falling_ && cloud.to_m > cloud.from_m && p.rain_mm_day >= clouds_->params().rain_from_mm_day;
    if (rains && heaps(p.genus)) {
        rains = core(pattern(dir, sea_radius_m, weather_days, p.wind, 0, kRainDetail), p.cover) >= kRainCore;
    }
    if (rains) {
        const double from = std::max(0.0, p.ground_m - kRainUnderGroundM);
        if (from < cloud.from_m) {
            const SkyContents falling = p.snow ? SkyContents::Snow : SkyContents::Rain;
            out.runs[out.count++] = {from, cloud.from_m, static_cast<std::uint8_t>(falling)};
        }
    }
    if (cloud.to_m > cloud.from_m) out.runs[out.count++] = cloud;

    if (p.high_cover >= kMinCover && p.high_genus != CloudGenus::None && p.high_top_m > p.high_base_m) {
        const double noise = pattern(dir, sea_radius_m, weather_days, p.wind, 1, detail);
        if (noise > threshold(p.high_cover)) {
            const double e = core(noise, p.high_cover);
            const double from = std::max(p.high_base_m, cloud.to_m);
            const double to = std::min(ceiling, p.high_base_m + (p.high_top_m - p.high_base_m) * (0.4 + 0.6 * e));
            if (to > from) out.runs[out.count++] = {from, to, cloud_contents(p.high_genus)};
        }
    }
    return out;
}

// ---------------------------------------------------------------- falling

std::vector<FallingStreak> falling_streaks(const Vec3& eye, std::uint8_t contents, double mm_day, const Vec3& wind,
                                           double time_s) {
    std::vector<FallingStreak> out;
    if (!is_falling(contents)) return out;
    const bool snow = contents == static_cast<std::uint8_t>(SkyContents::Snow);
    // Drops fall at some 8 m/s, flakes at 1; both go with the wind, which
    // carries the flakes more.
    const Vec3 down = -eye.normalized();
    const Vec3 fall = down * (snow ? 1.2 : 8.0) + wind * (snow ? 0.6 : 0.25);
    const double length_s = snow ? 0.06 : 0.07;  // how long a streak's way is
    const auto count = static_cast<std::size_t>(std::clamp((snow ? 250.0 : 400.0) + (snow ? 60.0 : 110.0) * mm_day,
                                                           0.0, snow ? 5000.0 : 8000.0));
    out.reserve(count);
    const auto wrap = [](double v) { return v - kFallingBoxM * std::floor(v / kFallingBoxM) - 0.5 * kFallingBoxM; };
    const TangentFrame f = tangent_frame(eye);
    Random random(0x5EED'F411);
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 start{random.uniform(0.0, kFallingBoxM), random.uniform(0.0, kFallingBoxM),
                         random.uniform(0.0, kFallingBoxM)};
        const double phase = random.uniform(0.0, 2.0 * std::numbers::pi);
        Vec3 at = start + fall * time_s - eye;
        if (snow) {
            // Flakes sway as they fall.
            at = at + f.east * (0.4 * std::sin(1.3 * time_s + phase)) + f.north * (0.4 * std::cos(1.1 * time_s + phase));
        }
        const Vec3 head{wrap(at.x), wrap(at.y), wrap(at.z)};
        out.push_back({head, head - fall * length_s});
    }
    return out;
}

}  // namespace sphorex::viewer
