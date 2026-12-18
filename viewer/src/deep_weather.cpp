// The weather of a deep planet as cells: see deep_weather.hpp.
#include "deep_weather.hpp"

#include <sphorex/math_geo.hpp>
#include <sphorex/random.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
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

/// A far place of the noise for each pattern and scale, so that they do not
/// look alike.
Vec3 pattern_offset(long long pattern, int id) {
    Random random(derive_seed(static_cast<std::uint64_t>(pattern) * 64 + static_cast<std::uint64_t>(id), kNoiseStream));
    return {random.uniform(-1e4, 1e4), random.uniform(-1e4, 1e4), random.uniform(-1e4, 1e4)};
}

/// Share of the sky the single clouds of a genus cover where its systems
/// cover `cover` of it (as CloudField's).
double single_cover(CloudGenus genus, double cover) {
    if (genus == CloudGenus::None) return 0.0;
    cover = std::clamp(cover, 0.0, 1.0);
    if (clouds::CloudGenera::is_sheet(genus)) return 1.0 - (1.0 - cover) * (1.0 - cover);
    return cover * clouds::CloudGenera::small_share(genus);
}

double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// Samples of a day of the star's heating.
constexpr int kDaySamples = 96;

}  // namespace

Vec3 field_place(const Vec3& dir, double sea_radius_m) {
    static const terrain::GradientNoise x(0xF1E1D'0001), y(0xF1E1D'0002), z(0xF1E1D'0003);
    // Its octaves down to some 8 km: finer, the map's points would not show
    // them.
    const Vec3 warp = terrain::fbm3(x, y, z, dir * (sea_radius_m / kFieldWarpScaleM), 5, 2.0, 0.6);
    // Along the ground only.
    const Vec3 along = warp - dir * dot(warp, dir);
    return (dir + along * (kFieldWarpM / sea_radius_m)).normalized();
}

// ---------------------------------------------------------------- WeatherMap

WeatherMap::WeatherMap(const clouds::CloudField& clouds, const Vec3& centre, double sea_radius_m, double t_days,
                       double weather_days, const Daylight* daylight)
    : centre_(centre.normalized()), sea_radius_m_(sea_radius_m), t_days_(t_days), weather_days_(weather_days) {
    const TangentFrame frame = tangent_frame(centre_);
    east_ = frame.east;
    north_ = frame.north;
    reach_ = std::atan(std::sqrt(2.0) * kHalfWidthM / sea_radius_m_);
    const clouds::CloudField::Frame now = clouds.frame(t_days, weather_days);
    const clouds::CloudGenera& genera = clouds.genera();
    const climate::SnowParams& snow = clouds.precipitation().params().snow;
    // The star over the last day, and how much each moment of it still
    // warms the air: the warmth fades in kHeatingHours.
    std::vector<Vec3> star;
    std::vector<double> kept;
    if (daylight && daylight->star && daylight->land) {
        const double step = daylight->day_days / kDaySamples;
        double sum = 0.0;
        for (int k = 0; k < kDaySamples; ++k) {
            star.push_back(daylight->star(t_days - k * step));
            kept.push_back(std::exp(-k * step * 24.0 / Daylight::kHeatingHours));
            sum += kept.back();
        }
        for (double& w : kept) w /= sum;
    }
    points_.resize(static_cast<std::size_t>(kPoints) * kPoints);
    for (int y = 0; y < kPoints; ++y) {
        for (int x = 0; x < kPoints; ++x) {
            const double east_m = (x - 0.5 * (kPoints - 1)) * kSpacingM;
            const double north_m = (y - 0.5 * (kPoints - 1)) * kSpacingM;
            const Vec3 dir = (centre_ * sea_radius_m_ + east_ * east_m + north_ * north_m).normalized();
            const clouds::CloudField::Probe probe = clouds.probe(field_place(dir, sea_radius_m_));
            const clouds::CloudField::Sample s = clouds.sample(probe, now);
            WeatherPoint& p = points_[index(x, y)];
            const double ground_km = clouds.ground_km(probe);
            p.ground_m = 1000.0 * ground_km;
            p.wind = s.wind;
            // The air of the place, in a single cloud of it: the single
            // clouds are drawn here, not taken from the field.
            clouds::CloudSample air = s;
            air.cover = 1.0;
            air.puff = 1.0;
            air.base_shift = 0.0;
            air.high_cover = s.high_cell_cover > 0.0 ? 1.0 : 0.0;
            air.high_puff = 1.0;
            p.genus = s.cell_cover > 0.0 ? genera.genus(air) : CloudGenus::None;
            p.cover = single_cover(p.genus, s.cell_cover);
            p.system_cover = p.genus != CloudGenus::None ? s.cover : 0.0;
            const double base_km = ground_km + genera.local_base_km(air);
            p.base_m = 1000.0 * base_km;
            // The heaps rise as high as the strongest thermals take them: those
            // of the cores of single clouds; the others are as deep as their mean.
            clouds::CloudSample top_air = air;
            if (is_convective(p.genus)) top_air.puff = 2.0;
            p.top_m = 1000.0 * std::max(base_km, genera.top_km(top_air, base_km));
            // A layer, however little water it holds, is some depth: the far
            // clouds draw it.
            if (p.genus != CloudGenus::None && !is_convective(p.genus))
                p.top_m = std::max(p.top_m, p.base_m + CloudShape::kThinnestM);
            p.rain_mm_day = genera.local_rain_mm_day(air);
            p.high_genus = s.high_cell_cover > 0.0 ? genera.high_genus(air) : CloudGenus::None;
            p.high_cover = single_cover(p.high_genus, s.high_cell_cover);
            p.high_system_cover = p.high_genus != CloudGenus::None ? s.high_cover : 0.0;
            const double high_base_km = ground_km + genera.high_base_km(air);
            p.high_base_m = 1000.0 * high_base_km;
            p.high_top_m = std::max(1000.0 * (high_base_km + genera.high_depth_km(air)),
                                    p.high_base_m + CloudShape::kThinnestM);
            p.snow = snow.snows(s.temperature_c + s.warmth_k);
            // Over land the heaps follow the warmth the star gave the ground.
            if (!star.empty() && is_convective(p.genus) && daylight->land(dir)) {
                double now_warmth = 0.0, mean = 0.0;
                for (std::size_t k = 0; k < star.size(); ++k) {
                    const double high = std::max(0.0, dot(dir, star[k]));
                    now_warmth += kept[k] * high;
                    mean += high;
                }
                mean /= static_cast<double>(star.size());
                p.heating = mean > 1e-3 ? now_warmth / mean : 0.0;
                p.cover = std::min(p.cover * p.heating, clouds::CloudGenera::small_share(p.genus));
                p.top_m = p.base_m + (p.top_m - p.base_m) * std::sqrt(std::clamp(p.heating / Daylight::kFullHeating, 0.0, 1.0));
                if (p.cover <= 0.0 || p.top_m <= p.base_m) p.cover = 0.0;
            }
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
    // The genera are those of the corner the cover weighs most at a point a
    // little away, by a noise some kGenusFrayM across: between two genera
    // the line is frayed within the map's cells, not a staircase of them.
    static const terrain::GradientNoise fray_x(0x6E'0001), fray_y(0x6E'0002);
    const Vec3 at_fray = dir.normalized() * (sea_radius_m_ / kGenusFrayM);
    const double gx = std::clamp(fx + kGenusFray * fray_x.fbm(at_fray, 3), 0.0, 1.0);
    const double gy = std::clamp(fy + kGenusFray * fray_y.fbm(at_fray, 3), 0.0, 1.0);
    const std::array<double, 4> wg{(1 - gx) * (1 - gy), gx * (1 - gy), (1 - gx) * gy, gx * gy};

    WeatherPoint out;
    out.heating = 0.0;
    double low = 0.0, high = 0.0, most = -1.0, most_high = -1.0, nearest = -1.0;
    for (std::size_t i = 0; i < 4; ++i) {
        const WeatherPoint& p = *corner[i];
        out.cover += w[i] * p.cover;
        out.high_cover += w[i] * p.high_cover;
        out.system_cover += w[i] * p.system_cover;
        out.high_system_cover += w[i] * p.high_system_cover;
        out.ground_m += w[i] * p.ground_m;
        out.wind = out.wind + p.wind * w[i];
        out.heating += w[i] * p.heating;
        // The heights and the rain of the clouds, weighted by their cover.
        const double c = w[i] * p.cover;
        const double cg = wg[i] * p.cover;
        out.base_m += c * p.base_m;
        out.top_m += c * p.top_m;
        out.rain_mm_day += c * p.rain_mm_day;
        low += c;
        if (cg > most) {
            most = cg;
            out.genus = p.genus;
        }
        const double h = w[i] * p.high_cover;
        const double hg = wg[i] * p.high_cover;
        out.high_base_m += h * p.high_base_m;
        out.high_top_m += h * p.high_top_m;
        high += h;
        if (hg > most_high) {
            most_high = hg;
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

CloudShape::CloudShape(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed, bool falling,
                       const HeapParams& heaps)
    : clouds_(std::move(clouds)), noise_(derive_seed(seed, kNoiseStream)), falling_(falling), heaps_(seed, heaps) {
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

double CloudShape::drifting(const Vec3& place, double weather_days, const Vec3& wind, double scale_m, int id,
                            int detail) const {
    const double lifetime_days = kLifetimeHours / 24.0;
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
        sum += w * noise_.fbm(carried / scale_m + pattern_offset(number, id), std::clamp(detail, 1, kOctaves));
        weights += w * w;
    }
    return weights > 0.0 ? sum / std::sqrt(weights) : 0.0;
}

double CloudShape::pattern(const Vec3& dir, double sea_radius_m, double weather_days, const Vec3& wind, int layer,
                           int detail, double scale_m) const {
    const Vec3 place = dir * sea_radius_m;
    if (layer != 0) return drifting(place, weather_days, wind, kHighCloudM, 1, detail);
    // Between the scales kCloudM·2^(k/2) on either side, blended.
    const double steps = std::max(0.0, 2.0 * std::log2(std::max(scale_m, kCloudM) / kCloudM));
    const double k = std::floor(steps);
    const double f = steps - k;
    const auto at = [&](double step) {
        return drifting(place, weather_days, wind, kCloudM * std::exp2(0.5 * step), 2 + static_cast<int>(step), detail);
    };
    if (f < 1e-9) return at(k);
    return ((1.0 - f) * at(k) + f * at(k + 1.0)) / std::sqrt((1.0 - f) * (1.0 - f) + f * f);
}

Heaps CloudShape::heaps_near(const WeatherMap& map, const Vec3& dir, double radius_m, double sea_radius_m,
                             double weather_days, double cell_m) const {
    const HeapField::Systems systems = [&](const Vec3& at, const WeatherPoint& place) {
        return system(at, sea_radius_m, weather_days, place.wind, 0, kOctaves) > threshold(place.system_cover);
    };
    return heaps_.near(map, dir, radius_m, sea_radius_m, weather_days, cell_m, ceiling_m(),
                       clouds_->params().rain_from_mm_day, falling_, systems);
}

double CloudShape::Parts::cloud_from_m() const {
    double from = std::numeric_limits<double>::infinity();
    if (layer.to_m > layer.from_m) from = layer.from_m;
    if (heap.to_m > heap.from_m) from = std::min(from, heap.from_m);
    return from;
}

CloudShape::Parts CloudShape::parts(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days,
                                    int detail, const Heaps* heaps) const {
    Parts out;
    const WeatherPoint& p = out.place = map.at(dir);
    const double ceiling = ceiling_m();
    const double rain_from = clouds_->params().rain_from_mm_day;
    // How far into a cloud the noise is, from 0 at its edge to 1 kEdge
    // over its threshold and further: within a system it is whole, as the far
    // clouds draw it, and thins only towards its edges.
    const auto core = [&](double noise, double cover) {
        return std::clamp((noise - threshold(cover)) / kEdge, 0.0, 1.0);
    };

    // Layers and ripples: a flat base, thinning to their edges. Their cores
    // (and all of a sheet) rain.
    out.rain_from_m = std::max(0.0, p.ground_m - kRainUnderGroundM);
    out.snow = p.snow;
    if (!is_convective(p.genus) && p.system_cover >= kMinCover && p.genus != CloudGenus::None &&
        p.top_m > p.base_m) {
        const double depth = p.top_m - p.base_m;
        const double noise = system(dir, sea_radius_m, weather_days, p.wind, 0, detail);
        if (noise > threshold(p.system_cover)) {
            const double c = core(noise, p.system_cover);
            out.sheet = clouds::CloudGenera::is_sheet(p.genus);
            const double rise = out.sheet ? std::sqrt(std::min(1.0, 2.0 * c)) : std::sqrt(c);
            out.layer = {p.base_m, std::min(ceiling, p.base_m + std::max(1.0, depth * rise)), cloud_contents(p.genus)};
            out.layer_core = c;
            out.rains = falling_ && p.rain_mm_day >= rain_from && (out.sheet || c >= kRainCore);
        }
    }
    // The heaps, of rising air.
    std::optional<Heaps> own;
    if (!heaps || !heaps->holds(dir)) {
        own = heaps_near(map, dir, 0.0, sea_radius_m, weather_days);
        heaps = &*own;
    }
    out.heap = heaps->column(dir);
    if (out.heap.rains) {
        out.rain_from_m = out.rains ? std::min(out.rain_from_m, out.heap.rain_from_m) : out.heap.rain_from_m;
        out.snow = out.heap.snow;
        out.rains = true;
    }
    if (!(out.cloud_from_m() > out.rain_from_m)) out.rains = false;

    if (p.high_system_cover >= kMinCover && p.high_genus != CloudGenus::None && p.high_top_m > p.high_base_m) {
        const double noise = system(dir, sea_radius_m, weather_days, p.wind, 1, detail);
        if (noise > threshold(p.high_system_cover)) {
            const double e = core(noise, p.high_system_cover);
            const double below = std::max(out.layer.to_m, out.heap.to_m > out.heap.from_m ? out.heap.to_m : 0.0);
            const double from = std::max(p.high_base_m, below);
            const double to = std::min(ceiling, p.high_base_m + (p.high_top_m - p.high_base_m) * (0.4 + 0.6 * e));
            if (to > from) {
                out.high = {from, to, cloud_contents(p.high_genus)};
                out.high_core = e;
            }
        }
    }
    return out;
}

SkyColumn CloudShape::column(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days,
                             int detail, const Heaps* heaps) const {
    const Parts q = parts(map, dir, sea_radius_m, weather_days, detail, heaps);
    SkyColumn out;
    SkyColumn::Run cloud = q.layer;
    if (q.heap.to_m > q.heap.from_m) {
        if (cloud.to_m > cloud.from_m) {
            cloud.from_m = std::min(cloud.from_m, q.heap.from_m);
            cloud.to_m = std::max(cloud.to_m, q.heap.to_m);
        } else {
            cloud.from_m = q.heap.from_m;
            cloud.to_m = q.heap.to_m;
        }
        cloud.contents = cloud_contents(q.heap.genus);
    }
    if (q.rains) {
        const SkyContents falling = q.snow ? SkyContents::Snow : SkyContents::Rain;
        out.runs[out.count++] = {q.rain_from_m, cloud.from_m, static_cast<std::uint8_t>(falling)};
    }
    if (cloud.to_m > cloud.from_m) out.runs[out.count++] = cloud;
    if (q.high.to_m > q.high.from_m) out.runs[out.count++] = q.high;
    return out;
}

void CloudShape::cells(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days, int detail,
                       const Heaps& heaps, double cell_m, std::span<const Vec3> points, std::span<SkyCell> out) const {
    std::fill(out.begin(), out.end(), SkyCell{});
    const Parts q = parts(map, dir, sea_radius_m, weather_days, detail, &heaps);
    const bool layer = q.layer.to_m > q.layer.from_m;
    const bool high = q.high.to_m > q.high.from_m;
    const bool heap = q.heap.to_m > q.heap.from_m;
    if (!layer && !high && !heap && !q.rains) return;
    thread_local std::vector<Heaps::Over> bubbles;
    if (heap) {
        heaps.over(dir, bubbles);
    } else {
        bubbles.clear();
    }
    const double lowest = q.rains ? q.rain_from_m
                                  : std::min({layer ? q.layer.from_m : 1e30, heap ? q.heap.from_m : 1e30,
                                              high ? q.high.from_m : 1e30});
    const double highest = std::max({layer ? std::max(q.layer.to_m, q.layer.from_m + 2.0 * cell_m) : -1e30,
                                     heap ? q.heap.to_m : -1e30,
                                     high ? std::max(q.high.to_m, q.high.from_m + 2.0 * cell_m) : -1e30});
    const double rain_to = q.cloud_from_m();
    // The noise that frays the edges, drifting with the clouds.
    const double fray_m = std::max(kFrayM, 2.0 * cell_m);
    const Vec3 drift = q.place.wind * (weather_days * 86400.0);
    const auto fray = [&](const Vec3& point) {
        return noise_.fbm((point - drift) / fray_m + Vec3{17.3, -41.9, 8.1}, 2);
    };
    const auto dense = [](double inside) { return smoothstep(0.0, kDenseIn, inside); };
    const auto byte = [](double d) { return static_cast<std::uint8_t>(std::clamp(d, 0.0, 1.0) * 255.0 + 0.5); };
    for (std::size_t i = 0; i < points.size() && i < out.size(); ++i) {
        const double h = points[i].length() - sea_radius_m;
        if (h < 0.0 || h < lowest - kCondensingM || h >= highest + kCondensingM) continue;
        SkyCell& cell = out[i];
        // The heaps: the field of their bubbles, over their bases.
        if (!bubbles.empty()) {
            double best = 0.0, base = 0.0;
            CloudGenus genus = CloudGenus::Cumulus;
            bool found = false;
            for (const Heaps::Over& b : bubbles) {
                if (h < b.base_m) continue;
                const double dz = (h - b.z_m) / b.v_m;
                const double f = b.room - dz * dz;
                if (!found || f > best) {
                    best = f;
                    base = b.base_m;
                    genus = b.genus;
                    found = true;
                }
            }
            if (found && best > -kFray) {
                const double d = dense(best + kFray * fray(points[i])) * std::clamp((h - base) / kCondensingM, 0.0, 1.0);
                if (d > 0.0) {
                    cell = {byte(d), static_cast<std::uint8_t>(genus)};
                    if (cell.density > 0) continue;
                }
            }
        }
        // Layers and the high clouds: densest in their middles, and two
        // cells deep at least, so that coarse cells, seen from far, do not
        // lose the thin ones between their middles.
        const auto in_layer = [&](SkyColumn::Run run, double core) {
            if (run.to_m <= run.from_m) return 0.0;
            run.to_m = std::max(run.to_m, run.from_m + 2.0 * cell_m);
            if (h < run.from_m - kCondensingM || h >= run.to_m + kCondensingM) return 0.0;
            const double depth = run.to_m - run.from_m;
            const double t = (h - run.from_m) / depth;
            const double middle = 1.0 - std::abs(2.0 * t - 1.0);  // 0 at its base and top, 1 midway
            return dense(std::min(middle, std::sqrt(core)) + kFray * fray(points[i]));
        };
        if (layer) {
            const double d = in_layer(q.layer, q.sheet ? std::min(1.0, 2.0 * q.layer_core) : q.layer_core);
            if (d > 0.0) {
                cell = {byte(d), static_cast<std::uint8_t>(q.layer.contents - static_cast<std::uint8_t>(SkyContents::Cloud))};
                if (cell.density > 0) continue;
            }
        }
        if (high) {
            const double d = in_layer(q.high, q.high_core);
            if (d > 0.0) {
                cell = {byte(d), static_cast<std::uint8_t>(q.high.contents - static_cast<std::uint8_t>(SkyContents::Cloud))};
                if (cell.density > 0) continue;
            }
        }
        // The rain under them.
        if (q.rains && h >= q.rain_from_m && h < rain_to) {
            const double heavy = std::clamp(q.place.rain_mm_day / kHeavyRainMmDay, 0.1, 1.0);
            cell = {byte(heavy), q.snow ? kSnowKind : kRainKind};
        }
    }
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
