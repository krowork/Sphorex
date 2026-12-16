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

/// Relative tolerance of shell_of() at the outer radius, as RadialLayers'.
constexpr double kRadialTolerance = 1e-12;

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

BallShells::BallShells(double radius, int depth) : radius_(radius), depth_(depth) {
    if (!(radius > 0.0) || !std::isfinite(radius)) {
        throw std::invalid_argument("BallShells: radius must be positive and finite");
    }
    if (depth < 0 || depth > kMaxDeepDepth) {
        throw std::invalid_argument("BallShells: depth out of range [0, " + std::to_string(kMaxDeepDepth) + "]");
    }
    starts_ = ball_depth_starts(depth);
}

double BallShells::boundary(std::uint32_t k) const {
    if (k > num_shells()) throw std::out_of_range("BallShells::boundary: k > num_shells");
    if (k == num_shells()) return radius_;
    return radius_ * (static_cast<double>(k) / static_cast<double>(num_shells()));
}

std::optional<std::uint32_t> BallShells::shell_of(double r) const {
    // The negated comparison also rejects NaN.
    if (!(r >= 0.0) || !(r <= radius_ * (1.0 + kRadialTolerance))) return std::nullopt;
    const std::uint32_t m = num_shells();
    const double f = r / radius_ * static_cast<double>(m);
    auto s = static_cast<std::uint32_t>(std::clamp(std::floor(f), 0.0, static_cast<double>(m - 1)));
    // Bit-for-bit consistent with boundary().
    if (s > 0 && r < boundary(s)) {
        --s;
    } else if (s + 1 < m && r >= boundary(s + 1)) {
        ++s;
    }
    return s;
}

int BallShells::shell_depth(std::uint32_t shell) const {
    if (shell >= num_shells()) throw std::out_of_range("BallShells::shell_depth: no such shell");
    // The last depth whose band starts at or under the shell (empty bands
    // start where the next one does, and are passed over).
    const auto next = std::upper_bound(starts_.begin(), starts_.end(), shell);
    return static_cast<int>(next - starts_.begin()) - 1;
}

std::pair<std::uint32_t, std::uint32_t> BallShells::band(int depth) const {
    if (depth < 0 || depth > depth_) throw std::out_of_range("BallShells::band: no such depth");
    const auto d = static_cast<std::size_t>(depth);
    return {starts_[d], starts_[d + 1]};
}

}  // namespace sphorex
