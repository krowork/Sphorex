#include "sphorex/ball_layout.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sphorex {

namespace {

/// Finest depth whose mean edge is measured on the triangles themselves.
constexpr int kExactEdgeDepth = 11;

/// mean_edge_angle() of depths 0..kExactEdgeDepth. The 48 base triangles are
/// congruent, and so are their subdivisions, so one of them is enough.
const std::array<double, kExactEdgeDepth + 1>& exact_mean_edges() {
    static const std::array<double, kExactEdgeDepth + 1> table = [] {
        std::array<double, kExactEdgeDepth + 1> out{};
        std::vector<SphericalTri> level{base_triangle(0)};
        for (int d = 0; d <= kExactEdgeDepth; ++d) {
            double sum = 0.0;
            for (const SphericalTri& t : level) {
                for (const double e : t.edge_lengths()) sum += e;
            }
            out[static_cast<std::size_t>(d)] = sum / (3.0 * static_cast<double>(level.size()));
            std::vector<SphericalTri> next;
            next.reserve(2 * level.size());
            for (const SphericalTri& t : level) {
                const auto [c0, c1] = t.bisect();
                next.push_back(c0);
                next.push_back(c1);
            }
            level = std::move(next);
        }
        return out;
    }();
    return table;
}

}  // namespace

double mean_edge_angle(int depth) {
    if (depth < 0 || depth > kMaxDeepDepth) {
        throw std::invalid_argument("mean_edge_angle: depth out of range [0, " + std::to_string(kMaxDeepDepth) + "]");
    }
    const auto& exact = exact_mean_edges();
    if (depth <= kExactEdgeDepth) return exact[static_cast<std::size_t>(depth)];
    // Two bisections halve every edge's length nearly exactly once the
    // triangles are small: scale from the exact depth of the same parity.
    const int from = kExactEdgeDepth - ((depth - kExactEdgeDepth) & 1);
    return std::ldexp(exact[static_cast<std::size_t>(from)], -(depth - from) / 2);
}

std::uint32_t ball_shell_count(int depth) {
    // The outermost shell is as thick as the mean edge at its middle radius:
    // h = (R − h/2)·L, so R/h = 1/L + 1/2.
    return static_cast<std::uint32_t>(std::max(std::round(1.0 / mean_edge_angle(depth) + 0.5), 1.0));
}

std::vector<std::uint32_t> ball_depth_starts(int depth) {
    const std::uint32_t m = ball_shell_count(depth);
    std::vector<std::uint32_t> starts(static_cast<std::size_t>(depth) + 2, m);
    const auto at = [&starts](int d) -> std::uint32_t& { return starts[static_cast<std::size_t>(d)]; };
    at(0) = 0;
    // Shell s wants edges of 1/(s + ½) radians. Depth d + 1 is nearer than d
    // by ratio once that is under the geometric mean of their edges: from
    // the first s with s + ½ > 1/√(L(d)·L(d + 1)).
    for (int d = 0; d < depth; ++d) {
        const double over = 1.0 / std::sqrt(mean_edge_angle(d) * mean_edge_angle(d + 1));
        const double first = std::floor(over - 0.5) + 1.0;
        const auto s = static_cast<std::uint32_t>(std::clamp(first, 1.0, static_cast<double>(m)));
        at(d + 1) = std::max(s, at(d));
    }
    // The last shell is at the ball's depth (and shell 0 stays at depth 0).
    std::uint32_t& last = at(depth);
    last = std::max(std::min(last, m - 1), depth > 0 ? 1u : 0u);
    for (int d = depth - 1; d > 0; --d) {
        at(d) = std::min(at(d), last);
    }
    return starts;
}

}  // namespace sphorex
