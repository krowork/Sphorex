// Sphorex procgen — the triangles of a depth near a direction.
#pragma once

#include "sphorex/cell_id.hpp"
#include "sphorex/deep_ball.hpp"
#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sphorex::procgen::detail {

struct PathTriangle {
    std::uint64_t path = 0;
    std::uint8_t base = 0;
    SphericalTri tri;
};

/// Every triangle of `depth` bisections that reaches within `reach` (a chord
/// of the unit sphere) of a direction, and maybe some just out of it, by base
/// and path.
inline std::vector<PathTriangle> triangles_near(const Vec3& dir, double reach, int depth) {
    std::vector<PathTriangle> out;
    const auto visit = [&](const auto& self, const SphericalTri& t, std::uint8_t base, std::uint64_t path, int d) -> void {
        const Vec3 middle = (t.a + t.b + t.c).normalized();
        const double far = reach + std::sqrt(std::max({(t.a - middle).length_squared(), (t.b - middle).length_squared(),
                                                       (t.c - middle).length_squared()}));
        if ((dir - middle).length_squared() > far * far) return;
        if (d == depth) {
            out.push_back({path, base, t});
            return;
        }
        const auto [c0, c1] = t.bisect();
        self(self, c0, base, path << 1, d + 1);
        self(self, c1, base, (path << 1) | 1u, d + 1);
    };
    for (int base = 0; base < CellId::kNumBaseTriangles; ++base) {
        visit(visit, path_triangle(base, 0, 0), static_cast<std::uint8_t>(base), 0, 0);
    }
    return out;
}

}  // namespace sphorex::procgen::detail
