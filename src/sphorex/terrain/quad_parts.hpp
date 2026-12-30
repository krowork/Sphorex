// The middles of a quad's parts, where the bounds of what noise makes of
// a chunk start from (not part of the public headers).
#pragma once

#include "sphorex/math_geo.hpp"
#include "sphorex/quad_grid.hpp"

#include <algorithm>
#include <vector>

namespace sphorex::terrain {

/// The middles of the quads `depth` (even) depths finer than one within it,
/// and the most any point of a part is from its middle (rad).
struct Middles {
    std::vector<Vec3> points;
    double reach = 0.0;
};

inline Middles middles_of(const SphericalQuad& quad, int depth) {
    Middles out;
    const auto visit = [&](const auto& self, const SphericalQuad& part, int left) -> void {
        if (left > 0) {
            for (const SphericalQuad& quarter : part.quarters()) self(self, quarter, left - 2);
            return;
        }
        const Vec3 middle = part.middle();
        for (const Vec3& v : part.at) out.reach = std::max(out.reach, angle_between(middle, v));
        out.points.push_back(middle);
    };
    visit(visit, quad, depth);
    return out;
}

}  // namespace sphorex::terrain
