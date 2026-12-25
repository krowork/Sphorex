// The middles of a triangle's parts, where the bounds of what noise makes of
// a chunk start from (not part of the public headers).
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <vector>

namespace sphorex::terrain {

/// The middles of a triangle's parts `depth` depths finer, and the most
/// any point of a part is from its middle (rad).
struct Middles {
    std::vector<Vec3> points;
    double reach = 0.0;
};

inline Middles middles_of(const SphericalTri& tri, int depth) {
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

}  // namespace sphorex::terrain
