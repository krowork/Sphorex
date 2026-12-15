// Sphorex — levels of detail of a BallGrid, inside and out, for an eye.
//
// The cells of a BallGrid are all about the same size, so from afar they are
// far smaller than a pixel. ball_blocks() splits the ball into blocks, each a
// triangle of some depth over a run of shells, that look no larger than a
// number of pixels from the eye, and are as coarse as that allows:
//   * It starts from the 48 base triangles over every shell and splits a
//     block while it looks larger than that, along its longer side: across
//     its shells at their middle, or bisecting its triangle (one depth
//     finer).
//   * A triangle is never finer than the cells of any shell under it: where
//     the shells of a block are at different depths, it is first split where
//     they become finer than it. A block of one shell at its depth is a cell
//     of the grid, and is never split.
//   * The eye may be inside the ball: around it the blocks are the grid's
//     cells.
// The blocks partition the ball (or what a View sees of it): every cell of
// the grid is in exactly one of them, and their values come from those cells
// (block_cells(), block_mean()).
//
// Nothing here depends on how the blocks are drawn.
#pragma once

#include "sphorex/ball_grid.hpp"
#include "sphorex/cell_id.hpp"
#include "sphorex/grid.hpp"
#include "sphorex/types.hpp"
#include "sphorex/view.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sphorex {

/// A triangle over a run of shells. `id` is the triangle (its octant, base,
/// depth and path) and the first shell; `end_shell` is one past the last.
struct BallBlock {
    CellId id;
    std::uint32_t end_shell = 0;

    [[nodiscard]] std::uint32_t first_shell() const noexcept { return id.shell(); }
    [[nodiscard]] std::uint32_t shell_count() const noexcept { return end_shell - id.shell(); }

    friend bool operator==(const BallBlock&, const BallBlock&) = default;
};

/// The blocks that `eye` sees no larger than `pixels` (see kDetailPixels,
/// detail_pixels()): their thickness and the side of a square of the area
/// of their outer face, at the distance nearest_distance() gives to the eye,
/// where a radian of the view takes `pixels_per_radian`. With a view, the
/// blocks it does not see are left out. Sorted by id. Throws
/// std::invalid_argument unless pixels_per_radian and pixels are positive.
[[nodiscard]] std::vector<BallBlock> ball_blocks(const BallGrid& grid, const Vec3& eye, double pixels_per_radian,
                                                 double pixels, const View* view = nullptr);

/// Is it a block of the grid: a valid triangle over existing shells, no
/// finer than the depth of any of them?
[[nodiscard]] bool is_block(const BallGrid& grid, const BallBlock& block) noexcept;

/// The block as a volumetric cell: its triangle between the inner radius of
/// its first shell and the outer radius of its last. Throws
/// std::invalid_argument unless is_block().
[[nodiscard]] VolumeCell block_cell(const BallGrid& grid, const BallBlock& block);

/// The cells of the grid in a block, as runs [begin, end) of
/// BallGrid::index(), one per shell from the first: in each shell, those
/// whose triangles lie in the block's, which are consecutive. Throws
/// std::invalid_argument unless is_block().
[[nodiscard]] std::vector<std::array<std::size_t, 2>> block_cells(const BallGrid& grid, const BallBlock& block);

/// The mean of the values of the cells in a block, one per cell of the grid
/// by BallGrid::index(), as coarse_means(): NaN values are left out, and
/// only those give NaN. Throws std::invalid_argument unless is_block() and
/// values.size() == grid.cell_count().
[[nodiscard]] double block_mean(const BallGrid& grid, std::span<const double> values, const BallBlock& block);

}  // namespace sphorex
