// The caves (see the top of deep_caves.hpp): their
// regions and entrances, and the tunnels, from the fields at the points of
// their lattice.
#include "sphorex/terrain/deep_caves.hpp"
#include "../detail.hpp"
#include "triangle_parts.hpp"

#include "sphorex/deep_ball.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace sphorex::terrain {

namespace {

/// How wide a tunnel is, for its width in the fields and their wavelength: of
/// 0.045 and 80 m, some 6 m.
constexpr double kWideM = 1.67;

constexpr detail::Require require{"DeepCaves"};

/// The caves' fields: fbm3() of these octaves.
constexpr int kCaveOctaves = 2;
constexpr double kCaveGain = 0.4;

}  // namespace

DeepCaves::DeepCaves(const DeepCaveParams& params, std::uint64_t seed, double sea_radius_m, double finest_m)
    : params_(params),
      sea_radius_(sea_radius_m),
      x_(derive_seed(seed, 111)),
      y_(derive_seed(seed, 112)),
      z_(derive_seed(seed, 113)),
      regions_(derive_seed(seed, 114)) {
    const DeepCaveParams& c = params;
    require(c.depth_m >= 0.0 && std::isfinite(c.depth_m), "caves.depth_m must be >= 0");
    if (c.depth_m > 0.0) {
        require(c.wavelength_m > 0.0 && c.region_wavelength_m > 0.0 && c.entrance_wavelength_m > 0.0,
                "the caves' wavelengths must be > 0");
        require(c.radius >= 0.0 && c.chambers >= 0.0 && c.roof_m >= 0.0, "the caves' sizes must be >= 0");
        while (level_ < kMaxChunkLevel && std::ldexp(finest_m, level_ + 1) <= kCellM) ++level_;
    }
}

double DeepCaves::region(const Vec3& dir, NoiseCell* cell) const {
    // How far over the threshold, in a tenth of the field: the tunnels
    // narrow to nothing at the edges of a region.
    const DeepCaveParams& c = params_;
    const Vec3 q = dir * (sea_radius_ / c.region_wavelength_m);
    const double field = cell ? regions_(q, *cell) : regions_(q);
    return std::clamp((field - c.region_threshold) / 0.1, 0.0, 1.0);
}

double DeepCaves::entrance(const Vec3& dir, NoiseCell* cell) const {
    const DeepCaveParams& c = params_;
    const Vec3 q = dir * (sea_radius_ / c.entrance_wavelength_m) + Vec3{31.7, 5.3, -12.9};
    const double field = cell ? regions_(q, *cell) : regions_(q);
    return std::clamp((field - c.entrance_threshold) / 0.1, 0.0, 1.0);
}

bool DeepCaves::may_reach(const SphericalTri& tri) const {
    if (level_ < 0) return false;
    // As the detail's bounds: the field at the middles of the triangle's
    // parts, as far as its slope takes it.
    const DeepCaveParams& c = params_;
    const double frequency = sea_radius_ / c.region_wavelength_m;
    const Middles middles = middles_of(tri, 2);
    double most = -std::numeric_limits<double>::infinity();
    for (const Vec3& middle : middles.points) most = std::max(most, regions_(middle * frequency));
    return most + kNoiseSlope * middles.reach * frequency > c.region_threshold;
}

bool DeepCaves::may_hold(Column& column, const Vec3& dir, bool dry) const {
    if (!column.known) {
        Lattice* l = column.lattice;
        column.region = dry ? region(dir, l ? &l->region : nullptr) : 0.0;
        column.entrance = column.region > 0.0 ? entrance(dir, l ? &l->entrance : nullptr) : 0.0;
        column.known = true;
    }
    return column.region > 0.0;
}

void DeepCaves::Lattice::place(const Cube& cube) {
    if (placed) return;
    origin = {cube[0] - kSide / 2, cube[1] - kSide / 2, cube[2] - kSide / 2};
    fields.resize(static_cast<std::size_t>(kSide * kSide * kSide));
    known.assign(fields.size(), false);
    cubes.assign(fields.size(), 0);
    placed = true;
}

std::ptrdiff_t DeepCaves::Lattice::cube_at(const Cube& cube) const {
    const std::int64_t a = cube[0] - origin[0], b = cube[1] - origin[1], c = cube[2] - origin[2];
    // All its corners in the box.
    if (a < 0 || b < 0 || c < 0 || a + 1 >= kSide || b + 1 >= kSide || c + 1 >= kSide) return -1;
    return static_cast<std::ptrdiff_t>((c * kSide + b) * kSide + a);
}

void DeepCaves::Column::cross(const Cube& at, const Vec3& dir) {
    // Where the column goes into the cube and out of it (each axis's slab),
    // less a micrometre.
    if (!inverse_known) {
        inverse = {dir.x != 0.0 ? kStepM / dir.x : 0.0, dir.y != 0.0 ? kStepM / dir.y : 0.0,
                   dir.z != 0.0 ? kStepM / dir.z : 0.0};
        inverse_known = true;
    }
    double enter = 0.0, leave = std::numeric_limits<double>::infinity();
    const double d[3] = {inverse.x, inverse.y, inverse.z};
    for (int a = 0; a < 3; ++a) {
        if (d[a] == 0.0) continue;
        const double r1 = static_cast<double>(at[static_cast<std::size_t>(a)]) * d[a];
        const double r2 = static_cast<double>(at[static_cast<std::size_t>(a)] + 1) * d[a];
        enter = std::max(enter, std::min(r1, r2));
        leave = std::min(leave, std::max(r1, r2));
    }
    cube = at;
    cube_low = enter + 1e-6;
    cube_high = leave - 1e-6;
}

void DeepCaves::cube_corners(const Cube& cube, Lattice* lattice, std::array<Vec3, 8>& corners) const {
    constexpr std::int64_t side = Lattice::kSide;
    for (int n = 0; n < 8; ++n) {
        const std::int64_t i = cube[0] + (n & 1), j = cube[1] + ((n >> 1) & 1), k = cube[2] + ((n >> 2) & 1);
        Vec3& corner = corners[static_cast<std::size_t>(n)];
        if (lattice == nullptr) {
            corner = fields(i, j, k);
            continue;
        }
        const std::array<std::int64_t, 3>& o = lattice->origin;
        const auto at = static_cast<std::size_t>(((k - o[2]) * side + (j - o[1])) * side + (i - o[0]));
        if (!lattice->known[at]) {
            lattice->fields[at] = fields(i, j, k);
            lattice->known[at] = true;
        }
        corner = lattice->fields[at];
    }
}

void DeepCaves::enter_cube(Column& column, const Vec3& dir, const Cube& cube) const {
    const DeepCaveParams& c = params_;
    // The cube's state in the chunk's box, if it is in it: no need to look
    // at its corners again where it holds no tunnel.
    Lattice* l = column.lattice;
    if (l != nullptr) l->place(cube);
    const std::ptrdiff_t at = l != nullptr ? l->cube_at(cube) : -1;
    if (at >= 0 && l->cubes[static_cast<std::size_t>(at)] == 1) {
        column.solid_cube = true;
    } else {
        cube_corners(cube, at >= 0 ? l : nullptr, column.corners);
        // The fields within are between their values at the corners: none
        // within the widest a tunnel may be there (in any column, for the
        // box), no tunnel.
        Vec3 low = column.corners[0], high = column.corners[0];
        for (const Vec3& corner : column.corners) {
            low = {std::min(low.x, corner.x), std::min(low.y, corner.y), std::min(low.z, corner.z)};
            high = {std::max(high.x, corner.x), std::max(high.y, corner.y), std::max(high.z, corner.z)};
        }
        const auto clear_of = [&](double width) {
            return low.x > width || high.x < -width || low.y > width || high.y < -width;
        };
        const double widest = c.radius * (1.0 + c.chambers * std::max(0.0, high.z - 0.1));
        column.solid_cube = clear_of(widest * column.region);
        if (at >= 0) l->cubes[static_cast<std::size_t>(at)] = clear_of(widest) ? 1 : 2;
    }
    column.cross(cube, dir);
}

bool DeepCaves::inside(Column& column, const Vec3& dir, bool dry, double radius, double depth) const {
    const DeepCaveParams& c = params_;
    if (!may_hold(column, dir, dry)) return false;
    // Under the roof (but at an entrance), and narrowing to nothing over the
    // last tenth of the depth.
    const double roof = c.roof_m > 0.0 ? std::clamp((depth - 0.5 * c.roof_m) / (0.5 * c.roof_m), 0.0, 1.0) : 1.0;
    const double open =
        std::max(roof, column.entrance) * std::clamp((c.depth_m - depth) / (0.1 * c.depth_m), 0.0, 1.0);
    if (open <= 0.0) return false;
    // Within a cube of the lattice, from the fields at its corners.
    const bool same_cube = radius > column.cube_low && radius < column.cube_high;
    if (same_cube && column.solid_cube) return false;
    const Vec3 q = dir * (radius / kStepM);
    const double fx = std::floor(q.x), fy = std::floor(q.y), fz = std::floor(q.z);
    const Cube cube{static_cast<std::int64_t>(fx), static_cast<std::int64_t>(fy), static_cast<std::int64_t>(fz)};
    if (!same_cube && cube != column.cube) enter_cube(column, dir, cube);
    if (column.solid_cube) return false;
    const double u = q.x - fx, v = q.y - fy, w = q.z - fz;
    const auto& k = column.corners;
    const Vec3 f = ((k[0] * (1.0 - u) + k[1] * u) * (1.0 - v) + (k[2] * (1.0 - u) + k[3] * u) * v) * (1.0 - w) +
                   ((k[4] * (1.0 - u) + k[5] * u) * (1.0 - v) + (k[6] * (1.0 - u) + k[7] * u) * v) * w;
    const double width = c.radius * column.region * open * (1.0 + c.chambers * std::max(0.0, f.z - 0.1));
    if (f.x * f.x + f.y * f.y >= width * width) return false;
    column.tunnel_m = kWideM * width * c.wavelength_m;
    return true;
}

Vec3 DeepCaves::fields(std::int64_t i, std::int64_t j, std::int64_t k) const {
    const Vec3 point{static_cast<double>(i), static_cast<double>(j), static_cast<double>(k)};
    return fbm3(x_, y_, z_, point * (kStepM / params_.wavelength_m), kCaveOctaves, 2.0,
                kCaveGain);
}

}  // namespace sphorex::terrain
