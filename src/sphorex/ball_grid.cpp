#include "sphorex/ball_grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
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

std::uint32_t shell_count(const BallGridConfig& config) {
    if (!(config.radius > 0.0) || !std::isfinite(config.radius)) {
        throw std::invalid_argument("BallGrid: radius must be positive and finite");
    }
    if (config.depth < 0 || config.depth > CellId::kMaxDepth) {
        throw std::invalid_argument("BallGrid: depth out of range [0, 40]");
    }
    const std::uint32_t count = ball_shell_count(config.depth);
    if (count > CellId::kMaxShells) {
        throw std::invalid_argument("BallGrid: depth too fine (more than 4096 shells)");
    }
    return count;
}

}  // namespace

double mean_edge_angle(int depth) {
    if (depth < 0 || depth > kMaxDeepDepth) {
        throw std::invalid_argument("mean_edge_angle: depth out of range [0, 52]");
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
    starts[0] = 0;
    // Shell s wants edges of 1/(s + ½) radians. Depth d + 1 is nearer than d
    // by ratio once that is under the geometric mean of their edges: from
    // the first s with s + ½ > 1/√(L(d)·L(d + 1)).
    for (int d = 0; d < depth; ++d) {
        const double over = 1.0 / std::sqrt(mean_edge_angle(d) * mean_edge_angle(d + 1));
        const double first = std::floor(over - 0.5) + 1.0;
        const auto s = static_cast<std::uint32_t>(std::clamp(first, 1.0, static_cast<double>(m)));
        starts[static_cast<std::size_t>(d) + 1] = std::max(s, starts[static_cast<std::size_t>(d)]);
    }
    // The last shell is at the ball's depth (and shell 0 stays at depth 0).
    std::uint32_t& last = starts[static_cast<std::size_t>(depth)];
    last = std::max(std::min(last, m - 1), depth > 0 ? 1u : 0u);
    for (int d = depth - 1; d > 0; --d) {
        starts[static_cast<std::size_t>(d)] = std::min(starts[static_cast<std::size_t>(d)], last);
    }
    return starts;
}

BallGrid::BallGrid(const BallGridConfig& config)
    : config_(config), layers_(0.0, config.radius, shell_count(config), RadialMode::Linear) {
    const std::uint32_t m = layers_.num_shells();
    const std::vector<std::uint32_t> starts = ball_depth_starts(config_.depth);
    depths_.resize(m);
    for (int d = 0; d <= config_.depth; ++d) {
        for (std::uint32_t s = starts[static_cast<std::size_t>(d)]; s < starts[static_cast<std::size_t>(d) + 1]; ++s) {
            depths_[s] = d;
        }
    }
    first_.assign(m + 1, 0);
    for (std::uint32_t s = 0; s < m; ++s) {
        first_[s + 1] = first_[s] + (static_cast<std::size_t>(CellId::kNumBaseTriangles) << depths_[s]);
    }
}

int BallGrid::shell_depth(std::uint32_t shell) const {
    if (shell >= num_shells()) {
        throw std::out_of_range("BallGrid::shell_depth: no such shell");
    }
    return depths_[shell];
}

std::size_t BallGrid::shell_cell_count(std::uint32_t shell) const {
    return static_cast<std::size_t>(CellId::kNumBaseTriangles) << shell_depth(shell);
}

bool BallGrid::is_cell(CellId id) const noexcept {
    return id.is_valid() && id.shell() < num_shells() && id.depth() == depths_[id.shell()];
}

VolumeCell BallGrid::cell(CellId id) const {
    if (!is_cell(id)) {
        throw std::out_of_range("BallGrid::cell: not a cell of this grid");
    }
    const auto [ri, ro] = layers_.shell_interval(id.shell());
    return VolumeCell{id, surface_triangle(id), ri, ro};
}

std::vector<VolumeCell> BallGrid::cells() const {
    std::vector<VolumeCell> out;
    out.reserve(cell_count());
    // CellIds sort by base, depth, shell and path; the depths never drop
    // outwards, so walking the shells in order within each base keeps them
    // sorted.
    for (int b = 0; b < CellId::kNumBaseTriangles; ++b) {
        std::vector<SphericalTri> tris;
        int tris_depth = -1;
        for (std::uint32_t s = 0; s < num_shells(); ++s) {
            const int d = depths_[s];
            if (d != tris_depth) {
                tris = subdivide(base_triangle(b), d);
                tris_depth = d;
            }
            const auto [ri, ro] = layers_.shell_interval(s);
            for (std::size_t p = 0; p < tris.size(); ++p) {
                out.push_back({CellId::from_base_index(b, d, p, s), tris[p], ri, ro});
            }
        }
    }
    return out;
}

std::size_t BallGrid::index(CellId id) const {
    if (!is_cell(id)) {
        throw std::out_of_range("BallGrid::index: not a cell of this grid");
    }
    return first_[id.shell()] + surface_index(id);
}

CellId BallGrid::cell_id(std::size_t index) const {
    if (index >= cell_count()) {
        throw std::out_of_range("BallGrid::cell_id: index out of range");
    }
    // The last shell whose first index is not past `index`.
    const auto next = std::upper_bound(first_.begin(), first_.end(), index);
    const auto shell = static_cast<std::uint32_t>(next - first_.begin() - 1);
    return surface_cell_id(index - first_[shell], depths_[shell]).with_shell(shell);
}

std::size_t BallGrid::first_index(std::uint32_t shell) const {
    if (shell > num_shells()) {
        throw std::out_of_range("BallGrid::first_index: no such shell");
    }
    return first_[shell];
}

std::optional<CellId> BallGrid::point_to_cell(const Vec3& point) const {
    const std::optional<std::uint32_t> shell = layers_.shell_of(point.length());
    if (!shell) {
        return std::nullopt;
    }
    // At the origin the direction is undefined: locate_surface maps it to +X.
    return locate_surface(point, depths_[*shell]).with_shell(*shell);
}

std::vector<CellId> BallGrid::overlapping(CellId id, std::uint32_t shell) const {
    if (!is_cell(id) || shell >= num_shells()) {
        throw std::out_of_range("BallGrid::overlapping: not a cell of this grid or no such shell");
    }
    const int from = id.depth();
    const int to = depths_[shell];
    if (to <= from) {
        // The triangle lies in the one coarser triangle it descends from.
        return {CellId::make(id.octant(), id.base_triangle(), to, id.path() >> (from - to), shell)};
    }
    // The 2^k descendants of the triangle cover it exactly.
    const int k = to - from;
    std::vector<CellId> out;
    out.reserve(std::size_t{1} << k);
    for (std::uint64_t j = 0; j < (std::uint64_t{1} << k); ++j) {
        out.push_back(CellId::make(id.octant(), id.base_triangle(), to, (id.path() << k) | j, shell));
    }
    return out;
}

std::vector<CellId> BallGrid::outer_neighbors(CellId id) const {
    if (!is_cell(id)) {
        throw std::out_of_range("BallGrid::outer_neighbors: not a cell of this grid");
    }
    if (id.shell() + 1 == num_shells()) return {};
    return overlapping(id, id.shell() + 1);
}

std::vector<CellId> BallGrid::inner_neighbors(CellId id) const {
    if (!is_cell(id)) {
        throw std::out_of_range("BallGrid::inner_neighbors: not a cell of this grid");
    }
    if (id.shell() == 0) return {};
    return overlapping(id, id.shell() - 1);
}

}  // namespace sphorex
