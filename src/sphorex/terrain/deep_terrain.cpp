#include "sphorex/terrain/deep_terrain.hpp"
#include "../detail.hpp"

#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace sphorex::terrain {

namespace {

constexpr detail::Require require{"DeepTerrain"};

/// The detail's bounds start from the middles of a chunk's triangles this
/// many depths finer (16 of them).
constexpr int kDetailSampleDepth = 4;

/// The caves' fields: fbm3() of these octaves.
constexpr int kCaveOctaves = 2;
constexpr double kCaveGain = 0.4;

/// As in tectonics.cpp: fbm() rarely exceeds ±0.6 on the sphere, and the
/// plates scale it by this to a peak of about ±1.
constexpr double kFbmToUnit = 1.0 / 0.6;

/// triple(u, v, p) on differences, as DeepBall takes it.
double fine_triple(const Vec3& u, const Vec3& v, const Vec3& p) { return dot(u, cross(v - u, p - u)); }

/// The triangle at the end of a bisection path of `depth` bits.
SphericalTri walk(int base, int depth, std::uint64_t path) {
    SphericalTri tri = base_triangle(base);
    for (int level = depth - 1; level >= 0; --level) {
        const auto [c0, c1] = tri.bisect();
        tri = ((path >> level) & 1u) != 0 ? c1 : c0;
    }
    return tri;
}

/// The offset of octave k, so the octaves are not alike at the origin (as
/// fbm()'s).
Vec3 octave_shift(int k) {
    const double shift = 17.31 * static_cast<double>(k);
    return {shift, -shift, 0.5 * shift};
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

DeepTerrainParams deep_terrain_params(const TectonicParams& tectonics, const VoxelPlanet& planet) {
    DeepTerrainParams params;
    params.tectonics = tectonics;
    params.sea_level_m = planet.sea_level_km() * 1000.0;
    const VoxelTerrainParams& voxels = planet.terrain().params();
    if (!voxels.fit_elevation_range) {
        params.lowest_relief_m = voxels.min_elevation_km * 1000.0;
        params.highest_relief_m = voxels.max_elevation_km * 1000.0;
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
                         std::shared_ptr<const DeepWaters> waters)
    : ball_(std::move(ball)),
      params_(params),
      tectonics_(params.tectonics),
      noise_(derive_seed(params.tectonics.seed, 101)),
      cave_x_(derive_seed(params.tectonics.seed, 111)),
      cave_y_(derive_seed(params.tectonics.seed, 112)),
      cave_z_(derive_seed(params.tectonics.seed, 113)),
      cave_regions_(derive_seed(params.tectonics.seed, 114)),
      surface_(std::move(surface)),
      waters_(std::move(waters)),
      max_under_(surface_ ? surface_->max_under_m() : 0.0) {
    require(max_under_ >= 0.0, "the surface's max_under_m must not be negative");
    require(params.tectonic_spacing_km > 0.0, "tectonic_spacing_km must be > 0");
    require(params.detail_wavelength_m > 0.0, "detail_wavelength_m must be > 0");
    require(params.detail_amplitude_m >= 0.0, "detail_amplitude_m must be >= 0");
    require(params.detail_gain >= 0.0 && params.detail_gain < 1.0, "detail_gain must be in [0, 1)");
    planet_radius_ = params.tectonics.planet_radius_km * 1000.0;
    sea_radius_ = planet_radius_;
    require(ball_.radius() > sea_radius_, "the ball must reach over the sea level");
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
    const DeepCaveParams& c = params.caves;
    require(c.depth_m >= 0.0 && std::isfinite(c.depth_m), "caves.depth_m must be >= 0");
    if (c.depth_m > 0.0) {
        require(c.wavelength_m > 0.0 && c.region_wavelength_m > 0.0 && c.entrance_wavelength_m > 0.0,
                "the caves' wavelengths must be > 0");
        require(c.radius >= 0.0 && c.chambers >= 0.0 && c.roof_m >= 0.0, "the caves' sizes must be >= 0");
        while (cave_level_ < kMaxChunkLevel && thickness(cave_level_ + 1) <= kCaveCellM) ++cave_level_;
    }
}

double DeepTerrain::cave_region(const Vec3& dir, NoiseCell* cell) const {
    // How far over the threshold, in a tenth of the field: the tunnels
    // narrow to nothing at the edges of a region.
    const DeepCaveParams& c = params_.caves;
    const Vec3 q = dir * (sea_radius_ / c.region_wavelength_m);
    const double field = cell ? cave_regions_(q, *cell) : cave_regions_(q);
    return std::clamp((field - c.region_threshold) / 0.1, 0.0, 1.0);
}

double DeepTerrain::cave_entrance(const Vec3& dir, NoiseCell* cell) const {
    const DeepCaveParams& c = params_.caves;
    const Vec3 q = dir * (sea_radius_ / c.entrance_wavelength_m) + Vec3{31.7, 5.3, -12.9};
    const double field = cell ? cave_regions_(q, *cell) : cave_regions_(q);
    return std::clamp((field - c.entrance_threshold) / 0.1, 0.0, 1.0);
}

bool DeepTerrain::caves_may_reach(const SphericalTri& tri) const {
    if (cave_level_ < 0) return false;
    // As the detail's bounds: the field at the middles of the triangle's
    // parts, as far as its slope takes it.
    const DeepCaveParams& c = params_.caves;
    const double frequency = sea_radius_ / c.region_wavelength_m;
    double reach = 0.0;
    double most = -std::numeric_limits<double>::infinity();
    const std::vector<SphericalTri> parts = subdivide(tri, 2);
    std::vector<Vec3> middles;
    for (const SphericalTri& part : parts) {
        const Vec3 middle = (part.a + part.b + part.c).normalized();
        for (const Vec3& v : {part.a, part.b, part.c}) reach = std::max(reach, angle_between(middle, v));
        most = std::max(most, cave_regions_(middle * frequency));
    }
    return most + kNoiseSlope * reach * frequency > c.region_threshold;
}

bool DeepTerrain::may_cave(Ground& g) const {
    if (!g.cave_known) {
        // Only under dry ground: none under the sea, a river or a lake.
        const bool dry = g.radius >= g.water && g.radius > sea_radius_;
        g.region = dry ? cave_region(g.dir, g.lattice ? &g.lattice->region : nullptr) : 0.0;
        g.entrance = g.region > 0.0 ? cave_entrance(g.dir, g.lattice ? &g.lattice->entrance : nullptr) : 0.0;
        g.cave_known = true;
    }
    return g.region > 0.0;
}

bool DeepTerrain::cave(double radius, double depth, Ground& g) const {
    const DeepCaveParams& c = params_.caves;
    if (!may_cave(g)) return false;
    // Under the roof (but at an entrance), and narrowing to nothing over the
    // last tenth of the depth.
    const double roof = c.roof_m > 0.0 ? std::clamp((depth - 0.5 * c.roof_m) / (0.5 * c.roof_m), 0.0, 1.0) : 1.0;
    const double open = std::max(roof, g.entrance) * std::clamp((c.depth_m - depth) / (0.1 * c.depth_m), 0.0, 1.0);
    if (open <= 0.0) return false;
    // Within a cube of the lattice, from the fields at its corners.
    const bool same_cube = radius > g.cube_low && radius < g.cube_high;
    if (same_cube && g.solid_cube) return false;
    const Vec3 q = g.dir * (radius / kCaveStepM);
    const double fx = std::floor(q.x), fy = std::floor(q.y), fz = std::floor(q.z);
    const std::array<std::int64_t, 3> cube{static_cast<std::int64_t>(fx), static_cast<std::int64_t>(fy),
                                           static_cast<std::int64_t>(fz)};
    if (!same_cube && cube != g.cube) {
        // The cube's state in the chunk's box, if it is in it: no need to
        // look at its corners again where it holds no tunnel.
        CaveLattice* l = g.lattice;
        constexpr std::int64_t side = CaveLattice::kSide;
        if (l != nullptr && !l->placed) {
            l->origin = {cube[0] - side / 2, cube[1] - side / 2, cube[2] - side / 2};
            l->fields.resize(static_cast<std::size_t>(side * side * side));
            l->known.assign(l->fields.size(), false);
            l->cubes.assign(l->fields.size(), 0);
            l->placed = true;
        }
        const std::int64_t a0 = cube[0] - (l ? l->origin[0] : 0), b0 = cube[1] - (l ? l->origin[1] : 0),
                           c0 = cube[2] - (l ? l->origin[2] : 0);
        const bool boxed = l != nullptr && a0 >= 0 && b0 >= 0 && c0 >= 0 && a0 + 1 < side && b0 + 1 < side &&
                           c0 + 1 < side;
        const std::size_t at0 = boxed ? static_cast<std::size_t>((c0 * side + b0) * side + a0) : 0;
        if (boxed && l->cubes[at0] == 1) {
            g.solid_cube = true;
        } else {
            for (int n = 0; n < 8; ++n) {
                const std::int64_t i = cube[0] + (n & 1), j = cube[1] + ((n >> 1) & 1), k = cube[2] + ((n >> 2) & 1);
                if (!boxed) {
                    g.corners[static_cast<std::size_t>(n)] = cave_fields(i, j, k);
                    continue;
                }
                const auto at = static_cast<std::size_t>(((k - l->origin[2]) * side + (j - l->origin[1])) * side +
                                                         (i - l->origin[0]));
                if (!l->known[at]) {
                    l->fields[at] = cave_fields(i, j, k);
                    l->known[at] = true;
                }
                g.corners[static_cast<std::size_t>(n)] = l->fields[at];
            }
            // The fields within are between their values at the corners:
            // none within the widest a tunnel may be there (in any column,
            // for the box), no tunnel.
            Vec3 low = g.corners[0], high = g.corners[0];
            for (const Vec3& corner : g.corners) {
                low = {std::min(low.x, corner.x), std::min(low.y, corner.y), std::min(low.z, corner.z)};
                high = {std::max(high.x, corner.x), std::max(high.y, corner.y), std::max(high.z, corner.z)};
            }
            const double widest = c.radius * (1.0 + c.chambers * std::max(0.0, high.z - 0.1));
            const double here = widest * g.region;
            g.solid_cube = low.x > here || high.x < -here || low.y > here || high.y < -here;
            if (boxed) {
                l->cubes[at0] = low.x > widest || high.x < -widest || low.y > widest || high.y < -widest ? 1 : 2;
            }
        }
        g.cube = cube;
        // Where the column goes into the cube and out of it (each axis's
        // slab), less a micrometre.
        double enter = 0.0, leave = std::numeric_limits<double>::infinity();
        if (!g.inverse_known) {
            g.inverse = {g.dir.x != 0.0 ? kCaveStepM / g.dir.x : 0.0, g.dir.y != 0.0 ? kCaveStepM / g.dir.y : 0.0,
                         g.dir.z != 0.0 ? kCaveStepM / g.dir.z : 0.0};
            g.inverse_known = true;
        }
        const double d[3] = {g.inverse.x, g.inverse.y, g.inverse.z};
        for (int a = 0; a < 3; ++a) {
            if (d[a] == 0.0) continue;
            const double r1 = static_cast<double>(cube[static_cast<std::size_t>(a)]) * d[a];
            const double r2 = static_cast<double>(cube[static_cast<std::size_t>(a)] + 1) * d[a];
            enter = std::max(enter, std::min(r1, r2));
            leave = std::min(leave, std::max(r1, r2));
        }
        g.cube_low = enter + 1e-6;
        g.cube_high = leave - 1e-6;
    }
    if (g.solid_cube) return false;
    const double u = q.x - fx, v = q.y - fy, w = q.z - fz;
    const auto& k = g.corners;
    const Vec3 f = ((k[0] * (1.0 - u) + k[1] * u) * (1.0 - v) + (k[2] * (1.0 - u) + k[3] * u) * v) * (1.0 - w) +
                   ((k[4] * (1.0 - u) + k[5] * u) * (1.0 - v) + (k[6] * (1.0 - u) + k[7] * u) * v) * w;
    const double width = c.radius * g.region * open * (1.0 + c.chambers * std::max(0.0, f.z - 0.1));
    return f.x * f.x + f.y * f.y < width * width;
}

Vec3 DeepTerrain::cave_fields(std::int64_t i, std::int64_t j, std::int64_t k) const {
    const Vec3 point{static_cast<double>(i), static_cast<double>(j), static_cast<double>(k)};
    return fbm3(cave_x_, cave_y_, cave_z_, point * (kCaveStepM / params_.caves.wavelength_m), kCaveOctaves, 2.0,
                kCaveGain);
}

bool DeepTerrain::in_cave(const Vec3& point, double depth_m, int level) const {
    if (level > cave_level_ || depth_m <= 0.0 || depth_m >= params_.caves.depth_m) return false;
    const Vec3 dir = point.normalized();
    const double plain = elevation(dir, level);
    Ground g;
    g.radius = planet_radius_ + plain;
    g.water = std::max(sea_radius_, planet_radius_ + water_level(dir, level));
    g.dir = dir;
    return cave(g.radius - depth_m, depth_m, g);
}

int DeepTerrain::detail_octaves(int level) const {
    require(level >= 0 && level <= kMaxChunkLevel, "level out of range [0, 26]");
    const double longest = params_.detail_wavelength_m / (2.0 * ball_.shell_thickness() * std::ldexp(1.0, level));
    if (!(longest >= 1.0) || params_.detail_amplitude_m == 0.0) return 0;
    return std::min(64, static_cast<int>(std::floor(std::log2(longest))) + 1);
}

double DeepTerrain::plate_relief(const Vec3& v, VertexValues& values) const {
    const VertexKey key{std::bit_cast<std::uint64_t>(v.x), std::bit_cast<std::uint64_t>(v.y),
                        std::bit_cast<std::uint64_t>(v.z)};
    const auto found = values.find(key);
    if (found != values.end()) return found->second;
    const double relief = std::clamp(tectonics_.sample(v).elevation_km * 1000.0, params_.lowest_relief_m,
                                     params_.highest_relief_m) -
                          params_.sea_level_m;
    values.emplace(key, relief);
    return relief;
}

double DeepTerrain::interpolate(const SphericalTri& t, const std::array<double, 3>& at, const Vec3& dir) {
    // The weights of the triangle's plane (SurfaceMesh::vertex_weights()).
    const double wa = std::max(0.0, dot(dir, cross(t.b, t.c)));
    const double wb = std::max(0.0, dot(dir, cross(t.c, t.a)));
    const double wc = std::max(0.0, dot(dir, cross(t.a, t.b)));
    const double sum = wa + wb + wc;
    if (!(sum > 0.0)) return at[0];
    return (wa * at[0] + wb * at[1] + wc * at[2]) / sum;
}

double DeepTerrain::interpolate(const SphericalTri& t, const Vec3& dir, VertexValues& values) const {
    return interpolate(t, {plate_relief(t.a, values), plate_relief(t.b, values), plate_relief(t.c, values)}, dir);
}

SphericalTri DeepTerrain::tectonic_triangle(SphericalTri tri, int depth, const Vec3& dir) const {
    for (int d = depth; d < tectonic_depth_; ++d) {
        // As DeepBall::locate(): child 0 is on b's side of the plane through m and a.
        const auto [c0, c1] = tri.bisect();
        tri = fine_triple(c0.a, tri.a, dir) >= 0.0 ? c0 : c1;
    }
    return tri;
}

double DeepTerrain::detail(const Vec3& dir, int octaves) const {
    double sum = 0.0;
    double amplitude = params_.detail_amplitude_m;
    double frequency = sea_radius_ / params_.detail_wavelength_m;  // lattice units per unit of direction
    for (int k = 0; k < octaves; ++k) {
        sum += amplitude * noise_(dir * frequency + octave_shift(k));
        amplitude *= params_.detail_gain;
        frequency *= 2.0;
    }
    return sum;
}

double DeepTerrain::detail(const Vec3& dir, int octaves, DetailCells& cells) const {
    // As detail(), each octave's noise taken with its cell.
    double sum = 0.0;
    double amplitude = params_.detail_amplitude_m;
    double frequency = sea_radius_ / params_.detail_wavelength_m;
    for (int k = 0; k < octaves; ++k) {
        sum += amplitude * noise_(dir * frequency + octave_shift(k), cells[static_cast<std::size_t>(k)]);
        amplitude *= params_.detail_gain;
        frequency *= 2.0;
    }
    return sum;
}

double DeepTerrain::elevation(const Vec3& dir, int level) const {
    const int octaves = detail_octaves(level);
    const int base = octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir);
    VertexValues values;
    const double plain = interpolate(tectonic_triangle(base_triangle(base), 0, dir), dir, values) + detail(dir, octaves);
    return ground_of(dir, plain, level, waters_near(dir, level)).radius - planet_radius_;
}

double DeepTerrain::water_level(const Vec3& dir, int level) const {
    const int octaves = detail_octaves(level);
    const int base = octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir);
    VertexValues values;
    const double plain = interpolate(tectonic_triangle(base_triangle(base), 0, dir), dir, values) + detail(dir, octaves);
    const Ground g = ground_of(dir, plain, level, waters_near(dir, level));
    return g.water - planet_radius_;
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
        const DeepWaters::Shape shape = waters_->shape(dir, elevation_m, thickness(level), near, warp_cells);
        g.radius = planet_radius_ + shape.ground_m;
        g.water = std::max(sea_radius_, planet_radius_ + shape.water_m);
    }
    return g;
}

std::pair<double, double> DeepTerrain::elevation_range(const ChunkBounds& b) const {
    require(ball_.is_chunk(b.key), "elevation_range: not a chunk of the ball");
    const int t = b.key.triangle_depth();
    VertexValues values;

    // The plates' part: linear within each triangle of tectonic_depth().
    double low = 0.0;
    double high = 0.0;
    if (t >= tectonic_depth_) {
        const SphericalTri outer = walk(b.key.base, tectonic_depth_, b.key.path >> (t - tectonic_depth_));
        low = std::numeric_limits<double>::infinity();
        high = -low;
        for (const Vec3& corner : {b.tri.a, b.tri.b, b.tri.c}) {
            const double v = interpolate(outer, corner, values);
            low = std::min(low, v);
            high = std::max(high, v);
        }
    } else if (tectonic_depth_ - t <= 6) {
        low = std::numeric_limits<double>::infinity();
        high = -low;
        for (const SphericalTri& inner : subdivide(b.tri, tectonic_depth_ - t)) {
            for (const Vec3& v : {inner.a, inner.b, inner.c}) {
                const double relief = plate_relief(v, values);
                low = std::min(low, relief);
                high = std::max(high, relief);
            }
        }
    } else {
        std::tie(low, high) = tectonic_range_;
    }

    // The detail: each octave between its values at the middles of the
    // chunk's triangles kDetailSampleDepth finer, as far as its slope takes
    // it from the nearest of them, and never past its bound.
    const std::vector<SphericalTri> parts = subdivide(b.tri, kDetailSampleDepth);
    std::vector<Vec3> middles;
    middles.reserve(parts.size());
    double reach = 0.0;  // from a part's middle to its corners, and so to any of its points
    for (const SphericalTri& part : parts) {
        const Vec3 middle = (part.a + part.b + part.c).normalized();
        for (const Vec3& v : {part.a, part.b, part.c}) reach = std::max(reach, angle_between(middle, v));
        middles.push_back(middle);
    }
    double amplitude = params_.detail_amplitude_m;
    double frequency = sea_radius_ / params_.detail_wavelength_m;
    const int octaves = detail_octaves(b.key.level);
    for (int k = 0; k < octaves; ++k) {
        double least = std::numeric_limits<double>::infinity();
        double most = -least;
        for (const Vec3& m : middles) {
            const double value = amplitude * noise_(m * frequency + octave_shift(k));
            least = std::min(least, value);
            most = std::max(most, value);
        }
        const double change = amplitude * std::min(2.0 * kNoiseBound, kNoiseSlope * reach * frequency);
        low += std::max(least - change, -amplitude * kNoiseBound);
        high += std::min(most + change, amplitude * kNoiseBound);
        amplitude *= params_.detail_gain;
        frequency *= 2.0;
    }
    // The waters: how low they cut, how high they raise the ground or stand.
    if (waters_) {
        const Vec3 centre = (b.tri.a + b.tri.b + b.tri.c).normalized();
        double angle = 0.0;
        for (const Vec3& v : {b.tri.a, b.tri.b, b.tri.c}) angle = std::max(angle, angle_between(centre, v));
        std::vector<std::uint32_t> near;
        waters_->near(centre, angle, thickness(b.key.level), near);
        const auto [cut, raise] = waters_->range(centre, angle, near, thickness(b.key.level));
        low = std::min(low, cut);
        high = std::max(high, raise);
    }
    return {low, high};
}

std::optional<DeepMaterial> DeepTerrain::uniform_material(const ChunkBounds& b) const {
    const auto [low, high] = elevation_range(b);
    // A cell holds what is at its middle, which is within the chunk's radii;
    // under the layers at the top of the ground, rock.
    // (A cell is no thicker than its chunk: by the centre, where the bands
    // are thin, much less than its level's.)
    double layers = surface_ ? std::min(thickness(b.key.level), b.r_outer - b.r_inner) + max_under_ : 0.0;
    // The caves, in the levels and regions with them.
    if (b.key.level <= cave_level_ && b.r_outer > planet_radius_ + low - params_.caves.depth_m &&
        caves_may_reach(b.tri)) {
        layers = std::max(layers, params_.caves.depth_m);
    }
    if (b.r_outer <= planet_radius_ + low - layers) return DeepMaterial::Rock;
    if (b.r_inner >= planet_radius_ + high) {
        if (b.r_inner >= sea_radius_) return DeepMaterial::Air;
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

ChunkCells DeepTerrain::generate(const ChunkGeometry& g, ChunkHalo* halo) const {
    require(ball_.is_chunk(g.key), "generate: not a chunk of the ball");
    const ChunkKey& key = g.key;
    const int t = key.triangle_depth();
    const int cd = key.cell_depth();
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const int octaves = detail_octaves(key.level);
    const std::optional<DeepMaterial> known = halo ? std::nullopt : uniform_material(ball_.bounds(key));
    if (known) {
        ChunkCells out;
        out.key = key;
        out.uniform = static_cast<std::uint8_t>(*known);
        return out;
    }
    VertexValues values;

    // The triangles of tectonic_depth() the columns lie in, and the plates'
    // relief at their corners.
    std::vector<SphericalTri> outer;
    if (t >= tectonic_depth_) {
        outer.push_back(walk(key.base, tectonic_depth_, key.path >> (t - tectonic_depth_)));
    } else if (cd >= tectonic_depth_) {
        outer = subdivide(g.tri, tectonic_depth_ - t);
    }
    std::vector<std::array<double, 3>> corners(outer.size());
    for (std::size_t i = 0; i < outer.size(); ++i) {
        corners[i] = {plate_relief(outer[i].a, values), plate_relief(outer[i].b, values),
                      plate_relief(outer[i].c, values)};
    }

    ChunkCells out;
    out.key = key;
    const std::uint32_t layers = g.layers();
    out.cells.resize(static_cast<std::size_t>(layers) * columns);
    // The middles of the cells over and under the chunk: in the next band,
    // as thick as its own; none outside the ball or under the centre.
    const std::uint64_t thick = std::uint64_t{1} << key.level;
    const auto [band_first, band_end] = ball_.band(key.depth);
    const std::uint64_t over_end = std::min<std::uint64_t>(
        g.end_shell + thick, g.end_shell < band_end ? std::uint64_t{band_end} : std::uint64_t{ball_.num_shells()});
    const bool outside = g.end_shell >= ball_.num_shells();
    const double over = outside ? 0.0
                                : 0.5 * (ball_.boundary(g.end_shell) +
                                         ball_.boundary(static_cast<std::uint32_t>(over_end)));
    const std::uint32_t under_first = g.first_shell > thick ? g.first_shell - static_cast<std::uint32_t>(thick) : 0;
    const double under = 0.5 * (ball_.boundary(under_first) + ball_.boundary(g.first_shell));
    (void)band_first;
    const double thick_m = thickness(key.level);
    const bool caves = key.level <= cave_level_;
    const double over_m = outside ? 0.0 : ball_.boundary(static_cast<std::uint32_t>(over_end)) - ball_.boundary(g.end_shell);
    const double under_m = ball_.boundary(g.first_shell) - ball_.boundary(under_first);
    // The waters near the chunk and the columns across its edges.
    std::vector<std::uint32_t> near;
    if (waters_) {
        const Vec3 centre = (g.tri.a + g.tri.b + g.tri.c).normalized();
        double angle = 0.0;
        for (const Vec3& v : {g.tri.a, g.tri.b, g.tri.c}) angle = std::max(angle, angle_between(centre, v));
        waters_->near(centre, 1.25 * angle, thick_m, near);
    }
    CaveLattice lattice;
    DetailCells detail_cells;
    DeepWaters::WarpCells warp_cells;
    if (halo != nullptr) {
        halo->above.assign(columns, static_cast<std::uint8_t>(DeepMaterial::Air));
        halo->below.assign(g.first_shell == 0 ? 0 : columns, 0);
    }
    for (std::uint32_t j = 0; j < columns; ++j) {
        const SphericalTri& column = g.columns[j];
        const Vec3 dir = (column.a + column.b + column.c).normalized();
        double plates = 0.0;
        if (!outer.empty()) {
            const std::size_t i = t >= tectonic_depth_ ? 0 : j >> (cd - tectonic_depth_);
            plates = interpolate(outer[i], corners[i], dir);
        } else {
            plates = interpolate(tectonic_triangle(column, cd, dir), dir, values);
        }
        Ground ground = ground_of(dir, plates + detail(dir, octaves, detail_cells), key.level, near, &warp_cells);
        ground.lattice = &lattice;
        const bool column_caves = caves && may_cave(ground);
        // Up the column (a cube's fields are kept from one cell to the next).
        if (halo != nullptr && !halo->below.empty()) {
            halo->below[j] = static_cast<std::uint8_t>(at(under, ground, under_m, column_caves));
        }
        for (std::uint32_t l = 0; l < layers; ++l) {
            const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
            out.cells[static_cast<std::size_t>(l) * columns + j] =
                static_cast<std::uint8_t>(at(middle, ground, g.radii[l + 1] - g.radii[l], column_caves));
        }
        if (halo != nullptr && !outside) {
            halo->above[j] = static_cast<std::uint8_t>(at(over, ground, over_m, column_caves));
        }
    }
    if (halo != nullptr) {
        // Across the chunk's edges, each column as its own chunk has it.
        const ChunkTopology& topology = chunk_topology(cd - t);
        halo->across.clear();
        halo->sides.resize(topology.borders.size() * layers);
        for (std::size_t i = 0; i < topology.borders.size(); ++i) {
            const auto [j, e] = topology.borders[i];
            // As cell_across(): half as far past the edge as the column's
            // middle is inside it.
            const SphericalTri& column = g.columns[j];
            const auto [u, v] = column.edge(e);
            const Vec3 on = (u + v).normalized();
            const Vec3 point = (on + (on - column.vertex_centroid()) * 0.5).normalized();
            auto [across, ground_across] =
                ground_at(point, key, g.first_shell, values, &near, &detail_cells, &warp_cells);
            ground_across.lattice = &lattice;
            const bool across_caves = caves && may_cave(ground_across);
            halo->across.push_back(across);
            for (std::uint32_t l = 0; l < layers; ++l) {
                const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
                halo->sides[i * layers + l] =
                    static_cast<std::uint8_t>(at(middle, ground_across, g.radii[l + 1] - g.radii[l], across_caves));
            }
        }
    }
    out.compact();
    return out;
}

DeepMaterial DeepTerrain::material(const ChunkCell& cell) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    return material(cell, values, walk, lattice);
}

std::vector<DeepMaterial> DeepTerrain::materials(std::span<const ChunkCell> cells) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    std::vector<DeepMaterial> out;
    out.reserve(cells.size());
    for (const ChunkCell& cell : cells) out.push_back(material(cell, values, walk, lattice));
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
        // As walk(): bit d of the path from the top picks the child.
        const auto [c0, c1] = w.tris.back().bisect();
        w.tris.push_back(((path >> (depth - 1 - d)) & 1u) != 0 ? c1 : c0);
    }
    w.depth = depth;
    w.path = path;
    return w.tris.back();
}

DeepMaterial DeepTerrain::material(const ChunkCell& cell, VertexValues& values, Walk& walk,
                                   CaveLattice& lattice) const {
    Ground surface = ground(cell, values, walk);
    surface.lattice = &lattice;
    const ChunkKey& key = cell.key;
    const DeepCellId first = ball_.first_cell(cell);
    const std::uint32_t band_end = ball_.band(key.depth).second;
    const std::uint64_t chunk_end = ball_.band(key.depth).first +
                                    (std::uint64_t{key.group} + 1) * (std::uint64_t{kChunkLayers} << key.level);
    const auto top = static_cast<std::uint32_t>(
        std::min({std::uint64_t{first.shell} + (std::uint64_t{1} << key.level), chunk_end, std::uint64_t{band_end}}));
    return at(0.5 * (ball_.boundary(first.shell) + ball_.boundary(top)), surface,
              ball_.boundary(top) - ball_.boundary(first.shell), key.level <= cave_level_);
}

std::pair<ChunkCell, DeepTerrain::Ground> DeepTerrain::ground_at(const Vec3& dir, const ChunkKey& like, std::uint32_t shell,
                                                    VertexValues& values,
                                                    const std::vector<std::uint32_t>* near,
                                                    DetailCells* cells, DeepWaters::WarpCells* warp_cells) const {
    const int cd = like.cell_depth();
    DeepCellId id;
    id.base = static_cast<std::uint8_t>(octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir));
    id.depth = like.depth;
    id.shell = shell;
    SphericalTri tri = base_triangle(id.base);
    SphericalTri plates_tri = tri;
    for (int d = 0; d < cd; ++d) {
        if (d == tectonic_depth_) plates_tri = tri;
        const auto [c0, c1] = tri.bisect();
        const bool first = fine_triple(c0.a, tri.a, dir) >= 0.0;
        id.path = (id.path << 1) | (first ? 0u : 1u);
        tri = first ? c0 : c1;
    }
    if (cd == tectonic_depth_) plates_tri = tri;
    id.path <<= like.depth - cd;
    const ChunkCell cell = ball_.cell_of(id, like.level);
    // As ground(), from the triangles the walk went through.
    const Vec3 centre = (tri.a + tri.b + tri.c).normalized();
    const double plates = cd >= tectonic_depth_ ? interpolate(plates_tri, centre, values)
                                                : interpolate(tectonic_triangle(tri, cd, centre), centre, values);
    const double elevation = cells ? plates + detail(centre, detail_octaves(like.level), *cells)
                                   : plates + detail(centre, detail_octaves(like.level));
    return {cell, near ? ground_of(centre, elevation, like.level, *near, warp_cells)
                       : ground_of(centre, elevation, like.level, waters_near(centre, like.level))};
}

DeepTerrain::Ground DeepTerrain::ground(const ChunkCell& cell, VertexValues& values, Walk& walk) const {
    require(ball_.is_chunk_cell(cell), "material: not a cell of a chunk of the ball");
    const ChunkKey& key = cell.key;
    const int cd = key.cell_depth();
    const DeepCellId first = ball_.first_cell(cell);
    const std::uint64_t path = first.path >> (key.depth - cd);
    // As generate(): the column's triangle, and the plates' one it lies in,
    // walked by the same bisections.
    const SphericalTri column = walk_to(walk, key.base, cd, path);
    const Vec3 dir = (column.a + column.b + column.c).normalized();
    double plates = 0.0;
    if (cd >= tectonic_depth_) {
        plates = interpolate(SphericalTri(walk.tris[static_cast<std::size_t>(tectonic_depth_)]), dir, values);
    } else {
        plates = interpolate(tectonic_triangle(column, cd, dir), dir, values);
    }
    return ground_of(dir, plates + detail(dir, detail_octaves(key.level), walk.cells), key.level,
                     waters_near(dir, key.level));
}

}  // namespace sphorex::terrain
