// Sphorex procgen — the quads of a depth near a direction.
#pragma once

#include "sphorex/quad_grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::procgen::detail {

struct NearQuad {
    std::uint64_t path = 0;
    std::uint8_t base = 0;
    SphericalQuad quad;
};

/// Calls `take` with every quad of a depth that reaches within `reach` (a chord of
/// the unit sphere) of a direction, and maybe some just out of it, by base and path.
template <class Take>
void each_quad_near(const Vec3& dir, double reach, int depth, Take&& take) {
    const auto visit = [&](const auto& self, const SphericalQuad& q, std::uint8_t base, std::uint64_t path, int d) -> void {
        const Vec3 middle = q.middle();
        double far = 0.0;
        for (const Vec3& corner : q.at) far = std::max(far, (corner - middle).length_squared());
        far = reach + std::sqrt(far);
        if ((dir - middle).length_squared() > far * far) return;
        if (d == depth) {
            take(NearQuad{path, base, q});
            return;
        }
        const std::array<SphericalQuad, 4> quarters = q.quarters();
        for (std::size_t k = 0; k < 4; ++k) self(self, quarters[k], base, path << 2 | k, d + 2);
    };
    for (int base = 0; base < quad_bases(depth); ++base) {
        visit(visit, path_quad(base, depth & 1, 0), static_cast<std::uint8_t>(base), 0, depth & 1);
    }
}

/// The same, together.
inline std::vector<NearQuad> quads_near(const Vec3& dir, double reach, int depth) {
    std::vector<NearQuad> out;
    each_quad_near(dir, reach, depth, [&](const NearQuad& q) { out.push_back(q); });
    return out;
}

}  // namespace sphorex::procgen::detail
