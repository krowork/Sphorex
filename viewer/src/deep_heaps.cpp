// The heaps of a deep planet as clouds of rising air: see deep_heaps.hpp.
#include "deep_heaps.hpp"

#include "deep_weather.hpp"

#include <sphorex/math_geo.hpp>
#include <sphorex/random.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>

namespace sphorex::viewer {

namespace {

using clouds::CloudGenus;

/// Stream of the planet's seed for the thermals.
constexpr std::uint64_t kHeapStream = 0x7E8A'1B5E;

double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

double spacing_of(const HeapParams& hp, int grid) { return hp.finest_spacing_m * std::exp2(0.5 * grid); }

/// The spacing of a place's grid (m) and how many times wider than they
/// are deep its heaps are, for its clouds' depth and the cells they are
/// seen in.
struct PlaceGrid {
    double spacing = 0.0;
    double wider = 1.0;
};
PlaceGrid place_grid(const HeapParams& hp, double depth_m, double cell_m) {
    const double natural = hp.spacing_per_depth * depth_m;
    const double least = std::max(hp.finest_spacing_m, hp.spacing_per_cell * cell_m);
    const double spacing = std::max(natural, least);
    return {spacing, spacing / natural};
}
/// Where a spacing falls among the grids' (0 … grids − 1).
double grid_at(const HeapParams& hp, double spacing) {
    return std::clamp(2.0 * std::log2(spacing / hp.finest_spacing_m), 0.0, hp.grids - 1.0);
}
/// How much of a place's thermals are on a grid: those of the two grids
/// around its spacing, blended.
double grid_weight(const HeapParams& hp, int grid, double spacing) {
    const double at = grid_at(hp, spacing);
    const int below = static_cast<int>(std::floor(at));
    const double f = at - below;
    if (grid == below) return 1.0 - f;
    if (grid == below + 1) return f;
    return 0.0;
}

std::uint64_t cell_seed(const HeapParams& hp, std::uint64_t seed, int grid, int set, long long epoch,
                        const std::array<long long, 3>& cell) {
    std::uint64_t h = derive_seed(seed, static_cast<std::uint64_t>(grid * hp.sets + set));
    h = derive_seed(h, static_cast<std::uint64_t>(epoch));
    for (const long long c : cell) h = derive_seed(h, static_cast<std::uint64_t>(c));
    return h;
}

}  // namespace

// ---------------------------------------------------------------- HeapParams

void HeapParams::check() const {
    const auto require = [](bool ok, const char* what) {
        if (!ok) throw std::invalid_argument(std::string("heaps: ") + what);
    };
    require(epoch_hours > 0.0 && sets >= 1, "epoch_hours must be > 0 and sets ≥ 1");
    require(shortest_life > 0.0 && shortest_life <= longest_life && longest_life <= 1.0,
            "need 0 < shortest_life ≤ longest_life ≤ 1");
    require(finest_spacing_m > 0.0 && grids >= 1, "finest_spacing_m must be > 0 and grids ≥ 1");
    require(spacing_per_depth > 0.0 && spacing_per_cell >= 0.0, "spacing_per_depth must be > 0");
    require(most_cover > 0.0 && most_cover < 1.0, "need 0 < most_cover < 1");
    require(radius_per_depth > 0.0 && most_stacked >= 1 && lean_most >= 0.0 && children >= 0 && grandchildren >= 0,
            "radius_per_depth must be > 0, most_stacked ≥ 1, and none of the rest < 0");
    require(growing > 0.0 && growing <= dissolving && dissolving < 1.0, "need 0 < growing ≤ dissolving < 1");
    require(base_spread_m >= 0.0 && rain_depth >= 0.0 && raining_m >= 0.0 && rain_width >= 0.0 && tower_m >= 0.0,
            "base_spread_m, rain_depth, raining_m, rain_width and tower_m must be ≥ 0");
}

// ---------------------------------------------------------------- Heaps

Heaps::Heaps(const Vec3& centre, double radius_m, double sea_radius_m, std::vector<Heap> heaps)
    : centre_(centre.normalized()), radius_m_(radius_m), sea_radius_m_(sea_radius_m), heaps_(std::move(heaps)) {
    const TangentFrame f = tangent_frame(centre_);
    east_ = f.east;
    north_ = f.north;
    double reach = 0.0;
    for (const Heap& h : heaps_) reach = std::max(reach, h.reach_m);
    half_width_m_ = radius_m_ + 2.0 * reach + 1.0;
    bins_.resize(static_cast<std::size_t>(kBins) * kBins);
    const double bin = 2.0 * half_width_m_ / kBins;
    const auto index = [&](double v) { return std::clamp(static_cast<int>(std::floor((v + half_width_m_) / bin)), 0, kBins - 1); };
    for (std::size_t i = 0; i < heaps_.size(); ++i) {
        const Heap& h = heaps_[i];
        const double x = dot(h.dir, east_) * sea_radius_m_;
        const double y = dot(h.dir, north_) * sea_radius_m_;
        for (int by = index(y - h.reach_m); by <= index(y + h.reach_m); ++by) {
            for (int bx = index(x - h.reach_m); bx <= index(x + h.reach_m); ++bx) {
                bins_[static_cast<std::size_t>(by) * kBins + static_cast<std::size_t>(bx)].push_back(
                    static_cast<std::uint32_t>(i));
            }
        }
    }
}

bool Heaps::holds(const Vec3& dir) const noexcept {
    return dot(dir, centre_) > 0.0 && (dir - centre_).length() * sea_radius_m_ <= radius_m_;
}

Heaps::Column Heaps::column(const Vec3& dir) const {
    Column out;
    if (heaps_.empty() || dot(dir, centre_) <= 0.0) return out;
    const double x = dot(dir, east_) * sea_radius_m_;
    const double y = dot(dir, north_) * sea_radius_m_;
    if (std::abs(x) >= half_width_m_ || std::abs(y) >= half_width_m_) return out;
    const double bin = 2.0 * half_width_m_ / kBins;
    const auto bx = static_cast<std::size_t>(std::clamp(static_cast<int>((x + half_width_m_) / bin), 0, kBins - 1));
    const auto by = static_cast<std::size_t>(std::clamp(static_cast<int>((y + half_width_m_) / bin), 0, kBins - 1));
    const double r2 = sea_radius_m_ * sea_radius_m_;
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const std::uint32_t i : bins_[by * kBins + bx]) {
        const Heap& h = heaps_[i];
        const double d2 = (dir - h.dir).length_squared() * r2;
        if (d2 > h.reach_m * h.reach_m) continue;
        bool hit = false;
        for (const HeapBubble& b : h.bubbles) {
            const double across2 = (dir - b.dir).length_squared() * r2;
            if (across2 >= b.r_m * b.r_m) continue;
            const double half = b.v_m * std::sqrt(1.0 - across2 / (b.r_m * b.r_m));
            const double from = std::max(b.z_m - half, h.base_m);  // cut flat at the base
            const double to = b.z_m + half;
            if (to <= from) continue;
            low = std::min(low, from);
            high = std::max(high, to);
            hit = true;
        }
        if (hit && (out.genus == CloudGenus::None || h.genus == CloudGenus::Cumulonimbus)) out.genus = h.genus;
        if (h.rain_reach_m > 0.0 && d2 < h.rain_reach_m * h.rain_reach_m) {
            out.rain_from_m = out.rains ? std::min(out.rain_from_m, h.rain_from_m) : h.rain_from_m;
            out.rains = true;
            out.snow = h.snow;
        }
    }
    if (high > low) {
        out.from_m = low;
        out.to_m = high;
    } else {
        out.genus = CloudGenus::None;
    }
    return out;
}

void Heaps::over(const Vec3& dir, std::vector<Over>& out) const {
    out.clear();
    if (heaps_.empty() || dot(dir, centre_) <= 0.0) return;
    const double x = dot(dir, east_) * sea_radius_m_;
    const double y = dot(dir, north_) * sea_radius_m_;
    if (std::abs(x) >= half_width_m_ || std::abs(y) >= half_width_m_) return;
    const double bin = 2.0 * half_width_m_ / kBins;
    const auto bx = static_cast<std::size_t>(std::clamp(static_cast<int>((x + half_width_m_) / bin), 0, kBins - 1));
    const auto by = static_cast<std::size_t>(std::clamp(static_cast<int>((y + half_width_m_) / bin), 0, kBins - 1));
    const double r2 = sea_radius_m_ * sea_radius_m_;
    for (const std::uint32_t i : bins_[by * kBins + bx]) {
        const Heap& h = heaps_[i];
        if ((dir - h.dir).length_squared() * r2 > h.reach_m * h.reach_m) continue;
        for (const HeapBubble& b : h.bubbles) {
            const double across2 = (dir - b.dir).length_squared() * r2;
            if (across2 >= b.r_m * b.r_m) continue;
            out.push_back({b.z_m, b.v_m, 1.0 - across2 / (b.r_m * b.r_m), h.base_m, h.genus});
        }
    }
}

// ---------------------------------------------------------------- HeapField

HeapField::HeapField(std::uint64_t seed, const HeapParams& params)
    : params_(params), seed_(derive_seed(seed, kHeapStream)) {
    params_.check();
    // The mean footprint of a place's heaps over their lives, measured on
    // heaps 2 km deep at most: they scale with their depth.
    Random random(derive_seed(seed_, 1));
    WeatherPoint place;
    place.base_m = 1000.0;
    place.top_m = 3000.0;
    place.genus = CloudGenus::Cumulus;
    place.cover = 0.5;
    const double sea_radius_m = 6.4e6;
    const Vec3 up{0.0, 0.0, 1.0};
    const TangentFrame f = tangent_frame(up);
    constexpr int kHeaps = 256;
    constexpr int kPoints = 256;
    double area = 0.0;
    for (int i = 0; i < kHeaps; ++i) {
        const double stage = random.unit();
        const Heap h = make(place, up, sea_radius_m, stage, random.bits(), 1.0, 0.0,
                            std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity());
        if (h.bubbles.empty()) continue;
        int hits = 0;
        for (int j = 0; j < kPoints; ++j) {
            const double angle = random.uniform(0.0, 2.0 * std::numbers::pi);
            const double r = h.reach_m * std::sqrt(random.unit());
            const Vec3 dir = (up * sea_radius_m + f.east * (r * std::cos(angle)) + f.north * (r * std::sin(angle))).normalized();
            for (const HeapBubble& b : h.bubbles) {
                if ((dir - b.dir).length_squared() * sea_radius_m * sea_radius_m < b.r_m * b.r_m) {
                    ++hits;
                    break;
                }
            }
        }
        area += std::numbers::pi * h.reach_m * h.reach_m * hits / kPoints;
    }
    const double radius = params_.radius_per_depth * (place.top_m - place.base_m);
    footprint_ = area / kHeaps / (radius * radius);
}

Heap HeapField::make(const WeatherPoint& p, const Vec3& dir, double sea_radius_m, double stage, std::uint64_t seed,
                     double wider, double cell_m, double ceiling_m, double rain_from_mm_day) const {
    const HeapParams& hp = params_;
    Random random(seed);
    Heap h;
    h.dir = dir;
    const double depth = std::max(0.0, p.top_m - p.base_m);
    // Many thermals stop low; few rise as high as the strongest.
    const double u = random.unit();
    const double strength = 0.25 + 0.75 * u * u;
    const double own_depth = depth * strength;
    const double grown = smoothstep(0.0, hp.growing, stage);
    const double kept = 1.0 - smoothstep(hp.dissolving, 1.0, stage);
    const double deep = own_depth * (0.2 + 0.8 * grown);
    const double radius = hp.radius_per_depth * own_depth * random.uniform(0.8, 1.25) * wider * (0.35 + 0.65 * grown);
    h.base_m = std::max(0.0, p.base_m + random.uniform(-1.0, 1.0) * hp.base_spread_m);
    h.genus = p.genus == CloudGenus::Cumulonimbus && own_depth >= hp.tower_m ? CloudGenus::Cumulonimbus
                                                                           : CloudGenus::Cumulus;
    const TangentFrame f = tangent_frame(dir);
    const auto across = [&](double angle) { return f.east * std::cos(angle) + f.north * std::sin(angle); };
    const Vec3 lean = across(random.uniform(0.0, 2.0 * std::numbers::pi)) * random.uniform(0.0, hp.lean_most);
    const Vec3 at_base = dir * sea_radius_m;
    const auto add = [&](const Vec3& off, double z, double r, double v) {
        r *= kept;
        v *= kept;
        if (r <= 0.0 || r < 0.5 * cell_m || z >= ceiling_m) return;
        h.bubbles.push_back({(at_base + off).normalized(), z, r, std::min(v, ceiling_m - z)});
    };
    const int stacked = radius > 0.0 ? std::clamp(static_cast<int>(std::lround(deep / (1.6 * radius))), 1, hp.most_stacked) : 1;
    for (int k = 0; k < stacked; ++k) {
        // A stack of bubbles from the base up, the higher narrower, each
        // lifted out of the one under it.
        const double z = h.base_m + deep * (k + 0.35) / stacked;
        const double v = 0.65 * deep / stacked;
        const double r = radius * (1.0 - 0.25 * k / stacked);
        const Vec3 off = lean * (z - h.base_m) + f.east * (random.uniform(-0.1, 0.1) * r) +
                         f.north * (random.uniform(-0.1, 0.1) * r);
        add(off, z, r, v);
        // Smaller ones bulge from its upper side, and smaller from theirs.
        for (int c = 0; c < hp.children; ++c) {
            const double angle = random.uniform(0.0, 2.0 * std::numbers::pi);
            const double up = random.uniform(0.1, 1.45);
            const double rc = r * random.uniform(0.35, 0.55);
            const double vc = std::min(0.85 * rc, v);
            const Vec3 coff = off + across(angle) * (0.85 * r * std::cos(up));
            const double cz = z + 0.85 * v * std::sin(up);
            add(coff, cz, rc, vc);
            for (int g = 0; g < hp.grandchildren; ++g) {
                const double angle2 = random.uniform(0.0, 2.0 * std::numbers::pi);
                const double up2 = random.uniform(0.1, 1.45);
                const double rg = rc * random.uniform(0.3, 0.45);
                add(coff + across(angle2) * (0.9 * rc * std::cos(up2)), cz + 0.9 * vc * std::sin(up2), rg,
                    std::min(0.85 * rg, vc));
            }
        }
    }
    h.top_m = h.base_m;
    for (const HeapBubble& b : h.bubbles) {
        h.reach_m = std::max(h.reach_m, (b.dir - dir).length() * sea_radius_m + b.r_m);
        h.top_m = std::max(h.top_m, b.z_m + b.v_m);
    }
    // The deeper ones rain in their prime.
    if (!h.bubbles.empty() && p.rain_mm_day >= rain_from_mm_day && strength >= hp.rain_depth && deep >= hp.raining_m &&
        stage >= hp.growing && stage < hp.dissolving) {
        h.rain_reach_m = hp.rain_width * radius;
        h.rain_from_m = std::max(0.0, p.ground_m - kRainUnderGroundM);
        h.snow = p.snow;
    }
    return h;
}

Heaps HeapField::near(const WeatherMap& map, const Vec3& dir, double radius_m, double sea_radius_m,
                      double weather_days, double cell_m, double ceiling_m, double rain_from_mm_day,
                      bool falling, const Systems& systems) const {
    const HeapParams& hp = params_;
    // The grids of the places around, and how their winds differ, from
    // the map's points.
    const TangentFrame f = tangent_frame(dir);
    const Vec3 at = dir * sea_radius_m;
    const WeatherPoint here = map.at(dir);
    const double around = radius_m + 2.0 * WeatherMap::kSpacingM;
    const int n = std::clamp(static_cast<int>(std::ceil(2.0 * around / WeatherMap::kSpacingM)), 2, 64);
    int lowest = hp.grids;
    int highest = -1;
    double spread = 0.0;  // of the wind (m/s)
    for (int i = 0; i <= n; ++i) {
        for (int j = 0; j <= n; ++j) {
            const WeatherPoint p = map.at(at + f.east * (around * (2.0 * i / n - 1.0)) +
                                          f.north * (around * (2.0 * j / n - 1.0)));
            spread = std::max(spread, (p.wind - here.wind).length());
            if (!is_convective(p.genus) || p.cover < CloudShape::kMinCover || p.top_m <= p.base_m) continue;
            const double g = grid_at(hp, place_grid(hp, p.top_m - p.base_m, cell_m).spacing);
            lowest = std::min(lowest, static_cast<int>(std::floor(g)));
            highest = std::max(highest, std::min(hp.grids - 1, static_cast<int>(std::floor(g)) + 1));
        }
    }
    std::vector<Heap> heaps;
    if (highest < 0) return Heaps(dir, radius_m, sea_radius_m, std::move(heaps));

    const double epoch_days = hp.epoch_hours / 24.0;
    const double mean_life = 0.5 * (hp.shortest_life + hp.longest_life);
    const double no_rain = std::numeric_limits<double>::infinity();
    for (int set = 0; set < hp.sets; ++set) {
        const double phase = static_cast<double>(set) / hp.sets;
        const double epoch = std::floor(weather_days / epoch_days - phase);
        const double start = (epoch + phase) * epoch_days;
        const double drift_s = (weather_days - (start + 0.5 * epoch_days)) * 86400.0;
        // The thermals rose around where the wind has carried the heaps from.
        const Vec3 q = (at - here.wind * drift_s).normalized() * sea_radius_m;
        const double margin = spread * std::abs(drift_s) + 500.0;
        const std::array<double, 3> qa{q.x, q.y, q.z};
        std::size_t a = 0;
        for (std::size_t k = 1; k < 3; ++k) {
            if (std::abs(qa[k]) > std::abs(qa[a])) a = k;
        }
        const std::size_t b = (a + 1) % 3, c = (a + 2) % 3;
        const double sign = qa[a] >= 0.0 ? 1.0 : -1.0;
        for (int grid = std::max(0, lowest); grid <= highest; ++grid) {
            const double spacing = spacing_of(hp, grid);
            const double reach = hp.reach_per_spacing() * spacing;
            const double extent = radius_m + reach + margin;
            const auto first = [&](double v) { return static_cast<long long>(std::floor(v / spacing)); };
            for (long long ib = first(qa[b] - extent); ib <= first(qa[b] + extent); ++ib) {
                for (long long ic = first(qa[c] - extent); ic <= first(qa[c] + extent); ++ic) {
                    const double xb = (static_cast<double>(ib) + 0.5) * spacing;
                    const double xc = (static_cast<double>(ic) + 0.5) * spacing;
                    const double db = xb - qa[b], dc = xc - qa[c];
                    if (db * db + dc * dc > (extent + spacing) * (extent + spacing)) continue;
                    const double rest = sea_radius_m * sea_radius_m - xb * xb - xc * xc;
                    if (rest <= 0.0) continue;
                    const double xa = sign * std::sqrt(rest);
                    // The cells of this row that the sea level's shell crosses.
                    for (long long ia = first(xa - 2.0 * spacing); ia <= first(xa + 2.0 * spacing); ++ia) {
                        std::array<long long, 3> cell{};
                        cell[a] = ia;
                        cell[b] = ib;
                        cell[c] = ic;
                        Random random(cell_seed(hp, seed_, grid, set, static_cast<long long>(epoch), cell));
                        const Vec3 x{(static_cast<double>(cell[0]) + random.unit()) * spacing,
                                     (static_cast<double>(cell[1]) + random.unit()) * spacing,
                                     (static_cast<double>(cell[2]) + random.unit()) * spacing};
                        const double length = x.length();
                        if (std::abs(length - sea_radius_m) >= 0.5 * spacing) continue;
                        const Vec3 born = x / length;
                        if ((born * sea_radius_m - q).length() > extent) continue;
                        const WeatherPoint p = map.at(born);
                        if (!is_convective(p.genus) || p.cover < CloudShape::kMinCover || p.top_m <= p.base_m) continue;
                        const double depth = p.top_m - p.base_m;
                        const PlaceGrid pg = place_grid(hp, depth, cell_m);
                        const double weight = grid_weight(hp, grid, pg.spacing);
                        if (weight <= 0.0) continue;
                        // As many as cover the map's share of the sky: of
                        // their systems, if they are in some.
                        const double cover = !systems ? p.cover
                                             : p.system_cover >= CloudShape::kMinCover ? p.cover / p.system_cover
                                                                                       : 0.0;
                        const double typical = hp.radius_per_depth * depth * pg.wider;
                        const double chance = weight * -std::log1p(-std::min(cover, hp.most_cover)) * spacing *
                                              spacing / (footprint_ * typical * typical * hp.sets * mean_life);
                        if (random.unit() >= chance) continue;
                        const double life = random.uniform(hp.shortest_life, hp.longest_life);
                        const double age = (weather_days - start) / epoch_days - random.uniform(0.0, 1.0 - life);
                        if (age < 0.0 || age >= life) continue;
                        const Vec3 now = (born * sea_radius_m + p.wind * drift_s).normalized();
                        const double away = (now - dir).length() * sea_radius_m;
                        if (away > radius_m + reach) continue;
                        if (systems && !systems(now, p)) continue;
                        Heap heap = make(p, now, sea_radius_m, age / life, random.bits(), pg.wider, cell_m, ceiling_m,
                                         falling ? rain_from_mm_day : no_rain);
                        if (heap.bubbles.empty() || away > radius_m + heap.reach_m) continue;
                        heaps.push_back(std::move(heap));
                    }
                }
            }
        }
    }
    return Heaps(dir, radius_m, sea_radius_m, std::move(heaps));
}

}  // namespace sphorex::viewer
