#include "sphorex/terrain/deep_relief.hpp"
#include "../detail.hpp"
#include "triangle_parts.hpp"

#include "sphorex/deep_view.hpp"
#include "sphorex/grid.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace sphorex::terrain {

namespace {

constexpr detail::Require require{"DeepRelief"};

/// The detail's bounds start from the middles of a chunk's triangles this
/// many depths finer (16 of them).
constexpr int kDetailSampleDepth = 4;
/// And the ground of the valleys, steeper, at those of more parts.
constexpr int kValleySampleDepth = 6;

/// As in tectonics.cpp: fbm() rarely exceeds ±0.6 on the sphere, and the
/// plates scale it by this to a peak of about ±1.
constexpr double kFbmToUnit = 1.0 / 0.6;

using detail::fine_triple;

/// The regions, by their field (about −1 … 1): all plain under the first,
/// hills between the second and the third, all massif over the last.
constexpr double kPlainsUnder = -0.6;
constexpr double kHillsFrom = 0.0;
constexpr double kHillsTo = 0.1;
constexpr double kMassifsOver = 0.5;
constexpr int kRegionOctaves = 4;

/// How much of the short waves of the hills' detail is left over the valleys.
constexpr double kShortOfHills = 0.5;

/// In the mountains, an octave of noise n is partly this: crests along its
/// zeros, rounded hollows where it is largest. Within [kRidgeLow, kRidgeHigh].
constexpr double kRidgeTop = 0.5;
constexpr double kRidgeSlope = 1.5;
constexpr double kRidgeHigh = kRidgeTop;
constexpr double kRidgeLow = kRidgeTop - kRidgeSlope * kNoiseBound;

/// An octave of noise n with a share w of it ridged.
double ridged(double n, double w) { return n + w * (kRidgeTop - kRidgeSlope * std::abs(n) - n); }

/// The bounds of ridged(n, w) for n in [n_low, n_high] and w in [w_low,
/// w_high]: linear in w, and in n concave, highest at an end or at 0.
std::pair<double, double> ridged_bounds(double n_low, double n_high, double w_low, double w_high) {
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const double w : {w_low, w_high}) {
        for (const double n : {n_low, n_high}) {
            low = std::min(low, ridged(n, w));
            high = std::max(high, ridged(n, w));
        }
        if (n_low < 0.0 && n_high > 0.0) high = std::max(high, ridged(0.0, w));
    }
    return {low, high};
}

/// The offset of octave k, so the octaves are not alike at the origin (as
/// fbm()'s).
Vec3 octave_shift(int k) {
    const double shift = 17.31 * static_cast<double>(k);
    return {shift, -shift, 0.5 * shift};
}

/// octave_shift() of every octave the detail may have.
const std::array<Vec3, NoiseCells::kLanes>& octave_shifts() {
    static const std::array<Vec3, NoiseCells::kLanes> shifts = [] {
        std::array<Vec3, NoiseCells::kLanes> out;
        for (std::size_t k = 0; k < out.size(); ++k) out[k] = octave_shift(static_cast<int>(k));
        return out;
    }();
    return shifts;
}

/// What the plates' relief may reach (km), from their parameters: the base
/// levels and their undulation, the features of the boundaries at their
/// largest scale, the volcanoes of the hotspots, and the roughness.
std::pair<double, double> plate_bounds_km(const TectonicParams& p) {
    const ReliefParams& r = p.relief;
    const double unit = kFbmToUnit * kNoiseBound;  // the most a scaled fbm() reaches
    const double base_high = std::max(r.continental_elevation_km + r.continental_variation_km * unit,
                                      r.oceanic_elevation_km + r.oceanic_variation_km * unit);
    const double base_low = std::min(r.continental_elevation_km - r.continental_variation_km * unit,
                                     r.oceanic_elevation_km - r.oceanic_variation_km * unit);
    // The scale of a feature: up to 1 for the speed, times the variability.
    const double scale = 1.0 + 2.0 * p.feature_variability * kNoiseBound;
    const double up = std::max({r.collision_height_km, r.volcanic_arc_height_km, r.island_arc_height_km,
                                r.ridge_height_km, r.rift_shoulder_height_km, r.transform_height_km});
    const double down = std::max(r.trench_depth_km, r.rift_depth_km);
    const double rough = p.roughness_km * unit;
    // A volcano raises the ground to its top at most.
    const double volcano = p.hotspots.count > 0 ? r.oceanic_elevation_km + p.hotspots.height_km : base_high;
    return {base_low - down * scale - rough, std::max(base_high + up * scale, volcano) + rough};
}

}  // namespace

DeepRelief::VertexKey DeepRelief::VertexKey::of(const Vec3& v) noexcept {
    return {std::bit_cast<std::uint64_t>(v.x), std::bit_cast<std::uint64_t>(v.y), std::bit_cast<std::uint64_t>(v.z)};
}

std::size_t DeepRelief::VertexHash::operator()(const VertexKey& k) const noexcept {
    return static_cast<std::size_t>(mix64(k.x ^ mix64(k.y ^ mix64(k.z))));
}

DeepRelief::DeepRelief(const DeepTerrainParams& params, double finest_m, std::shared_ptr<const DeepValleys> valleys)
    : params_(params),
      finest_m_(finest_m),
      tectonics_(params.tectonics),
      noise_(derive_seed(params.tectonics.seed, 101)),
      regions_(derive_seed(params.tectonics.seed, 121)),
      valleys_(std::move(valleys)),
      sea_radius_(params.tectonics.planet_radius_km * 1000.0) {
    require(params.tectonic_spacing_km > 0.0, "tectonic_spacing_km must be > 0");
    require(params.detail_wavelength_m > 0.0, "detail_wavelength_m must be > 0");
    require(params.detail_amplitude_m >= 0.0, "detail_amplitude_m must be >= 0");
    require(params.detail_gain >= 0.0 && params.detail_gain < 1.0, "detail_gain must be in [0, 1)");
    const DeepMountainParams& mountains = params.mountains;
    require(mountains.uplift_km > 0.0 && std::isfinite(mountains.uplift_km), "mountains.uplift_km must be > 0");
    require(mountains.amplitude >= 0.0 && std::isfinite(mountains.amplitude), "mountains.amplitude must be >= 0");
    require(mountains.ridges >= 0.0 && mountains.ridges <= 1.0, "mountains.ridges must be in [0, 1]");
    require(mountains.gain >= 0.0 && mountains.gain < 1.0, "mountains.gain must be in [0, 1)");
    require(mountains.fine_wavelength_m > 0.0 && std::isfinite(mountains.fine_wavelength_m),
            "mountains.fine_wavelength_m must be > 0");
    require(mountains.fine_gain >= 0.0 && mountains.fine_gain < 1.0, "mountains.fine_gain must be in [0, 1)");
    const DeepRegionParams& regions = params.regions;
    require(regions.wavelength_km > 0.0 && std::isfinite(regions.wavelength_km), "regions.wavelength_km must be > 0");
    require(regions.plains > 0.0 && regions.plains <= 1.0, "regions.plains must be in (0, 1]");
    require(regions.massifs >= 0.0 && regions.massifs <= 1.0, "regions.massifs must be in [0, 1]");
    // The coarsest triangles no wider than the spacing.
    tectonic_depth_ = 0;
    while (tectonic_depth_ < kMaxDeepDepth &&
           params.tectonics.planet_radius_km * mean_edge_angle(tectonic_depth_) > params.tectonic_spacing_km) {
        ++tectonic_depth_;
    }
    while (lie_depth_ < kMaxDeepDepth && sea_radius_ * mean_edge_angle(lie_depth_) > kLieEdgeM) ++lie_depth_;
    while (lie_level_ < kMaxChunkLevel && thickness(lie_level_) < 0.5 * kLieEdgeM) ++lie_level_;
    require(std::isfinite(params.sea_level_m), "sea_level_m must be finite");
    require(params.lowest_relief_m < params.highest_relief_m, "lowest_relief_m must be under highest_relief_m");
    const auto [low, high] = plate_bounds_km(params.tectonics);
    const auto relief = [&](double km) {
        return std::clamp(km * 1000.0, params.lowest_relief_m, params.highest_relief_m) - params.sea_level_m;
    };
    tectonic_range_ = {relief(low), relief(high)};
    // The first octave of the detail shorter than the mountains' fine wavelength.
    while (fine_octave_ < 2048 && !(std::ldexp(params.detail_wavelength_m, -fine_octave_) < mountains.fine_wavelength_m)) {
        ++fine_octave_;
    }
    if (valleys_) {
        require(std::abs(valleys_->sea_radius() - sea_radius_) <= 1e-9 * sea_radius_,
                "the valleys must be of a planet of this radius");
        while (short_from_ < static_cast<int>(NoiseCells::kLanes) &&
               std::ldexp(params.detail_wavelength_m, -short_from_) >= valleys_->long_wave_m()) {
            ++short_from_;
        }
    }
}

int DeepRelief::detail_octaves(int level) const {
    if (level < 0 || level > kMaxChunkLevel) {
        throw std::invalid_argument("DeepRelief: level out of range [0, " + std::to_string(kMaxChunkLevel) + "]");
    }
    const double longest = params_.detail_wavelength_m / (2.0 * finest_m_ * std::ldexp(1.0, level));
    if (!(longest >= 1.0) || params_.detail_amplitude_m == 0.0) return 0;
    return std::min(64, static_cast<int>(std::floor(std::log2(longest))) + 1);
}

DeepRelief::PlateValue DeepRelief::plate_value(const Vec3& v, VertexValues& values) const {
    const VertexKey key = VertexKey::of(v);
    const auto found = values.find(key);
    if (found != values.end()) return found->second;
    const TerrainSample sample = tectonics_.sample(v);
    PlateValue value;
    value.relief = std::clamp(sample.elevation_km * 1000.0, params_.lowest_relief_m, params_.highest_relief_m) -
                   params_.sea_level_m;
    value.mountain = detail::smoothstep(0.0, params_.mountains.uplift_km, sample.uplift_km);
    const DeepRegionParams& r = params_.regions;
    const double region =
        kFbmToUnit * regions_.fbm(v * (params_.tectonics.planet_radius_km / r.wavelength_km), kRegionOctaves);
    // From a mountain to a massif: what is not yet mountain, partly so.
    value.mountain += (1.0 - value.mountain) * r.massifs * detail::smoothstep(kHillsTo, kMassifsOver, region);
    value.height = std::pow(r.plains, 1.0 - detail::smoothstep(kPlainsUnder, kHillsFrom, region));
    values.emplace(key, value);
    return value;
}

DeepRelief::PlateValue DeepRelief::interpolate(const SphericalTri& t, const std::array<PlateValue, 3>& at,
                                               const Vec3& dir) {
    // The weights of the triangle's plane (SurfaceMesh::vertex_weights()).
    const double wa = std::max(0.0, dot(dir, cross(t.b, t.c)));
    const double wb = std::max(0.0, dot(dir, cross(t.c, t.a)));
    const double wc = std::max(0.0, dot(dir, cross(t.a, t.b)));
    const double sum = wa + wb + wc;
    if (!(sum > 0.0)) return at[0];
    return {(wa * at[0].relief + wb * at[1].relief + wc * at[2].relief) / sum,
            (wa * at[0].mountain + wb * at[1].mountain + wc * at[2].mountain) / sum,
            (wa * at[0].height + wb * at[1].height + wc * at[2].height) / sum};
}

DeepRelief::PlateValue DeepRelief::interpolate(const SphericalTri& t, const Vec3& dir, VertexValues& values) const {
    return interpolate(t, {plate_value(t.a, values), plate_value(t.b, values), plate_value(t.c, values)}, dir);
}

SphericalTri DeepRelief::tectonic_triangle(SphericalTri tri, int depth, const Vec3& dir) const {
    return triangle_holding(tri, depth, tectonic_depth_, dir);
}

SphericalTri DeepRelief::triangle_holding(SphericalTri tri, int depth, int to, const Vec3& dir) {
    for (int d = depth; d < to; ++d) {
        // As DeepBall::locate(): child 0 is on b's side of the plane through m and a.
        const auto [c0, c1] = tri.bisect();
        tri = fine_triple(c0.a, tri.a, dir) >= 0.0 ? c0 : c1;
    }
    return tri;
}

double DeepRelief::gain_to(int k, double mountain) const {
    const DeepMountainParams& m = params_.mountains;
    const double gain = k >= fine_octave_ ? m.fine_gain : m.gain;
    return params_.detail_gain + mountain * (gain - params_.detail_gain);
}

double DeepRelief::detail_scale(double mountain, double height) const {
    return height * (1.0 - mountain) + mountain * params_.mountains.amplitude;
}

DeepRelief::Detail DeepRelief::detail(const Vec3& dir, int octaves, const PlateValue& plates,
                                      DetailCells* cells) const {
    // The noise of all the octaves at once (NoiseCells::kLanes of them at
    // most: detail_octaves()), then their sum.
    std::array<double, NoiseCells::kLanes> noise;
    const auto count = static_cast<std::size_t>(octaves);
    noise_.octaves(dir, sea_radius_ / params_.detail_wavelength_m, 2.0, std::span(octave_shifts().data(), count),
                   noise, cells != nullptr ? &cells->noise : nullptr);
    double sum = 0.0;
    double longer = 0.0;
    double amplitude = params_.detail_amplitude_m;
    // Out of the mountains (mountain 0) ridged() is the noise and the gain
    // detail_gain, to the bit.
    const double mountain = plates.mountain;
    const double ridges = mountain * params_.mountains.ridges;
    for (int k = 0; k < octaves; ++k) {
        sum += amplitude * ridged(noise[static_cast<std::size_t>(k)], ridges);
        amplitude *= gain_to(k + 1, mountain);
        if (k + 1 == short_from_) longer = sum;
    }
    const double scale = detail_scale(mountain, plates.height);
    return {sum * scale, octaves > short_from_ ? (sum - longer) * scale : 0.0};
}

void DeepRelief::long_waves(std::span<const Vec3> dirs, double shortest_m, std::span<double> out) const {
    require(out.size() == dirs.size(), "long_waves: as many elevations as directions");
    int octaves = 0;
    while (octaves < detail_octaves(0) && std::ldexp(params_.detail_wavelength_m, -octaves) >= shortest_m) ++octaves;
    VertexValues values;
    DetailCells cells;
    // The triangle of the plates of the last direction may be the next one's.
    std::optional<SphericalTri> last;
    std::array<PlateValue, 3> at{};
    for (std::size_t i = 0; i < dirs.size(); ++i) {
        const Vec3& dir = dirs[i];
        if (!last || fine_triple(last->a, last->b, dir) <= 0.0 || fine_triple(last->b, last->c, dir) <= 0.0 ||
            fine_triple(last->c, last->a, dir) <= 0.0) {
            const int base = octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir);
            last = tectonic_triangle(base_triangle(base), 0, dir);
            at = {plate_value(last->a, values), plate_value(last->b, values), plate_value(last->c, values)};
        }
        const PlateValue plates = interpolate(*last, at, dir);
        out[i] = plates.relief + detail(dir, octaves, plates, &cells).all;
    }
}

double DeepRelief::short_share(double mountain) const {
    return kShortOfHills + mountain * (valleys_->params().rough - kShortOfHills);
}

double DeepRelief::elevation(const Vec3& dir, const PlateValue& plates, int level, int octaves,
                             DetailCells* cells) const {
    const Detail waves = detail(dir, octaves, plates, cells);
    const double plain = plates.relief + waves.all;
    if (!valleys_) return plain;
    const DeepValleys::Place place = valleys_->at(dir);
    if (place.share == 0.0) return plain;
    std::array<double, DeepValleys::kGullies> gullies{};
    const auto count = static_cast<std::size_t>(valleys_->gullies_over(2.0 * thickness(level)));
    valleys_->gullies(dir, place, std::span(gullies.data(), count), cells != nullptr ? &cells->gullies : nullptr);
    double ground = place.height_m + short_share(plates.mountain) * waves.shorter;
    for (std::size_t k = 0; k < count; ++k) ground += gullies[k];
    return place.share == 1.0 ? ground : plain + place.share * (ground - plain);
}

DeepRelief::PlateValue DeepRelief::plates_at(const Vec3& dir, VertexValues& values) const {
    return interpolate(tectonic_triangle(dir), dir, values);
}

SphericalTri DeepRelief::tectonic_triangle(const Vec3& dir) const {
    const int base = octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir);
    return tectonic_triangle(base_triangle(base), 0, dir);
}

double DeepRelief::elevation(const Vec3& dir, int level) const {
    VertexValues values;
    return elevation(dir, plates_at(dir, values), level, detail_octaves(level), nullptr);
}

double DeepRelief::lie_ground(const Vec3& v, LieValues& values) const {
    const auto [at, fresh] = values.ground_m.try_emplace(VertexKey::of(v), 0.0);
    if (fresh) {
        at->second = elevation(v, plates_at(v, values.plates), lie_level_, detail_octaves(lie_level_), &values.cells);
    }
    return at->second;
}

double DeepRelief::lie_around(const Vec3& v, LieValues& values) const {
    const auto [at, fresh] = values.around_m.try_emplace(VertexKey::of(v), 0.0);
    if (!fresh) return at->second;
    const int octaves = detail_octaves(lie_level_);
    const Vec3 east = cross(std::abs(v.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, v).normalized();
    const Vec3 north = cross(v, east);
    constexpr int kAround = 6;
    double sum = 0.0;
    for (int i = 0; i < kAround; ++i) {
        const double a = 2.0 * std::numbers::pi * i / kAround;
        const Vec3 dir =
            (v + (east * std::cos(a) + north * std::sin(a)) * (kLieAroundM / sea_radius_)).normalized();
        sum += elevation(dir, plates_at(dir, values.plates), lie_level_, octaves, &values.cells);
    }
    return at->second = sum / kAround;
}

CoverLie DeepRelief::lie(const Vec3& dir, LieValues& values) const {
    const int base = octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir);
    // 4 times as wide: 4 bisections fewer.
    const int wide_depth = std::max(0, lie_depth_ - 4);
    // Well within the last ones they are the same; else walked to.
    const auto within = [&](const std::optional<SphericalTri>& last) {
        if (!last) return false;
        const double margin = 1e-9 * (last->b - last->c).length_squared();
        return fine_triple(last->b, last->c, dir) > margin && fine_triple(last->c, last->a, dir) > margin &&
               fine_triple(last->a, last->b, dir) > margin;
    };
    if (!within(values.fine)) {
        if (!within(values.wide)) values.wide = triangle_holding(base_triangle(base), 0, wide_depth, dir);
        values.fine = triangle_holding(*values.wide, wide_depth, lie_depth_, dir);
    }
    const SphericalTri& wide = *values.wide;
    const SphericalTri& t = *values.fine;
    // The weights of b and c of a triangle's plane.
    const auto weights = [&](const SphericalTri& tri) {
        const Vec3 ab = tri.b - tri.a, ac = tri.c - tri.a, to = dir - tri.a;
        const Vec3 across = cross(ab, ac);
        const double twice = across.length_squared();
        const double b = std::clamp(dot(cross(to, ac), across) / twice, 0.0, 1.0);
        return std::pair{b, std::clamp(dot(cross(ab, to), across) / twice, 0.0, 1.0 - b)};
    };
    const auto [b, c] = weights(t);
    const auto [wide_b, wide_c] = weights(wide);
    const double at_a = lie_ground(t.a, values);
    const double to_b = lie_ground(t.b, values) - at_a, to_c = lie_ground(t.c, values) - at_a;
    const double around = (1.0 - wide_b - wide_c) * lie_around(wide.a, values) + wide_b * lie_around(wide.b, values) +
                          wide_c * lie_around(wide.c, values);
    // The slope of the plane through the ground at its corners.
    const Vec3 ab = t.b - t.a, ac = t.c - t.a;
    const Vec3 across = cross(ab, ac);
    return {at_a + b * to_b + c * to_c - around, (cross(ac, across) * to_b + cross(across, ab) * to_c) *
                                                     (1.0 / (across.length_squared() * sea_radius_))};
}

std::pair<double, double> DeepRelief::range(const ChunkBounds& b) const {
    const int t = b.key.triangle_depth();
    VertexValues values;

    // The plates' part, how much of a mountain the chunk may be and how high
    // its detail out of them: linear within each triangle of tectonic_depth().
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    double mountain_low = 1.0;
    double mountain_high = 0.0;
    double height_low = 1.0;
    double height_high = 0.0;
    const auto take = [&](const PlateValue& v) {
        low = std::min(low, v.relief);
        high = std::max(high, v.relief);
        mountain_low = std::min(mountain_low, v.mountain);
        mountain_high = std::max(mountain_high, v.mountain);
        height_low = std::min(height_low, v.height);
        height_high = std::max(height_high, v.height);
    };
    if (t >= tectonic_depth_) {
        const SphericalTri outer = path_triangle(b.key.base, tectonic_depth_, b.key.path >> (t - tectonic_depth_));
        for (const Vec3& corner : {b.tri.a, b.tri.b, b.tri.c}) take(interpolate(outer, corner, values));
    } else if (tectonic_depth_ - t <= 6) {
        for (const SphericalTri& inner : subdivide(b.tri, tectonic_depth_ - t)) {
            for (const Vec3& v : {inner.a, inner.b, inner.c}) take(plate_value(v, values));
        }
    } else {
        std::tie(low, high) = tectonic_range_;
        mountain_low = 0.0;
        mountain_high = 1.0;
        height_low = params_.regions.plains;
        height_high = 1.0;
    }

    double short_low = 0.0;  // of the detail's short waves
    double short_high = 0.0;

    // The detail: each octave between its values at the middles of the
    // chunk's triangles kDetailSampleDepth finer, as far as its slope takes
    // it from the nearest of them, and never past its bound. Where the
    // chunk may be in the mountains, the ridges of those bounds over the
    // shares of mountain it may have. Then their scale.
    const Middles middles = middles_of(b.tri, kDetailSampleDepth);
    double amplitude = params_.detail_amplitude_m;
    double frequency = sea_radius_ / params_.detail_wavelength_m;
    const int octaves = detail_octaves(b.key.level);
    const bool mountains = mountain_high > 0.0 && octaves > 0;
    double detail_low = 0.0;
    double detail_high = 0.0;
    double long_low = 0.0;  // of the octaves before short_from_
    double long_high = 0.0;
    // In the mountains, the amplitude of each octave within the products of
    // the least and the most gains (linear in the share of mountain) of the
    // octaves before it over the chunk's shares.
    double least_amplitude = amplitude;
    double most_amplitude = amplitude;
    // The middles at each octave, and the noise there.
    std::vector<Vec3> points(middles.points.size());
    std::vector<double> noise(middles.points.size());
    for (int k = 0; k < octaves; ++k) {
        double least = std::numeric_limits<double>::infinity();
        double most = -least;
        for (std::size_t i = 0; i < middles.points.size(); ++i) points[i] = middles.points[i] * frequency + octave_shift(k);
        noise_(points, noise);
        if (!mountains) {
            for (const double n : noise) {
                const double value = amplitude * n;
                least = std::min(least, value);
                most = std::max(most, value);
            }
            const double change = amplitude * std::min(2.0 * kNoiseBound, kNoiseSlope * middles.reach * frequency);
            detail_low += std::max(least - change, -amplitude * kNoiseBound);
            detail_high += std::min(most + change, amplitude * kNoiseBound);
        } else {
            for (const double n : noise) {
                least = std::min(least, n);
                most = std::max(most, n);
            }
            const double change = std::min(2.0 * kNoiseBound, kNoiseSlope * middles.reach * frequency);
            const auto [r_low, r_high] =
                ridged_bounds(std::max(least - change, -kNoiseBound), std::min(most + change, kNoiseBound),
                              mountain_low * params_.mountains.ridges, mountain_high * params_.mountains.ridges);
            detail_low += std::min(least_amplitude * r_low, most_amplitude * r_low);
            detail_high += std::max(least_amplitude * r_high, most_amplitude * r_high);
            const double gain_a = gain_to(k + 1, mountain_low);
            const double gain_b = gain_to(k + 1, mountain_high);
            least_amplitude *= std::min(gain_a, gain_b);
            most_amplitude *= std::max(gain_a, gain_b);
        }
        amplitude *= params_.detail_gain;
        frequency *= 2.0;
        if (k + 1 == short_from_) {
            long_low = detail_low;
            long_high = detail_high;
        }
    }
    if (octaves > 0) {
        // Scaled by detail_scale(), at least 0 and linear in each of its
        // values, over the chunk's; with a margin for the roundings of the
        // sums.
        double scaled_low = std::numeric_limits<double>::infinity();
        double scaled_high = -scaled_low;
        double most_scale = 0.0;
        for (const double m : {mountain_low, mountain_high}) {
            for (const double h : {height_low, height_high}) {
                const double scale = detail_scale(m, h);
                most_scale = std::max(most_scale, scale);
                scaled_low = std::min({scaled_low, scale * detail_low, scale * detail_high});
                scaled_high = std::max({scaled_high, scale * detail_low, scale * detail_high});
            }
        }
        const double margin = 1e-9 * (std::abs(scaled_low) + std::abs(scaled_high)) + 1e-9;
        low += scaled_low - margin;
        high += scaled_high + margin;
        if (octaves > short_from_) {
            // The short waves alone: what the octaves after the long ones
            // added (each bound of the noise is on its side of 0 or not).
            short_low = std::min(0.0, detail_low - long_low) * most_scale - margin;
            short_high = std::max(0.0, detail_high - long_high) * most_scale + margin;
        }
    }
    if (valleys_) valleys_range(b, {short_low, short_high}, {mountain_low, mountain_high}, low, high);
    return {low, high};
}

void DeepRelief::valleys_range(const ChunkBounds& b, std::pair<double, double> shorter,
                               std::pair<double, double> mountain, double& low, double& high) const {
    const auto [centre, angle] = cone_of(b.tri);
    const DeepValleys::Range nodes = valleys_->range(centre, angle);
    if (DeepValleys::share_at(nodes.high) == 0.0) return;  // none here
    // The valleys and their gullies between their values at the middles of
    // the chunk's parts, as far as their slopes take them from the nearest of
    // them, and never past their bounds. Where the slopes take them past
    // their bounds anyway, no middles are needed.
    double deepest = 0.0;  // the gullies, wherever they are
    double highest = 0.0;
    const int count = valleys_->gullies_over(2.0 * thickness(b.key.level));
    for (int k = 0; k < count; ++k) {
        const auto [down, up] = valleys_->gully_bounds(k);
        deepest += down;
        highest += up;
    }
    double cut_low = nodes.low + deepest;
    double cut_high = nodes.high + highest;
    const double margin = 1e-6;
    const double slope = nodes.slope + valleys_->gullies_slope();
    if (slope * angle * sea_radius_ < cut_high - cut_low) {
        const Middles middles = middles_of(b.tri, kValleySampleDepth);
        double least = std::numeric_limits<double>::infinity();
        double most = -least;
        DeepValleys::Cells cells;
        for (const Vec3& p : middles.points) {
            const DeepValleys::Place place = valleys_->at(p);
            std::array<double, DeepValleys::kGullies> gullies{};
            valleys_->gullies(p, place, std::span(gullies.data(), static_cast<std::size_t>(count)), &cells);
            const double value = std::accumulate(gullies.begin(), gullies.end(), place.height_m);
            least = std::min(least, value);
            most = std::max(most, value);
        }
        const double change = slope * middles.reach * sea_radius_ + margin;
        cut_low = std::max(cut_low, least - change);
        cut_high = std::min(cut_high, most + change);
    }
    const double most_short = std::max(short_share(mountain.first), short_share(mountain.second));
    cut_low += most_short * shorter.first - margin;
    cut_high += most_short * shorter.second + margin;
    if (DeepValleys::share_at(nodes.low) == 1.0) {
        low = cut_low;
        high = cut_high;
    } else {
        // Between the ground with valleys and the one without.
        low = std::min(low, cut_low);
        high = std::max(high, cut_high);
    }
}

}  // namespace sphorex::terrain
