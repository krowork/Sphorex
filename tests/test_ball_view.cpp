// Tests of the levels of detail of a ball grid: blocks that partition the
// ball, look no larger than a few pixels, and are the grid's cells near the
// eye, also inside the ball.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

using namespace sphorex;

namespace {

constexpr double kPixelsPerRadian = 100.0;

/// A view from `eye` towards `target`, with a square window this wide
/// (tangent of half its angle).
View look(const Vec3& eye, const Vec3& target, double half, double opaque) {
    const Vec3 ahead = (target - eye).normalized();
    const Vec3 right = cross(ahead, Vec3{0.0, 0.0, 1.0}).normalized();
    const Vec3 up = cross(right, ahead);
    const std::array<Vec3, 4> rows{right / half, up / half, Vec3{}, ahead};
    std::array<float, 16> clip{};
    for (std::size_t r = 0; r < 4; ++r) {
        clip[r] = static_cast<float>(rows[r].x);
        clip[4 + r] = static_cast<float>(rows[r].y);
        clip[8 + r] = static_cast<float>(rows[r].z);
        clip[12 + r] = static_cast<float>(-dot(rows[r], eye));
    }
    return View(eye, clip, opaque);
}

/// How many blocks hold each cell of the grid.
std::vector<int> coverage(const BallGrid& grid, const std::vector<BallBlock>& blocks) {
    std::vector<int> held(grid.cell_count(), 0);
    for (const BallBlock& b : blocks) {
        for (const auto& [begin, end] : block_cells(grid, b)) {
            for (std::size_t i = begin; i < end; ++i) ++held[i];
        }
    }
    return held;
}

bool is_grid_cell(const BallGrid& grid, const BallBlock& b) {
    return b.shell_count() == 1 && b.id.depth() == grid.shell_depth(b.first_shell());
}

}  // namespace

TEST_CASE(ball_blocks_partition_the_ball) {
    const BallGrid grid({.radius = 1.0, .depth = 8});
    for (const Vec3& eye : {Vec3{0.0, 0.0, 3.0}, Vec3{0.3, -0.2, 0.5}, Vec3{0.0, 0.0, 0.0}, Vec3{1.0, 0.0, 0.0}}) {
        const std::vector<BallBlock> blocks = ball_blocks(grid, eye, kPixelsPerRadian, kDetailPixels);
        CHECK(std::is_sorted(blocks.begin(), blocks.end(),
                             [](const BallBlock& a, const BallBlock& b) { return a.id < b.id; }));
        double volume = 0.0;
        for (const BallBlock& b : blocks) {
            CHECK(is_block(grid, b));
            volume += block_cell(grid, b).volume();
        }
        CHECK_NEAR(volume, 4.0 / 3.0 * kPi, 1e-10);
        const std::vector<int> held = coverage(grid, blocks);
        CHECK(std::all_of(held.begin(), held.end(), [](int n) { return n == 1; }));
        CHECK(blocks.size() <= grid.cell_count());
    }
}

TEST_CASE(ball_blocks_look_small_enough) {
    const BallGrid grid({.radius = 1.0, .depth = 10});
    const Vec3 eye{0.2, 0.6, 0.9};  // outside, near the surface
    const double pixels = 4.0;
    for (const BallBlock& b : ball_blocks(grid, eye, kPixelsPerRadian, pixels)) {
        if (is_grid_cell(grid, b)) continue;
        const VolumeCell c = block_cell(grid, b);
        // The nearest the eye gets to the block: no nearer than to its corners
        // and centroid, by the cone that holds it.
        double nearest = std::numeric_limits<double>::infinity();
        for (const Vec3& p : c.corners()) nearest = std::min(nearest, (p - eye).length());
        nearest = std::min(nearest, (c.representative_point() - eye).length());
        const double allowed = pixels * nearest / kPixelsPerRadian;
        CHECK(c.r_outer - c.r_inner <= allowed + 1e-12 || b.shell_count() == 1);
        // Only blocks that cannot be bisected may be wider.
        if (b.id.depth() < grid.shell_depth(b.first_shell())) {
            // The side of a square of the mean outer face of its depth.
            const double cells = 48.0 * std::ldexp(1.0, b.id.depth());
            CHECK(c.r_outer * std::sqrt(4.0 * kPi / cells) <= allowed * (1.0 + 1e-9));
        }
    }
}

TEST_CASE(ball_blocks_are_cells_around_the_eye) {
    const BallGrid grid({.radius = 1.0, .depth = 9});
    for (const Vec3& eye : {Vec3{0.1, 0.2, -0.4}, Vec3{0.0, 0.0, 0.0}, Vec3{0.7, 0.0, 0.7}}) {
        const std::vector<BallBlock> blocks = ball_blocks(grid, eye, kPixelsPerRadian, kDetailPixels);
        const std::optional<CellId> at = grid.point_to_cell(eye);
        CHECK(at.has_value());
        if (!at) continue;
        const BallBlock own{*at, at->shell() + 1};
        CHECK(std::find(blocks.begin(), blocks.end(), own) != blocks.end());
    }
}

TEST_CASE(ball_blocks_coarsen_with_distance) {
    const BallGrid grid({.radius = 1.0, .depth = 9});
    std::size_t previous = std::numeric_limits<std::size_t>::max();
    for (const double distance : {1.5, 3.0, 10.0, 100.0}) {
        const std::size_t count = ball_blocks(grid, {0.0, 0.0, distance}, kPixelsPerRadian, kDetailPixels).size();
        CHECK(count < previous);
        previous = count;
    }
    // From far enough the base triangles over every shell will do.
    const std::vector<BallBlock> far = ball_blocks(grid, {0.0, 0.0, 1e6}, kPixelsPerRadian, kDetailPixels);
    CHECK(far.size() == 48u);
    for (const BallBlock& b : far) CHECK(b.id.depth() == 0 && b.shell_count() == grid.num_shells());
}

TEST_CASE(ball_blocks_left_out_of_view) {
    const BallGrid grid({.radius = 1.0, .depth = 8});
    const Vec3 eye{0.0, 0.0, 0.5};  // inside, looking up and out
    const View view = look(eye, {0.0, 0.0, 2.0}, 0.5, 0.0);
    const std::vector<BallBlock> all = ball_blocks(grid, eye, kPixelsPerRadian, kDetailPixels);
    const std::vector<BallBlock> seen = ball_blocks(grid, eye, kPixelsPerRadian, kDetailPixels, &view);
    CHECK(!seen.empty());
    CHECK(seen.size() < all.size() / 2);
    // Culling leaves blocks out, and splits none.
    for (const BallBlock& b : seen) CHECK(std::binary_search(all.begin(), all.end(), b,
                                                              [](const BallBlock& x, const BallBlock& y) {
                                                                  return x.id < y.id;
                                                              }));
    const std::vector<int> held = coverage(grid, seen);
    CHECK(std::all_of(held.begin(), held.end(), [](int n) { return n <= 1; }));
}

TEST_CASE(ball_block_values) {
    const BallGrid grid({.radius = 1.0, .depth = 6});
    std::vector<double> index(grid.cell_count());
    for (std::size_t i = 0; i < index.size(); ++i) index[i] = static_cast<double>(i);
    for (const BallBlock& b : ball_blocks(grid, {0.0, 2.0, 0.0}, kPixelsPerRadian, 20.0)) {
        double sum = 0.0;
        std::size_t count = 0;
        for (const auto& [begin, end] : block_cells(grid, b)) {
            for (std::size_t i = begin; i < end; ++i) {
                // Every cell listed lies in the block.
                CHECK(block_cell(grid, b).contains(grid.cell(grid.cell_id(i)).representative_point(), 1e-12));
                sum += static_cast<double>(i);
                ++count;
            }
        }
        CHECK_NEAR(block_mean(grid, index, b), sum / static_cast<double>(count), 1e-9);
    }
    std::vector<double> none(grid.cell_count(), std::numeric_limits<double>::quiet_NaN());
    const BallBlock whole{CellId::from_base_index(3), grid.num_shells()};
    CHECK(std::isnan(block_mean(grid, none, whole)));
    none[grid.first_index(grid.num_shells() - 1) + (std::size_t{3} << grid.depth())] = 5.0;
    CHECK(block_mean(grid, none, whole) == 5.0);
    CHECK_THROWS(block_mean(grid, std::vector<double>(3, 0.0), whole));
}

TEST_CASE(ball_block_checks) {
    const BallGrid grid({.radius = 1.0, .depth = 8});
    const std::uint32_t m = grid.num_shells();
    CHECK(is_block(grid, {CellId::from_base_index(0), m}));
    CHECK(!is_block(grid, {CellId::from_base_index(0), m + 1}));
    CHECK(!is_block(grid, {CellId::from_base_index(0, 0, 0, 2), 2}));         // empty run
    CHECK(!is_block(grid, {CellId::from_base_index(0, 1, 0, 0), 1}));         // finer than the core
    CHECK(is_block(grid, {CellId::from_base_index(0, 8, 0, m - 1), m}));      // a surface cell
    CHECK(!is_block(grid, {CellId{}, 1}));
    CHECK_THROWS(block_cell(grid, {CellId::from_base_index(0, 1, 0, 0), 1}));
    CHECK_THROWS(ball_blocks(grid, {0.0, 0.0, 2.0}, 0.0, 3.0));
    CHECK_THROWS(ball_blocks(grid, {0.0, 0.0, 2.0}, 1000.0, -1.0));
}
