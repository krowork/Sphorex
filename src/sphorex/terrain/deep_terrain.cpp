#include "sphorex/terrain/deep_terrain.hpp"
#include "../detail.hpp"

#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace sphorex::terrain {

namespace {

constexpr detail::Require require{"DeepTerrain"};

/// The detail's bounds start from the middles of a chunk's triangles this
/// many depths finer (16 of them).
constexpr int kDetailSampleDepth = 4;
/// And the ground of the valleys, steeper, at those of more parts.
constexpr int kValleySampleDepth = 6;

/// The ground across a chunk's edges, as far as a piece reaches, may be this
/// much higher than any of its own (m).
constexpr double kAcrossM = 30.0;
/// The crowns of the canopy are at most this many cells high.
constexpr int kMostCrownCells = 3;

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
/// largest scale, and the roughness.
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
    return {base_low - down * scale - rough, base_high + up * scale + rough};
}

}  // namespace

DeepTerrainParams deep_terrain_params(const TectonicParams& tectonics, const ColumnPlanet& planet) {
    DeepTerrainParams params;
    params.tectonics = tectonics;
    params.sea_level_m = planet.sea_level_km() * 1000.0;
    const ColumnTerrainParams& columns = planet.terrain().params();
    if (!columns.fit_elevation_range) {
        params.lowest_relief_m = columns.min_elevation_km * 1000.0;
        params.highest_relief_m = columns.max_elevation_km * 1000.0;
    }
    return params;
}

const char* to_string(DeepMaterial material) {
    switch (material) {
        case DeepMaterial::Air: return "air";
        case DeepMaterial::Water: return "water";
        case DeepMaterial::Rock: return "rock";
        case DeepMaterial::Soil: return "soil";
        case DeepMaterial::Sand: return "sand";
        case DeepMaterial::Grass: return "grass";
        case DeepMaterial::DryGrass: return "dry grass";
        case DeepMaterial::Forest: return "forest floor";
        case DeepMaterial::Jungle: return "jungle floor";
        case DeepMaterial::Taiga: return "taiga floor";
        case DeepMaterial::Tundra: return "tundra";
        case DeepMaterial::Snow: return "snow";
        case DeepMaterial::Ice: return "ice";
        case DeepMaterial::Silt: return "silt";
        case DeepMaterial::Bark: return "bark";
        case DeepMaterial::PaleBark: return "pale bark";
        case DeepMaterial::Leaves: return "leaves";
        case DeepMaterial::JungleLeaves: return "jungle leaves";
        case DeepMaterial::DryLeaves: return "dry leaves";
        case DeepMaterial::Needles: return "needles";
        case DeepMaterial::Shrub: return "shrub";
        case DeepMaterial::Cactus: return "cactus";
        case DeepMaterial::Moss: return "moss";
        case DeepMaterial::Sandstone: return "sandstone";
        case DeepMaterial::Clay: return "clay";
        case DeepMaterial::GiantLeaves: return "giant tree leaves";
        case DeepMaterial::PalmLeaves: return "palm leaves";
        case DeepMaterial::BirchLeaves: return "birch leaves";
        case DeepMaterial::BaobabLeaves: return "baobab leaves";
        case DeepMaterial::BushLeaves: return "bush leaves";
        case DeepMaterial::BanyanLeaves: return "banyan leaves";
        case DeepMaterial::Blossom: return "blossom";
        case DeepMaterial::CecropiaLeaves: return "cecropia leaves";
        case DeepMaterial::FernFronds: return "fern fronds";
        case DeepMaterial::BeechLeaves: return "beech leaves";
        case DeepMaterial::PoplarLeaves: return "poplar leaves";
        case DeepMaterial::PineNeedles: return "pine needles";
        case DeepMaterial::LarchNeedles: return "larch needles";
        case DeepMaterial::OliveLeaves: return "olive leaves";
        case DeepMaterial::WillowLeaves: return "willow leaves";
        case DeepMaterial::MangroveLeaves: return "mangrove leaves";
        case DeepMaterial::MountainPineNeedles: return "mountain pine needles";
    }
    return "unknown";
}

ContentKinds deep_material_kinds() noexcept {
    ContentKinds kinds;
    kinds.fill(ContentKind::Opaque);
    kinds[static_cast<std::uint8_t>(DeepMaterial::Air)] = ContentKind::Empty;
    kinds[static_cast<std::uint8_t>(DeepMaterial::Water)] = ContentKind::Translucent;
    return kinds;
}

std::size_t DeepTerrain::VertexHash::operator()(const VertexKey& k) const noexcept {
    return static_cast<std::size_t>(mix64(k.x ^ mix64(k.y ^ mix64(k.z))));
}

DeepTerrain::DeepTerrain(DeepBall ball, const DeepTerrainParams& params, std::shared_ptr<const DeepSurface> surface,
                         std::shared_ptr<const DeepWaters> waters, std::shared_ptr<const DeepCover> cover,
                         std::shared_ptr<const DeepValleys> valleys)
    : ball_(std::move(ball)),
      params_(params),
      tectonics_(params.tectonics),
      noise_(derive_seed(params.tectonics.seed, 101)),
      cave_x_(derive_seed(params.tectonics.seed, 111)),
      cave_y_(derive_seed(params.tectonics.seed, 112)),
      cave_z_(derive_seed(params.tectonics.seed, 113)),
      cave_regions_(derive_seed(params.tectonics.seed, 114)),
      regions_(derive_seed(params.tectonics.seed, 121)),
      surface_(std::move(surface)),
      waters_(std::move(waters)),
      cover_(std::move(cover)),
      valleys_(std::move(valleys)),
      max_under_(surface_ ? surface_->max_under_m() : 0.0) {
    require(max_under_ >= 0.0, "the surface's max_under_m must not be negative");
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
    planet_radius_ = params.tectonics.planet_radius_km * 1000.0;
    sea_radius_ = planet_radius_;
    require(ball_.radius() > sea_radius_, "the ball must reach over the sea level");
    if (waters_) {
        for (const LakeArea& lake : waters_->lakes()) {
            const double level = planet_radius_ + lake.level_m;  // as ground_of()
            if (level > sea_radius_ && level < ball_.radius()) lake_levels_.push_back(level);
        }
        std::ranges::sort(lake_levels_);
    }
    // The chunks' layers at the sea level are counted from the first shell
    // of its band.
    if (const std::optional<std::uint32_t> shell = ball_.shell_of(sea_radius_)) {
        layers_from_m_ = ball_.boundary(ball_.band(ball_.shell_depth(*shell)).first) - planet_radius_;
    }
    if (cover_) {
        while (piece_level_ < kMaxChunkLevel && thickness(piece_level_ + 1) <= DeepCover::kPiecesM) ++piece_level_;
        while (canopy_level_ < kMaxChunkLevel && thickness(canopy_level_ + 1) <= DeepCover::kCanopyM) ++canopy_level_;
    }
    // The coarsest triangles no wider than the spacing.
    tectonic_depth_ = 0;
    while (tectonic_depth_ < kMaxDeepDepth &&
           params.tectonics.planet_radius_km * mean_edge_angle(tectonic_depth_) > params.tectonic_spacing_km) {
        ++tectonic_depth_;
    }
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
    const DeepCaveParams& c = params.caves;
    require(c.depth_m >= 0.0 && std::isfinite(c.depth_m), "caves.depth_m must be >= 0");
    if (c.depth_m > 0.0) {
        require(c.wavelength_m > 0.0 && c.region_wavelength_m > 0.0 && c.entrance_wavelength_m > 0.0,
                "the caves' wavelengths must be > 0");
        require(c.radius >= 0.0 && c.chambers >= 0.0 && c.roof_m >= 0.0, "the caves' sizes must be >= 0");
        while (cave_level_ < kMaxChunkLevel && thickness(cave_level_ + 1) <= kCaveCellM) ++cave_level_;
    }
}

int DeepTerrain::detail_octaves(int level) const {
    if (level < 0 || level > kMaxChunkLevel) {
        throw std::invalid_argument("DeepTerrain: level out of range [0, " + std::to_string(kMaxChunkLevel) + "]");
    }
    const double longest = params_.detail_wavelength_m / (2.0 * ball_.shell_thickness() * std::ldexp(1.0, level));
    if (!(longest >= 1.0) || params_.detail_amplitude_m == 0.0) return 0;
    return std::min(64, static_cast<int>(std::floor(std::log2(longest))) + 1);
}

DeepTerrain::PlateValue DeepTerrain::plate_value(const Vec3& v, VertexValues& values) const {
    const VertexKey key{std::bit_cast<std::uint64_t>(v.x), std::bit_cast<std::uint64_t>(v.y),
                        std::bit_cast<std::uint64_t>(v.z)};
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

DeepTerrain::PlateValue DeepTerrain::interpolate(const SphericalTri& t, const std::array<PlateValue, 3>& at,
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

DeepTerrain::PlateValue DeepTerrain::interpolate(const SphericalTri& t, const Vec3& dir, VertexValues& values) const {
    return interpolate(t, {plate_value(t.a, values), plate_value(t.b, values), plate_value(t.c, values)}, dir);
}

SphericalTri DeepTerrain::tectonic_triangle(SphericalTri tri, int depth, const Vec3& dir) const {
    for (int d = depth; d < tectonic_depth_; ++d) {
        // As DeepBall::locate(): child 0 is on b's side of the plane through m and a.
        const auto [c0, c1] = tri.bisect();
        tri = fine_triple(c0.a, tri.a, dir) >= 0.0 ? c0 : c1;
    }
    return tri;
}

double DeepTerrain::gain_to(int k, double mountain) const {
    const DeepMountainParams& m = params_.mountains;
    const double gain = k >= fine_octave_ ? m.fine_gain : m.gain;
    return params_.detail_gain + mountain * (gain - params_.detail_gain);
}

double DeepTerrain::detail_scale(double mountain, double height) const {
    return height * (1.0 - mountain) + mountain * params_.mountains.amplitude;
}

DeepTerrain::Detail DeepTerrain::detail(const Vec3& dir, int octaves, const PlateValue& plates,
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

void DeepTerrain::long_waves(std::span<const Vec3> dirs, double shortest_m, std::span<double> out) const {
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

double DeepTerrain::short_share(double mountain) const {
    return kShortOfHills + mountain * (valleys_->params().rough - kShortOfHills);
}

double DeepTerrain::dry_ground(const Vec3& dir, const PlateValue& plates, int level, int octaves,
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

DeepTerrain::Middles DeepTerrain::middles_of(const SphericalTri& tri, int depth) {
    Middles out;
    const std::vector<SphericalTri> parts = subdivide(tri, depth);
    out.points.reserve(parts.size());
    for (const SphericalTri& part : parts) {
        const Vec3 middle = (part.a + part.b + part.c).normalized();
        for (const Vec3& v : {part.a, part.b, part.c}) out.reach = std::max(out.reach, angle_between(middle, v));
        out.points.push_back(middle);
    }
    return out;
}

DeepTerrain::PlateValue DeepTerrain::plates_at(const Vec3& dir, VertexValues& values) const {
    const int base = octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir);
    return interpolate(tectonic_triangle(base_triangle(base), 0, dir), dir, values);
}

DeepTerrain::Ground DeepTerrain::corner_ground(const Vec3& dir, const PlateValue& plates, int level, int octaves,
                                               std::span<const std::uint32_t> near, DetailCells* cells,
                                               DeepWaters::WarpCells* warp_cells) const {
    return ground_of(dir, dry_ground(dir, plates, level, octaves, cells), level, near, warp_cells);
}

DeepTerrain::Ground DeepTerrain::corner_ground(const Vec3& dir, int level, int octaves, VertexValues& values,
                                               std::span<const std::uint32_t> near, DetailCells* cells,
                                               DeepWaters::WarpCells* warp_cells) const {
    return corner_ground(dir, plates_at(dir, values), level, octaves, near, cells, warp_cells);
}

DeepTerrain::Ground DeepTerrain::column_over(const SphericalTri& column, const std::array<double, 3>& radius,
                                             const std::array<double, 3>& water,
                                             const std::array<double, 3>& damp,
                                             const std::array<double, 3>& river) const {
    Ground g;
    g.dir = (column.a + column.b + column.c).normalized();
    const Vec3 a = column.a * radius[0];
    const Vec3 across = cross(column.b * radius[1] - a, column.c * radius[2] - a);
    g.normal = across * ((dot(across, g.dir) < 0.0 ? -1.0 : 1.0) / across.length());
    g.corners = radius;
    g.radius = std::max({radius[0], radius[1], radius[2]});
    g.water = std::min({water[0], water[1], water[2]});
    g.waters = water;
    g.damps = damp;
    g.damp = (damp[0] + damp[1] + damp[2]) / 3.0;
    g.still = still_over(water);
    g.river = std::max({river[0], river[1], river[2]});
    return g;
}

double DeepTerrain::still_over(const std::array<double, 3>& water) const {
    if (!(water[0] > sea_radius_) || water[1] != water[0] || water[2] != water[0]) return 0.0;
    return std::ranges::binary_search(lake_levels_, water[0]) ? water[0] : 0.0;
}

CellShape DeepTerrain::shape_at(double middle, const Ground& ground, DeepMaterial holds) {
    if (holds == DeepMaterial::Air || holds == DeepMaterial::Water) return CellShape::Normal;
    unsigned low = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        if (!(ground.corners[k] > middle)) low |= 1u << k;
    }
    return top_shape(low).value_or(CellShape::Normal);
}

DeepTerrain::Ground DeepTerrain::plain_ground(const Vec3& dir, int level) const {
    VertexValues values;
    return corner_ground(dir, level, detail_octaves(level), values, waters_near(dir, level));
}

double DeepTerrain::elevation(const Vec3& dir, int level) const {
    return plain_ground(dir, level).radius - planet_radius_;
}

double DeepTerrain::water_level(const Vec3& dir, int level) const {
    return plain_ground(dir, level).water - planet_radius_;
}

std::vector<std::uint32_t> DeepTerrain::waters_near(const Vec3& dir, int level) const {
    std::vector<std::uint32_t> near;
    if (waters_) waters_->near(dir, 0.0, thickness(level), near);
    return near;
}

DeepTerrain::Ground DeepTerrain::ground_of(const Vec3& dir, double elevation_m, int level,
                                           std::span<const std::uint32_t> near,
                                           DeepWaters::WarpCells* warp_cells) const {
    Ground g;
    g.radius = planet_radius_ + elevation_m;
    g.water = sea_radius_;
    g.dir = dir;
    if (!near.empty()) {
        const DeepWaters::Shape shape = waters_->shape(dir, elevation_m, thickness(level), near, warp_cells, layers_from_m_);
        g.radius = planet_radius_ + shape.ground_m;
        g.water = std::max(sea_radius_, planet_radius_ + shape.water_m);
        g.damp = shape.damp;
        g.river = shape.river_m;
    }
    return g;
}

std::pair<double, double> DeepTerrain::elevation_range(const ChunkBounds& b) const {
    require(ball_.is_chunk(b.key), "elevation_range: not a chunk of the ball");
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
    // The waters: how low they cut, how high they raise the ground or stand.
    if (waters_) {
        const auto [centre, angle] = cone_of(b.tri);
        std::vector<std::uint32_t> near;
        waters_->near(centre, angle, thickness(b.key.level), near);
        const auto [cut, raise] = waters_->range(centre, angle, near, thickness(b.key.level));
        low = std::min(low, cut);
        high = std::max(high, raise);
    }
    return {low, high};
}

void DeepTerrain::valleys_range(const ChunkBounds& b, std::pair<double, double> shorter,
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

std::optional<DeepMaterial> DeepTerrain::uniform_material(const ChunkBounds& b) const {
    const auto [low, high] = elevation_range(b);
    // What stands on the ground, over it.
    const double over = b.key.level <= canopy_level_ ? cover_->max_over_m(high) : 0.0;
    // A cell holds what is at its middle, which is within the chunk's radii;
    // under the layers at the top of the ground, rock.
    // (A cell is no thicker than its chunk: by the centre, where the bands
    // are thin, much less than its level's.)
    // Without them too: the water keeps the cell under its level over a floor
    // as high (at()).
    double layers = std::min(thickness(b.key.level), b.r_outer - b.r_inner) + max_under_;
    // The caves, in the levels and regions with them.
    if (b.key.level <= cave_level_ && b.r_outer > planet_radius_ + low - params_.caves.depth_m &&
        caves_may_reach(b.tri)) {
        layers = std::max(layers, params_.caves.depth_m);
    }
    if (b.r_outer <= planet_radius_ + low - layers) return DeepMaterial::Rock;
    if (b.r_inner >= planet_radius_ + high) {
        if (b.r_inner >= sea_radius_) {
            if (b.r_inner >= planet_radius_ + high + over) return DeepMaterial::Air;
            return std::nullopt;
        }
        // Not within a cell of the sea level: the chunk makes its top.
        if (b.r_outer + std::ldexp(ball_.shell_thickness(), b.key.level) <= sea_radius_) return DeepMaterial::Water;
    }
    return std::nullopt;
}

ChunkFill DeepTerrain::classify(const ChunkBounds& b) const {
    {
        const std::lock_guard<std::mutex> lock(classified_mutex_);
        const auto found = classified_.find(b.key);
        if (found != classified_.end()) return found->second;
    }
    const ChunkFill fill = uniform_material(b) ? ChunkFill::Uniform : ChunkFill::Mixed;
    const std::lock_guard<std::mutex> lock(classified_mutex_);
    classified_.emplace(b.key, fill);
    return fill;
}

ChunkClassifier DeepTerrain::classifier() const {
    return [this](const ChunkBounds& b) { return classify(b); };
}

void DeepTerrain::clear_classified() const {
    const std::lock_guard<std::mutex> lock(classified_mutex_);
    classified_.clear();
}

ChunkCells DeepTerrain::generate(const ChunkGeometry& g) const { return generate(g, nullptr); }

ChunkCells DeepTerrain::generate(const ChunkGeometry& g, ChunkHalo& halo) const { return generate(g, &halo); }

/// What the columns of a chunk share as generate() goes through them.
struct DeepTerrain::ChunkWork {
    ChunkWork(const DeepTerrain& terrain, const ChunkGeometry& geometry);

    const ChunkGeometry& g;
    int octaves = 0;
    bool caves = false;  ///< of a level with them
    VertexValues values;
    /// The triangles of tectonic_depth() the columns lie in (none: finer
    /// than the columns), and the plates' relief at their corners.
    std::vector<SphericalTri> outer;
    std::vector<std::array<PlateValue, 3>> corners;
    /// The waters near the chunk and the columns across its edges.
    std::vector<std::uint32_t> near;
    CaveLattice lattice;
    DetailCells detail_cells;
    DeepWaters::WarpCells warp_cells;
};

DeepTerrain::ChunkWork::ChunkWork(const DeepTerrain& terrain, const ChunkGeometry& geometry)
    : g(geometry),
      octaves(terrain.detail_octaves(geometry.key.level)),
      caves(geometry.key.level <= terrain.cave_level_) {
    const ChunkKey& key = g.key;
    const int t = key.triangle_depth();
    const int tectonic = terrain.tectonic_depth_;
    if (t >= tectonic) {
        outer.push_back(path_triangle(key.base, tectonic, key.path >> (t - tectonic)));
    } else if (key.cell_depth() >= tectonic) {
        outer = subdivide(g.tri, tectonic - t);
    }
    corners.resize(outer.size());
    for (std::size_t i = 0; i < outer.size(); ++i) {
        corners[i] = {terrain.plate_value(outer[i].a, values), terrain.plate_value(outer[i].b, values),
                      terrain.plate_value(outer[i].c, values)};
    }
    if (terrain.waters_) {
        const auto [centre, angle] = cone_of(g.tri);
        terrain.waters_->near(centre, 1.25 * angle, terrain.thickness(key.level), near);
    }
}

class DeepTerrain::Probe final : public CoverProbe {
public:
    Probe(const DeepTerrain& terrain, VertexValues& values) : terrain_(terrain), values_(values) {}

    CoverGround ground(const Vec3& dir, int level) override {
        const Ground g = at(dir, level);
        return {g.radius - terrain_.planet_radius_, g.water - terrain_.planet_radius_, g.damp};
    }
    bool hollow(const Vec3& dir) override {
        if (terrain_.cave_level_ < 0) return false;
        Ground g = at(dir, 0);
        const double thick = terrain_.ball_.shell_thickness();
        return terrain_.at(g.radius - 0.6 * thick, g, thick, true) == DeepMaterial::Air;
    }

private:
    Ground at(const Vec3& dir, int level) {
        return terrain_.corner_ground(dir, level, terrain_.detail_octaves(level), values_,
                                      terrain_.waters_near(dir, level), &cells_);
    }
    const DeepTerrain& terrain_;
    VertexValues& values_;
    DetailCells cells_;
};

void DeepTerrain::column_cells(const ChunkGeometry& g, Ground& ground, bool caves, std::uint8_t* out,
                               CellShape* shapes, std::size_t stride) const {
    const std::uint32_t layers = g.layers();
    for (std::uint32_t l = 0; l < layers; ++l) {
        const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
        const DeepMaterial m = at(middle, ground, g.radii[l + 1] - g.radii[l], caves);
        out[l * stride] = static_cast<std::uint8_t>(m);
        shapes[l * stride] = shape_at(middle, ground, m);
    }
}

namespace {

/// The middles and thicknesses of the cells over and under a chunk, for
/// its halo: in the next band, as thick as its own; none outside the ball
/// (`outside`) or under the centre (first_shell 0).
struct HaloShells {
    bool outside = false;
    double over = 0.0, over_m = 0.0;
    double under = 0.0, under_m = 0.0;
};

HaloShells halo_shells(const DeepBall& ball, const ChunkGeometry& g) {
    HaloShells out;
    const std::uint64_t thick = std::uint64_t{1} << g.key.level;
    out.outside = g.end_shell >= ball.num_shells();
    if (!out.outside) {
        const std::uint32_t band_end = ball.band(g.key.depth).second;
        const auto over_end = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            g.end_shell + thick, g.end_shell < band_end ? std::uint64_t{band_end} : std::uint64_t{ball.num_shells()}));
        out.over = 0.5 * (ball.boundary(g.end_shell) + ball.boundary(over_end));
        out.over_m = ball.boundary(over_end) - ball.boundary(g.end_shell);
    }
    const std::uint32_t under_first = g.first_shell > thick ? g.first_shell - static_cast<std::uint32_t>(thick) : 0;
    out.under = 0.5 * (ball.boundary(under_first) + ball.boundary(g.first_shell));
    out.under_m = ball.boundary(g.first_shell) - ball.boundary(under_first);
    return out;
}

}  // namespace

void DeepTerrain::halo_across(ChunkWork& w, const ColumnTile& tile, const Pieces& pieces, ChunkHalo& halo) const {
    // Across the chunk's edges, each column as its own chunk has it.
    const ChunkGeometry& g = w.g;
    const std::uint32_t layers = g.layers();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    const HaloShells shells = halo_shells(ball_, g);
    halo.across.clear();
    halo.sides.resize(topology.borders.size() * layers);
    halo.side_shapes.assign(halo.sides.size(), CellShape::Normal);
    halo.side_rests.assign(halo.sides.size(), static_cast<std::uint8_t>(DeepMaterial::Air));
    // The ground at the chunk's corners on its edge, which the columns
    // across share, by their bits.
    std::unordered_map<VertexKey, std::array<double, 4>, VertexHash> on_edge;
    const auto key_of = [](const Vec3& v) {
        return VertexKey{std::bit_cast<std::uint64_t>(v.x), std::bit_cast<std::uint64_t>(v.y),
                         std::bit_cast<std::uint64_t>(v.z)};
    };
    for (const auto& [j, e] : topology.borders) {
        const std::array<Vec3, 3> at_corner{g.columns[j].a, g.columns[j].b, g.columns[j].c};
        for (const int k : {(e + 1) % 3, (e + 2) % 3}) {
            const std::uint32_t c = topology.corners[j][static_cast<std::size_t>(k)];
            on_edge.try_emplace(key_of(at_corner[static_cast<std::size_t>(k)]),
                                std::array{tile.corner_radius[c], tile.corner_water[c], tile.corner_damp[c],
                                           tile.corner_river[c]});
        }
    }
    const int octaves = detail_octaves(g.key.level);
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        const auto [j, e] = topology.borders[i];
        // As cell_across(): half as far past the edge as the column's middle
        // is inside it.
        const SphericalTri& own = g.columns[j];
        const auto [u, v] = own.edge(e);
        const Vec3 on = (u + v).normalized();
        const Vec3 point = (on + (on - own.vertex_centroid()) * 0.5).normalized();
        const auto [across, tri] = column_at(point, g.key, g.first_shell);
        std::array<double, 3> radius{}, water{}, damp{}, river{};
        const std::array<Vec3, 3> corners{tri.a, tri.b, tri.c};
        for (std::size_t k = 0; k < 3; ++k) {
            if (const auto found = on_edge.find(key_of(corners[k])); found != on_edge.end()) {
                const auto& [its_radius, its_water, its_damp, its_river] = found->second;
                radius[k] = its_radius;
                water[k] = its_water;
                damp[k] = its_damp;
                river[k] = its_river;
            } else {
                const Ground c = corner_ground(corners[k], g.key.level, octaves, w.values, w.near, &w.detail_cells,
                                               &w.warp_cells);
                radius[k] = c.radius;
                water[k] = c.water;
                damp[k] = c.damp;
                river[k] = c.river;
            }
        }
        Ground ground = column_over(tri, radius, water, damp, river);
        ground.cave.lattice = &w.lattice;
        const bool caves = w.caves && may_cave(ground);
        halo.across.push_back(across);
        column_cells(g, ground, caves, &halo.sides[i * layers], &halo.side_shapes[i * layers], 1);
        std::uint8_t over = static_cast<std::uint8_t>(DeepMaterial::Air);
        if (!shells.outside) over = static_cast<std::uint8_t>(at(shells.over, ground, shells.over_m, caves));
        if (g.key.level <= canopy_level_) {
            cover_across(g, across, tri, ground, pieces, &halo.sides[i * layers], &halo.side_shapes[i * layers],
                         shells.outside ? 0.0 : shells.over, shells.over_m, &over);
        }
        // What the rest of each holds: the cell over it, or of a bottom
        // shape (of the cover) the one under it.
        for (std::uint32_t l = 0; l + 1 < layers; ++l) halo.side_rests[i * layers + l] = halo.sides[i * layers + l + 1];
        halo.side_rests[i * layers + layers - 1] = over;
        for (std::uint32_t l = 0; l < layers; ++l) {
            if (!is_bottom_shape(halo.side_shapes[i * layers + l])) continue;
            if (l > 0) {
                halo.side_rests[i * layers + l] = halo.sides[i * layers + l - 1];
            } else if (g.key.group > 0) {
                ChunkCell under = across;
                --under.key.group;
                under.local += (kChunkLayers - 1) * under.key.columns();
                halo.side_rests[i * layers] = static_cast<std::uint8_t>(material(under));
            }
        }
    }
    // The rests are kept without shapes, for edits that give some.
    if (std::ranges::all_of(halo.side_shapes, [](CellShape c) { return c == CellShape::Normal; })) {
        halo.side_shapes.clear();
    }
}

void DeepTerrain::halo_still(const ChunkKey& key, const ColumnTile& tile, const ChunkCells& cells,
                             ChunkHalo& halo) const {
    halo.still.clear();
    if (lake_levels_.empty() || !levelled(thickness(key.level))) return;
    const auto wet = [](const std::vector<std::uint8_t>& of) {
        return std::ranges::find(of, static_cast<std::uint8_t>(DeepMaterial::Water)) != of.end();
    };
    if (!wet(cells.cells) && !wet(halo.sides) && !wet(halo.above) && !wet(halo.below)) return;
    for (std::size_t c = 0; c < tile.corner_water.size(); ++c) {
        const double level = tile.corner_water[c];
        if (!(level > sea_radius_)) continue;
        auto lake = std::ranges::find(halo.still, level, &StillWater::level);
        if (lake == halo.still.end()) {
            if (!std::ranges::binary_search(lake_levels_, level)) continue;
            // The finest cells hold water where they are wholly under the level.
            halo.still.push_back({level, ball_.boundary(*ball_.shell_of(level)), {}});
            lake = halo.still.end() - 1;
        }
        lake->corners.push_back(static_cast<std::uint16_t>(c));
    }
    if (halo.still.size() == 1 && halo.still[0].corners.size() == tile.corner_water.size()) {
        halo.still[0].corners = {};
    }
}

void DeepTerrain::halo_beds(const ChunkGeometry& g, const ColumnTile& tile, ChunkHalo& halo) const {
    halo.beds.clear();
    const double thick = g.radii[1] - g.radii[0];
    if (!levelled(thickness(g.key.level)) || std::ranges::none_of(tile.corner_river, [](double m) { return m >= 0.0; })) {
        return;
    }
    // The top of the water of a level: the cells wholly under it (at()).
    const auto top_of = [&](double water) {
        if (!(water > sea_radius_)) return sea_radius_;
        return g.radii[0] + std::floor((water - g.radii[0]) / thick + 1e-6) * thick;
    };
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    // At each corner the lowest of the columns around it, whose water is as
    // low as at the lowest of their corners: under none of their tops does
    // the bed come out.
    std::vector<double> water = tile.corner_water;
    for (const std::array<std::uint32_t, 3>& corners : topology.corners) {
        double lowest = std::numeric_limits<double>::infinity();
        bool all = true;
        for (const std::uint32_t c : corners) {
            all = all && tile.corner_river[c] >= 0.0;
            lowest = std::min(lowest, tile.corner_water[c]);
        }
        if (!all) continue;
        for (const std::uint32_t c : corners) water[c] = std::min(water[c], lowest);
    }
    for (std::size_t c = 0; c < water.size(); ++c) {
        if (tile.corner_river[c] < 0.0) continue;
        const double bed = top_of(water[c]) - tile.corner_river[c];
        const double lowest = tile.corner_radius[c] - 1.5 * thick;
        if (bed <= g.radii.front() || lowest >= g.radii.back()) continue;
        halo.beds.push_back({static_cast<std::uint16_t>(c), lowest, bed});
    }
}

ChunkCells DeepTerrain::generate(const ChunkGeometry& g, ChunkHalo* halo) const {
    require(ball_.is_chunk(g.key), "generate: not a chunk of the ball");
    ChunkCells out;
    out.key = g.key;
    if (halo == nullptr) {
        if (const std::optional<DeepMaterial> known = uniform_material(ball_.bounds(g.key))) {
            out.uniform = static_cast<std::uint8_t>(*known);
            return out;
        }
    }
    ChunkWork w(*this, g);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    out.cells.resize(static_cast<std::size_t>(g.layers()) * columns);
    out.shapes.assign(out.cells.size(), CellShape::Normal);
    const HaloShells shells = halo ? halo_shells(ball_, g) : HaloShells{};
    if (halo != nullptr) {
        halo->above.assign(columns, static_cast<std::uint8_t>(DeepMaterial::Air));
        halo->below.assign(g.first_shell == 0 ? 0 : columns, 0);
        halo->above_shapes.assign(columns, CellShape::Normal);
        halo->below_shapes.assign(halo->below.size(), CellShape::Normal);
    }
    const std::shared_ptr<const ColumnTile> tile = column_tile(w);
    // The pieces near it, unless the chunk is all over them.
    Pieces pieces;
    if (!tile->places.empty() && (halo && !halo->below.empty() ? shells.under : g.radii[0]) < tile->cover_highest) {
        Probe probe(*this, w.values);
        for (const CoverPlace& place : tile->places) {
            if (auto piece = piece_at(place, g.key.level, probe)) pieces.push_back(std::move(piece));
        }
    }
    // The lowest cell's middle over every column's ground and water, and
    // over the sea: every cell air, as at() would find one by one, and the
    // cell under the chunk too if it is as high (cells over the ground are
    // never in caves).
    const double lowest = 0.5 * (g.radii[0] + g.radii[1]);
    const bool air_under = halo == nullptr || halo->below.empty() ||
                           (shells.under >= std::max(tile->highest, tile->cover_highest) && shells.under >= sea_radius_);
    if (lowest >= std::max(tile->highest, tile->cover_highest) && lowest >= sea_radius_ && air_under) {
        constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
        if (halo != nullptr) {
            std::ranges::fill(halo->below, kAir);
            halo->above_shapes.clear();
            halo->below_shapes.clear();
            halo_across(w, *tile, pieces, *halo);
        }
        std::ranges::fill(out.cells, kAir);
        if (halo != nullptr) {
            halo_still(g.key, *tile, out, *halo);
            halo_beds(g, *tile, *halo);
        }
        out.compact();
        return out;
    }
    for (std::uint32_t j = 0; j < columns; ++j) {
        Ground ground = tile_ground(*tile, topology, j);
        ground.cave.lattice = &w.lattice;
        const bool caves = w.caves && may_cave(ground);
        // Up the column (a cube's fields are kept from one cell to the next).
        if (halo != nullptr && !halo->below.empty()) {
            const DeepMaterial m = at(shells.under, ground, shells.under_m, caves);
            halo->below[j] = static_cast<std::uint8_t>(m);
            halo->below_shapes[j] = shape_at(shells.under, ground, m);
        }
        column_cells(g, ground, caves, &out.cells[j], &out.shapes[j], columns);
        if (halo != nullptr && !shells.outside) {
            const DeepMaterial m = at(shells.over, ground, shells.over_m, caves);
            halo->above[j] = static_cast<std::uint8_t>(m);
            halo->above_shapes[j] = shape_at(shells.over, ground, m);
        }
    }
    if (tile->cover_highest > 0.0) cover_chunk(g, *tile, pieces, out, halo);
    if (halo != nullptr) {
        for (std::vector<CellShape>* shapes : {&halo->above_shapes, &halo->below_shapes}) {
            if (std::ranges::all_of(*shapes, [](CellShape c) { return c == CellShape::Normal; })) shapes->clear();
        }
        halo_across(w, *tile, pieces, *halo);
        halo_still(g.key, *tile, out, *halo);
        halo_beds(g, *tile, *halo);
    }
    out.compact();
    return out;
}

std::shared_ptr<const DeepTerrain::ColumnTile> DeepTerrain::column_tile(ChunkWork& w) const {
    ChunkKey footprint = w.g.key;
    footprint.group = 0;
    {
        const std::lock_guard<std::mutex> lock(tiles_mutex_);
        if (const auto found = tiles_.find(footprint); found != tiles_.end()) return found->second;
    }
    // Made unlocked: two workers may make the same one, and keep the first.
    auto tile = std::make_shared<ColumnTile>();
    const ChunkGeometry& g = w.g;
    const std::size_t columns = g.columns.size();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    tile->radius.resize(columns);
    tile->water.resize(columns);
    tile->dir.resize(columns);
    tile->normal.resize(columns);
    // The ground at each corner once, then each column's from its corners.
    tile->corner_radius.resize(topology.corner_count);
    tile->corner_water.resize(topology.corner_count);
    tile->corner_damp.resize(topology.corner_count);
    tile->corner_river.resize(topology.corner_count);
    std::vector<bool> known(topology.corner_count, false);
    const int octaves = detail_octaves(g.key.level);
    const int t = g.key.triangle_depth();
    const int cd = g.key.cell_depth();
    // The plates at a corner of column j: in the triangle of
    // tectonic_depth() the column lies in, where the corner is well within
    // it (plates_at() walks there from the base triangle), else walked to.
    const auto plates = [&](std::uint32_t j, const Vec3& dir) {
        if (!w.outer.empty()) {
            const std::size_t i = t >= tectonic_depth_ ? 0 : j >> (cd - tectonic_depth_);
            const SphericalTri& o = w.outer[i];
            const double margin = 1e-9 * (o.b - o.c).length_squared();
            if (fine_triple(o.b, o.c, dir) > margin && fine_triple(o.c, o.a, dir) > margin &&
                fine_triple(o.a, o.b, dir) > margin) {
                return interpolate(o, w.corners[i], dir);
            }
        }
        return plates_at(dir, w.values);
    };
    double highest = -std::numeric_limits<double>::infinity();
    for (std::uint32_t j = 0; j < columns; ++j) {
        const SphericalTri& column = g.columns[j];
        const std::array<Vec3, 3> at_corner{column.a, column.b, column.c};
        std::array<double, 3> radius{}, water{}, damp{}, river{};
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t c = topology.corners[j][k];
            if (!known[c]) {
                const Ground corner = corner_ground(at_corner[k], plates(j, at_corner[k]), g.key.level, octaves, w.near,
                                                    &w.detail_cells, &w.warp_cells);
                tile->corner_radius[c] = corner.radius;
                tile->corner_water[c] = corner.water;
                tile->corner_damp[c] = corner.damp;
                tile->corner_river[c] = corner.river;
                known[c] = true;
            }
            radius[k] = tile->corner_radius[c];
            water[k] = tile->corner_water[c];
            damp[k] = tile->corner_damp[c];
            river[k] = tile->corner_river[c];
        }
        const Ground ground = column_over(column, radius, water, damp, river);
        tile->radius[j] = ground.radius;
        tile->water[j] = ground.water;
        tile->dir[j] = ground.dir;
        tile->normal[j] = ground.normal;
        highest = std::max({highest, ground.radius, ground.water});
    }
    tile->highest = highest;
    if (g.key.level <= canopy_level_ && cover_->max_over_m(highest - planet_radius_ + kAcrossM) > 0.0) {
        if (g.key.level <= piece_level_) {
            // With those that reach only the columns across the edges.
            const auto [centre, angle] = cone_of(g.tri);
            std::vector<CoverPlace> places;
            cover_->places(centre, angle + 4.0 * thickness(g.key.level) / planet_radius_, places);
            Probe probe(*this, w.values);
            for (const CoverPlace& place : places) {
                const std::shared_ptr<const Piece> piece = piece_at(place, g.key.level, probe);
                if (!piece) continue;
                tile->places.push_back(place);
                tile->cover_highest = std::max(tile->cover_highest, piece->highest);
            }
        } else {
            tile->crowns.resize(topology.corner_count);
            std::vector<bool> made(topology.corner_count, false);
            int most = 0;
            for (std::uint32_t j = 0; j < columns; ++j) {
                const std::array<Vec3, 3> at_corner{g.columns[j].a, g.columns[j].b, g.columns[j].c};
                for (std::size_t k = 0; k < 3; ++k) {
                    const std::uint32_t c = topology.corners[j][k];
                    if (made[c]) continue;
                    made[c] = true;
                    tile->crowns[c] = crown_at(at_corner[k], tile->corner_radius[c], tile->corner_water[c],
                                               tile->corner_damp[c], g.key.level);
                    most = std::max(most, int{tile->crowns[c].cells});
                }
            }
            // Across the edges there may be crowns that are not at these corners.
            tile->cover_highest = highest + std::max(most, kMostCrownCells) * thickness(g.key.level);
        }
    }
    const std::lock_guard<std::mutex> lock(tiles_mutex_);
    const auto [it, added] = tiles_.emplace(footprint, tile);
    if (!added) return it->second;
    if (tile_order_.size() < kTiles) {
        tile_order_.push_back(footprint);
    } else {
        tiles_.erase(tile_order_[tile_next_]);
        tile_order_[tile_next_] = footprint;
        tile_next_ = (tile_next_ + 1) % kTiles;
    }
    return tile;
}

std::size_t DeepTerrain::PieceHash::operator()(const PieceKey& k) const noexcept {
    return static_cast<std::size_t>(
        mix64(k.path ^ mix64(std::uint64_t{k.base} << 16 | std::uint64_t{k.depth} << 8 | k.level)));
}

std::shared_ptr<const DeepTerrain::Piece> DeepTerrain::piece_at(const CoverPlace& place, int level,
                                                                Probe& probe) const {
    const PieceKey key{place.path, place.base, place.depth, static_cast<std::uint8_t>(level)};
    // Kept, with those before them once there are many (the lock held).
    const auto keep = [&](std::shared_ptr<const Piece> piece) {
        const auto [it, added] = pieces_.emplace(key, std::move(piece));
        const std::shared_ptr<const Piece> kept = it->second;
        if (added && kept) piece_cells_ += kept->cells.size();
        if (piece_cells_ > kPieceCells / 2 || pieces_.size() > kPiecePlaces / 2) {
            older_pieces_ = std::move(pieces_);
            pieces_.clear();
            piece_cells_ = 0;
        }
        return kept;
    };
    {
        const std::lock_guard<std::mutex> lock(pieces_mutex_);
        if (const auto found = pieces_.find(key); found != pieces_.end()) return found->second;
        if (const auto found = older_pieces_.find(key); found != older_pieces_.end()) {
            std::shared_ptr<const Piece> piece = found->second;
            return keep(std::move(piece));
        }
    }
    // Grown unlocked: two workers may grow the same one, and keep the first.
    std::shared_ptr<Piece> piece;
    if (std::vector<CoverCell> cells = cover_->grow(ball_, sea_radius_, place, level, probe); !cells.empty()) {
        piece = std::make_shared<Piece>();
        piece->cells = std::move(cells);
        piece->foot = place.foot;
        const double reach = (cover_->reach_m() + 2.0 * thickness(level)) / planet_radius_;
        piece->reach2 = reach * reach;
        for (const CoverCell& c : piece->cells) {
            const std::uint64_t top = std::uint64_t{c.shell} + (std::uint64_t{1} << level);
            piece->highest = std::max(piece->highest, ball_.boundary(static_cast<std::uint32_t>(
                                                          std::min<std::uint64_t>(top, ball_.num_shells()))));
        }
    }
    const std::lock_guard<std::mutex> lock(pieces_mutex_);
    return keep(std::move(piece));
}

DeepTerrain::Ground DeepTerrain::tile_ground(const ColumnTile& tile, const ChunkTopology& topology,
                                             std::uint32_t j) const {
    Ground ground;
    ground.radius = tile.radius[j];
    ground.water = tile.water[j];
    ground.dir = tile.dir[j];
    ground.normal = tile.normal[j];
    for (std::size_t k = 0; k < 3; ++k) {
        ground.corners[k] = tile.corner_radius[topology.corners[j][k]];
        ground.waters[k] = tile.corner_water[topology.corners[j][k]];
        ground.damps[k] = tile.corner_damp[topology.corners[j][k]];
    }
    ground.damp = (ground.damps[0] + ground.damps[1] + ground.damps[2]) / 3.0;
    ground.still = still_over(ground.waters);
    for (const std::uint32_t c : topology.corners[j]) ground.river = std::max(ground.river, tile.corner_river[c]);
    return ground;
}

double DeepTerrain::cover_limit(const Ground& ground) const {
    return ground.radius + cover_->max_over_m(ground.radius - planet_radius_);
}

bool DeepTerrain::takes_cover(double middle, double thick, Ground& ground, double limit) const {
    // No higher than uniform_material() knows of: of a cell in a chunk whose
    // bottom is at the limit or over it, nothing.
    return middle >= ground.radius && middle - 0.5 * thick < limit && at(middle, ground, thick, false) == DeepMaterial::Air;
}

DeepTerrain::Crown DeepTerrain::crown_at(const Vec3& corner, double radius, double water, double damp,
                                         int level) const {
    if (water > radius) return {};
    const std::optional<CoverCanopy> canopy = cover_->canopy(corner, radius - planet_radius_, damp);
    if (!canopy) return {};
    const double cells = canopy->height_m / thickness(level);
    if (cells < 0.45) return {};
    return {static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(cells)), 1, kMostCrownCells)),
            canopy->material};
}

std::optional<std::pair<DeepMaterial, CellShape>> DeepTerrain::under_crowns(const std::array<Crown, 3>& crowns,
                                                                            double middle, double thick,
                                                                            const Ground& ground) {
    const auto [least, most] = std::minmax({crowns[0].cells, crowns[1].cells, crowns[2].cells});
    if (most == 0 || middle < ground.radius) return std::nullopt;
    // On dry ground, no steeper than a cell up a cell.
    const auto [low, high] = std::minmax({ground.corners[0], ground.corners[1], ground.corners[2]});
    if (high - low > thick) return std::nullopt;
    for (std::size_t k = 0; k < 3; ++k) {
        if (ground.waters[k] > ground.corners[k]) return std::nullopt;
    }
    // The cells under the lowest crown are full; the next slopes up to the
    // crowns that are higher.
    const double over = std::floor((middle - ground.radius) / thick);
    if (over > least || over >= most) return std::nullopt;
    unsigned low_corners = 0;
    DeepMaterial material = DeepMaterial::Air;
    int highest = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        if (!(crowns[k].cells > over)) low_corners |= 1u << k;
        if (crowns[k].cells > highest) {
            highest = crowns[k].cells;
            material = crowns[k].material;
        }
    }
    return std::pair{material, top_shape(low_corners).value_or(CellShape::Normal)};
}

namespace {

/// Of two pieces in a cell, does the first stay? The one that fills more of
/// it, whichever is laid first.
bool stays(DeepMaterial m, CellShape s, const CoverCell& other) {
    const double mine = volume_share(s), its = volume_share(other.shape);
    if (mine != its) return mine > its;
    return m != other.material ? m < other.material : s <= other.shape;
}

/// A piece's cells in a column.
std::span<const CoverCell> in_column(std::span<const CoverCell> cells, std::uint8_t base, std::uint64_t path) {
    const auto [from, to] = std::ranges::equal_range(cells, std::pair{base, path}, {},
                                                     [](const CoverCell& c) { return std::pair{c.base, c.path}; });
    return {from, to};
}

}  // namespace

void DeepTerrain::cover_across(const ChunkGeometry& g, const ChunkCell& across, const SphericalTri& tri, Ground& ground,
                               const Pieces& pieces, std::uint8_t* out, CellShape* shapes, double over, double over_m,
                               std::uint8_t* rest) const {
    const double limit = cover_limit(ground);
    if (limit <= ground.radius) return;
    const std::uint32_t layers = g.layers();
    const int level = g.key.level;
    if (level > piece_level_) {
        const std::array<Vec3, 3> corners{tri.a, tri.b, tri.c};
        std::array<Crown, 3> crowns;
        for (std::size_t k = 0; k < 3; ++k) {
            crowns[k] = crown_at(corners[k], ground.corners[k], ground.waters[k], ground.damps[k], level);
        }
        for (std::uint32_t l = 0; l < layers; ++l) {
            const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]), thick = g.radii[l + 1] - g.radii[l];
            const auto cell = under_crowns(crowns, middle, thick, ground);
            if (!cell || !takes_cover(middle, thick, ground, limit)) continue;
            out[l] = static_cast<std::uint8_t>(cell->first);
            shapes[l] = cell->second;
        }
        if (over > 0.0) {
            const auto cell = under_crowns(crowns, over, over_m, ground);
            if (cell && takes_cover(over, over_m, ground, limit)) *rest = static_cast<std::uint8_t>(cell->first);
        }
        return;
    }
    const std::uint64_t path = (across.key.path << (across.key.cell_depth() - across.key.triangle_depth())) |
                               (across.local % across.key.columns());
    CellShape rest_shape = CellShape::Normal;
    for (const auto& piece : pieces) {
        if ((piece->foot - ground.dir).length_squared() > piece->reach2) continue;
        for (const CoverCell& c : in_column(piece->cells, across.key.base, path)) {
            if (c.shell < g.first_shell) continue;
            const std::uint32_t l = (c.shell - g.first_shell) >> level;
            if (l > layers || (l == layers && !(over > 0.0))) break;
            const bool top = l == layers;
            const double middle = top ? over : 0.5 * (g.radii[l] + g.radii[l + 1]);
            if (!takes_cover(middle, top ? over_m : g.radii[l + 1] - g.radii[l], ground, limit)) continue;
            std::uint8_t& holds = top ? *rest : out[l];
            CellShape& shape = top ? rest_shape : shapes[l];
            const auto held = static_cast<DeepMaterial>(holds);
            if (held != DeepMaterial::Air && stays(held, shape, c)) continue;
            holds = static_cast<std::uint8_t>(c.material);
            shape = c.shape;
        }
    }
}

void DeepTerrain::cover_chunk(const ChunkGeometry& g, const ColumnTile& tile, const Pieces& pieces, ChunkCells& out,
                              ChunkHalo* halo) const {
    const std::uint32_t layers = g.layers();
    const int level = g.key.level;
    const std::uint32_t columns = g.key.columns();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    const HaloShells shells = halo ? halo_shells(ball_, g) : HaloShells{};
    const bool has_over = halo != nullptr && !shells.outside;
    const bool has_under = halo != nullptr && !halo->below.empty();
    // Layer -1 is the halo's under the chunk, `layers` the one over it.
    const auto lay = [&](std::uint32_t j, std::int64_t l, Ground& ground, double limit, const auto& cell_at) {
        const bool under = l < 0, over = l == static_cast<std::int64_t>(layers);
        const auto i = static_cast<std::size_t>(under || over ? 0 : l);
        const double middle = under ? shells.under : over ? shells.over : 0.5 * (g.radii[i] + g.radii[i + 1]);
        const double thick = under ? shells.under_m : over ? shells.over_m : g.radii[i + 1] - g.radii[i];
        const std::optional<CoverCell> cell = cell_at(middle, thick);
        if (!cell || !takes_cover(middle, thick, ground, limit)) return;
        std::uint8_t& holds = under ? halo->below[j] : over ? halo->above[j] : out.cells[i * columns + j];
        CellShape& shape = under ? halo->below_shapes[j] : over ? halo->above_shapes[j] : out.shapes[i * columns + j];
        const auto held = static_cast<DeepMaterial>(holds);
        if (held != DeepMaterial::Air && stays(held, shape, *cell)) return;
        holds = static_cast<std::uint8_t>(cell->material);
        shape = cell->shape;
    };
    const std::int64_t first = has_under ? -1 : 0;
    const std::int64_t last = has_over ? layers : std::int64_t{layers} - 1;
    if (level > piece_level_) {
        for (std::uint32_t j = 0; j < columns; ++j) {
            std::array<Crown, 3> crowns;
            for (std::size_t k = 0; k < 3; ++k) crowns[k] = tile.crowns[topology.corners[j][k]];
            if (std::max({crowns[0].cells, crowns[1].cells, crowns[2].cells}) == 0) continue;
            Ground ground = tile_ground(tile, topology, j);
            const double limit = cover_limit(ground);
            for (std::int64_t l = first; l <= last; ++l) {
                lay(j, l, ground, limit, [&](double middle, double thick) -> std::optional<CoverCell> {
                    const auto cell = under_crowns(crowns, middle, thick, ground);
                    if (!cell) return std::nullopt;
                    return CoverCell{0, 0, 0, cell->first, cell->second};
                });
            }
        }
        return;
    }
    const int shift = g.key.cell_depth() - g.key.triangle_depth();
    Ground ground;
    double limit = 0.0;
    std::uint32_t at_column = columns;
    for (const auto& piece : pieces) {
        for (const CoverCell& c : piece->cells) {
            if (c.base != g.key.base || (c.path >> shift) != g.key.path) continue;
            const std::int64_t l = (std::int64_t{c.shell} - std::int64_t{g.first_shell}) >> level;
            if (l < first || l > last) continue;
            const auto j = static_cast<std::uint32_t>(c.path & (columns - 1));
            if (j != at_column) {
                ground = tile_ground(tile, topology, j);
                limit = cover_limit(ground);
                at_column = j;
            }
            lay(j, l, ground, limit, [&](double, double) { return std::optional(c); });
        }
    }
}

DeepMaterial DeepTerrain::material(const ChunkCell& cell) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    return value(cell, values, walk, lattice).first;
}

std::vector<DeepMaterial> DeepTerrain::materials(std::span<const ChunkCell> cells) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    std::vector<DeepMaterial> out;
    out.reserve(cells.size());
    for (const ChunkCell& cell : cells) out.push_back(value(cell, values, walk, lattice).first);
    return out;
}

const SphericalTri& DeepTerrain::walk_to(Walk& w, int base, int depth, std::uint64_t path) {
    int kept = 0;  // depths shared with the last path
    if (w.base == base && !w.tris.empty()) {
        const int common = std::min(w.depth, depth);
        const std::uint64_t differ = (path >> (depth - common)) ^ (w.path >> (w.depth - common));
        kept = common - static_cast<int>(std::bit_width(differ));
    } else {
        w.tris.assign(1, base_triangle(base));
        w.base = base;
    }
    w.tris.resize(static_cast<std::size_t>(kept) + 1);
    for (int d = kept; d < depth; ++d) {
        // As path_triangle(): bit d of the path from the top picks the child.
        const auto [c0, c1] = w.tris.back().bisect();
        w.tris.push_back(((path >> (depth - 1 - d)) & 1u) != 0 ? c1 : c0);
    }
    w.depth = depth;
    w.path = path;
    return w.tris.back();
}

CellShape DeepTerrain::shape(const ChunkCell& cell) const { return material_and_shape(cell).second; }

std::pair<DeepMaterial, CellShape> DeepTerrain::material_and_shape(const ChunkCell& cell) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    return value(cell, values, walk, lattice);
}

std::pair<DeepMaterial, CellShape> DeepTerrain::value(const ChunkCell& cell, VertexValues& values, Walk& walk,
                                                      CaveLattice& lattice) const {
    Ground surface = ground(cell, values, walk);
    surface.cave.lattice = &lattice;
    const int level = cell.key.level;
    const auto [first, top] = ball_.cell_shells(cell);
    const double middle = 0.5 * (ball_.boundary(first) + ball_.boundary(top));
    const double thick = ball_.boundary(top) - ball_.boundary(first);
    const DeepMaterial holds = at(middle, surface, thick, level <= cave_level_);
    if (level > canopy_level_ || holds != DeepMaterial::Air ||
        !takes_cover(middle, thick, surface, cover_limit(surface))) {
        return {holds, shape_at(middle, surface, holds)};
    }
    // The cover's, as cover_chunk().
    const SphericalTri column = walk.tris.back();
    const std::array<Vec3, 3> corners{column.a, column.b, column.c};
    if (level > piece_level_) {
        std::array<Crown, 3> crowns;
        for (std::size_t k = 0; k < 3; ++k) {
            crowns[k] = crown_at(corners[k], surface.corners[k], surface.waters[k], surface.damps[k], level);
        }
        return under_crowns(crowns, middle, thick, surface).value_or(std::pair{holds, CellShape::Normal});
    }
    double reach = 0.0;
    for (const Vec3& c : corners) reach = std::max(reach, angle_between(surface.dir, c));
    std::vector<CoverPlace> places;
    cover_->places(surface.dir, reach, places);
    std::pair<DeepMaterial, CellShape> out{holds, CellShape::Normal};
    Probe probe(*this, values);
    const std::uint64_t path = (cell.key.path << (cell.key.cell_depth() - cell.key.triangle_depth())) |
                               (cell.local % cell.key.columns());
    for (const CoverPlace& place : places) {
        const std::shared_ptr<const Piece> piece = piece_at(place, level, probe);
        if (!piece || (piece->foot - surface.dir).length_squared() > piece->reach2) continue;
        for (const CoverCell& c : in_column(piece->cells, cell.key.base, path)) {
            if (c.shell != first) continue;
            if (out.first == DeepMaterial::Air || !stays(out.first, out.second, c)) out = {c.material, c.shape};
        }
    }
    return out;
}

std::pair<ChunkCell, SphericalTri> DeepTerrain::column_at(const Vec3& dir, const ChunkKey& like,
                                                          std::uint32_t shell) const {
    const int cd = like.cell_depth();
    DeepCellId id;
    id.base = static_cast<std::uint8_t>(octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir));
    id.depth = like.depth;
    id.shell = shell;
    SphericalTri tri = base_triangle(id.base);
    for (int d = 0; d < cd; ++d) {
        const auto [c0, c1] = tri.bisect();
        const bool first = fine_triple(c0.a, tri.a, dir) >= 0.0;
        id.path = (id.path << 1) | (first ? 0u : 1u);
        tri = first ? c0 : c1;
    }
    id.path <<= like.depth - cd;
    return {ball_.cell_of(id, like.level), tri};
}

DeepTerrain::Ground DeepTerrain::ground(const ChunkCell& cell, VertexValues& values, Walk& walk) const {
    require(ball_.is_chunk_cell(cell), "material: not a cell of a chunk of the ball");
    const ChunkKey& key = cell.key;
    const int cd = key.cell_depth();
    const DeepCellId first = ball_.first_cell(cell);
    const std::uint64_t path = first.path >> (key.depth - cd);
    // As generate(): the column's triangle, walked by the same bisections,
    // and the ground at its corners.
    const SphericalTri column = walk_to(walk, key.base, cd, path);
    const int octaves = detail_octaves(key.level);
    std::array<double, 3> radius{}, water{}, damp{}, river{};
    const std::array<Vec3, 3> corners{column.a, column.b, column.c};
    for (std::size_t k = 0; k < 3; ++k) {
        const Ground c =
            corner_ground(corners[k], key.level, octaves, values, waters_near(corners[k], key.level), &walk.cells);
        radius[k] = c.radius;
        water[k] = c.water;
        damp[k] = c.damp;
        river[k] = c.river;
    }
    return column_over(column, radius, water, damp, river);
}

}  // namespace sphorex::terrain
