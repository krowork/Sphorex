// The caves of a DeepTerrain (see the top of deep_terrain.hpp): their
// regions and entrances, and the tunnels, from the fields at the points of
// their lattice.
#include "sphorex/terrain/deep_terrain.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace sphorex::terrain {

namespace {

/// The caves' fields: fbm3() of these octaves.
constexpr int kCaveOctaves = 2;
constexpr double kCaveGain = 0.4;

}  // namespace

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
    const Middles middles = middles_of(tri, 2);
    double most = -std::numeric_limits<double>::infinity();
    for (const Vec3& middle : middles.points) most = std::max(most, cave_regions_(middle * frequency));
    return most + kNoiseSlope * middles.reach * frequency > c.region_threshold;
}

bool DeepTerrain::may_cave(Ground& g) const {
    if (!g.cave.known) {
        // Only under dry ground: none under the sea, a river or a lake.
        const bool dry = g.radius >= g.water && g.radius > sea_radius_;
        CaveLattice* l = g.cave.lattice;
        g.cave.region = dry ? cave_region(g.dir, l ? &l->region : nullptr) : 0.0;
        g.cave.entrance = g.cave.region > 0.0 ? cave_entrance(g.dir, l ? &l->entrance : nullptr) : 0.0;
        g.cave.known = true;
    }
    return g.cave.region > 0.0;
}

bool DeepTerrain::cave(double radius, double depth, Ground& g) const {
    const DeepCaveParams& c = params_.caves;
    if (!may_cave(g)) return false;
    // Under the roof (but at an entrance), and narrowing to nothing over the
    // last tenth of the depth.
    const double roof = c.roof_m > 0.0 ? std::clamp((depth - 0.5 * c.roof_m) / (0.5 * c.roof_m), 0.0, 1.0) : 1.0;
    const double open =
        std::max(roof, g.cave.entrance) * std::clamp((c.depth_m - depth) / (0.1 * c.depth_m), 0.0, 1.0);
    if (open <= 0.0) return false;
    // Within a cube of the lattice, from the fields at its corners.
    const bool same_cube = radius > g.cave.cube_low && radius < g.cave.cube_high;
    if (same_cube && g.cave.solid_cube) return false;
    const Vec3 q = g.dir * (radius / kCaveStepM);
    const double fx = std::floor(q.x), fy = std::floor(q.y), fz = std::floor(q.z);
    const std::array<std::int64_t, 3> cube{static_cast<std::int64_t>(fx), static_cast<std::int64_t>(fy),
                                           static_cast<std::int64_t>(fz)};
    if (!same_cube && cube != g.cave.cube) {
        // The cube's state in the chunk's box, if it is in it: no need to
        // look at its corners again where it holds no tunnel.
        CaveLattice* l = g.cave.lattice;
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
            g.cave.solid_cube = true;
        } else {
            for (int n = 0; n < 8; ++n) {
                const std::int64_t i = cube[0] + (n & 1), j = cube[1] + ((n >> 1) & 1), k = cube[2] + ((n >> 2) & 1);
                if (!boxed) {
                    g.cave.corners[static_cast<std::size_t>(n)] = cave_fields(i, j, k);
                    continue;
                }
                const auto at = static_cast<std::size_t>(((k - l->origin[2]) * side + (j - l->origin[1])) * side +
                                                         (i - l->origin[0]));
                if (!l->known[at]) {
                    l->fields[at] = cave_fields(i, j, k);
                    l->known[at] = true;
                }
                g.cave.corners[static_cast<std::size_t>(n)] = l->fields[at];
            }
            // The fields within are between their values at the corners:
            // none within the widest a tunnel may be there (in any column,
            // for the box), no tunnel.
            Vec3 low = g.cave.corners[0], high = g.cave.corners[0];
            for (const Vec3& corner : g.cave.corners) {
                low = {std::min(low.x, corner.x), std::min(low.y, corner.y), std::min(low.z, corner.z)};
                high = {std::max(high.x, corner.x), std::max(high.y, corner.y), std::max(high.z, corner.z)};
            }
            const double widest = c.radius * (1.0 + c.chambers * std::max(0.0, high.z - 0.1));
            const double here = widest * g.cave.region;
            g.cave.solid_cube = low.x > here || high.x < -here || low.y > here || high.y < -here;
            if (boxed) {
                l->cubes[at0] = low.x > widest || high.x < -widest || low.y > widest || high.y < -widest ? 1 : 2;
            }
        }
        g.cave.cube = cube;
        // Where the column goes into the cube and out of it (each axis's
        // slab), less a micrometre.
        double enter = 0.0, leave = std::numeric_limits<double>::infinity();
        if (!g.cave.inverse_known) {
            g.cave.inverse = {g.dir.x != 0.0 ? kCaveStepM / g.dir.x : 0.0, g.dir.y != 0.0 ? kCaveStepM / g.dir.y : 0.0,
                         g.dir.z != 0.0 ? kCaveStepM / g.dir.z : 0.0};
            g.cave.inverse_known = true;
        }
        const double d[3] = {g.cave.inverse.x, g.cave.inverse.y, g.cave.inverse.z};
        for (int a = 0; a < 3; ++a) {
            if (d[a] == 0.0) continue;
            const double r1 = static_cast<double>(cube[static_cast<std::size_t>(a)]) * d[a];
            const double r2 = static_cast<double>(cube[static_cast<std::size_t>(a)] + 1) * d[a];
            enter = std::max(enter, std::min(r1, r2));
            leave = std::min(leave, std::max(r1, r2));
        }
        g.cave.cube_low = enter + 1e-6;
        g.cave.cube_high = leave - 1e-6;
    }
    if (g.cave.solid_cube) return false;
    const double u = q.x - fx, v = q.y - fy, w = q.z - fz;
    const auto& k = g.cave.corners;
    const Vec3 f = ((k[0] * (1.0 - u) + k[1] * u) * (1.0 - v) + (k[2] * (1.0 - u) + k[3] * u) * v) * (1.0 - w) +
                   ((k[4] * (1.0 - u) + k[5] * u) * (1.0 - v) + (k[6] * (1.0 - u) + k[7] * u) * v) * w;
    const double width = c.radius * g.cave.region * open * (1.0 + c.chambers * std::max(0.0, f.z - 0.1));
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

}  // namespace sphorex::terrain
