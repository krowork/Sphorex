#include "sphorex/ball_view.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace sphorex {

namespace {

/// A block being split: its triangle (unit), which ball_blocks() carries
/// down instead of walking its path again.
struct Pending {
    SphericalTri tri;
    int base = 0;
    int depth = 0;
    std::uint64_t path = 0;
    std::uint32_t first = 0;
    std::uint32_t end = 0;
};

/// The cone from the origin through a triangle, between two radii.
Patch block_patch(const SphericalTri& tri, double lowest, double highest) {
    const Vec3 direction = tri.centroid();
    double angle = 0.0;
    for (const Vec3& v : {tri.a, tri.b, tri.c}) angle = std::max(angle, angle_between(direction, v));
    return cone_patch(direction, angle, lowest, highest);
}

/// First shell in [first, end) finer than `depth` (end if none): the depths
/// never drop outwards.
std::uint32_t first_finer(const BallGrid& grid, std::uint32_t first, std::uint32_t end, int depth) {
    while (first < end) {
        const std::uint32_t middle = first + (end - first) / 2;
        if (grid.shell_depth(middle) > depth) {
            end = middle;
        } else {
            first = middle + 1;
        }
    }
    return first;
}

void check_block(const BallGrid& grid, const BallBlock& block, const char* where) {
    if (!is_block(grid, block)) throw std::invalid_argument(std::string(where) + ": not a block of this grid");
}

}  // namespace

std::vector<BallBlock> ball_blocks(const BallGrid& grid, const Vec3& eye, double pixels_per_radian, double pixels,
                                   const View* view) {
    if (!(pixels_per_radian > 0.0) || !(pixels > 0.0)) {
        throw std::invalid_argument("ball_blocks: pixels_per_radian and pixels must be positive");
    }
    const RadialLayers& layers = grid.layers();
    std::vector<BallBlock> out;
    std::vector<Pending> stack;
    for (int b = 0; b < CellId::kNumBaseTriangles; ++b) {
        stack.push_back({base_triangle(b), b, 0, 0, 0, grid.num_shells()});
    }
    while (!stack.empty()) {
        const Pending p = stack.back();
        stack.pop_back();
        const double lowest = layers.boundary(p.first);
        const double highest = layers.boundary(p.end);
        const Patch patch = block_patch(p.tri, lowest, highest);
        if (view != nullptr && !view->sees(patch)) continue;

        // How long a length may be and still look no larger than `pixels`.
        const double allowed = pixels * nearest_distance(eye, patch) / pixels_per_radian;
        const double cells = static_cast<double>(CellId::kNumBaseTriangles) * std::ldexp(1.0, p.depth);
        const double width = highest * std::sqrt(4.0 * kPi / cells);  // side of a square of the outer face
        const double edge = highest * mean_edge_angle(p.depth);
        const double thickness = highest - lowest;
        const bool too_wide = width > allowed;
        const bool too_thick = thickness > allowed;
        const bool one_shell = p.end - p.first == 1;
        // Every shell of the block has cells finer than its triangle.
        const bool can_bisect = grid.shell_depth(p.first) > p.depth;

        auto split_shells = [&](std::uint32_t at) {
            stack.push_back({p.tri, p.base, p.depth, p.path, at, p.end});
            stack.push_back({p.tri, p.base, p.depth, p.path, p.first, at});
        };
        if (too_wide && can_bisect && !(too_thick && !one_shell && thickness > edge)) {
            const auto [c0, c1] = p.tri.bisect();
            stack.push_back({c1, p.base, p.depth + 1, (p.path << 1) | 1u, p.first, p.end});
            stack.push_back({c0, p.base, p.depth + 1, p.path << 1, p.first, p.end});
        } else if (too_wide && !can_bisect && first_finer(grid, p.first, p.end, p.depth) < p.end) {
            split_shells(first_finer(grid, p.first, p.end, p.depth));
        } else if (too_thick && !one_shell) {
            split_shells(p.first + (p.end - p.first) / 2);
        } else {
            // Small enough, or as fine as the grid's cells.
            out.push_back({CellId::from_base_index(p.base, p.depth, p.path, p.first), p.end});
        }
    }
    std::sort(out.begin(), out.end(), [](const BallBlock& a, const BallBlock& b) { return a.id < b.id; });
    return out;
}

bool is_block(const BallGrid& grid, const BallBlock& block) noexcept {
    // The depths never drop outwards: the first shell is the coarsest.
    return block.id.is_valid() && block.end_shell > block.id.shell() && block.end_shell <= grid.num_shells() &&
           block.id.depth() <= grid.shell_depth(block.id.shell());
}

VolumeCell block_cell(const BallGrid& grid, const BallBlock& block) {
    check_block(grid, block, "block_cell");
    return VolumeCell{block.id, surface_triangle(block.id), grid.layers().boundary(block.first_shell()),
                      grid.layers().boundary(block.end_shell)};
}

std::vector<std::array<std::size_t, 2>> block_cells(const BallGrid& grid, const BallBlock& block) {
    check_block(grid, block, "block_cells");
    std::vector<std::array<std::size_t, 2>> runs;
    runs.reserve(block.shell_count());
    const auto base = static_cast<std::size_t>(block.id.base_index());
    const auto path = static_cast<std::size_t>(block.id.path());
    for (std::uint32_t s = block.first_shell(); s < block.end_shell; ++s) {
        // The triangle's descendants at the shell's depth are consecutive in
        // surface_index(): base·2^d + path·2^k + [0, 2^k).
        const int d = grid.shell_depth(s);
        const int k = d - block.id.depth();
        const std::size_t begin = grid.first_index(s) + (base << d) + (path << k);
        runs.push_back({begin, begin + (std::size_t{1} << k)});
    }
    return runs;
}

double block_mean(const BallGrid& grid, std::span<const double> values, const BallBlock& block) {
    if (values.size() != grid.cell_count()) {
        throw std::invalid_argument("block_mean: one value per cell of the grid is required");
    }
    double sum = 0.0;
    std::size_t count = 0;
    for (const auto& [begin, end] : block_cells(grid, block)) {
        for (const double x : values.subspan(begin, end - begin)) {
            if (std::isnan(x)) continue;
            sum += x;
            ++count;
        }
    }
    return count > 0 ? sum / static_cast<double>(count) : std::numeric_limits<double>::quiet_NaN();
}

}  // namespace sphorex
