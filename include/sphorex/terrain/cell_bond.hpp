// Sphorex terrain — whether two cells beside each other are joined, and how:
// what falls when another goes (cell_fall.hpp) is told by it alone.
//
// It is worked out from what the cells hold and their shapes, nothing is kept
// for it. Two things are asked:
//   * do their solids touch? Cells one over the other always do: what the
//     slope of one leaves is filled by the other (cell_shape.hpp). Those side
//     by side share an upright side of four corners, of which each fills what
//     its shape has there: a slope that comes down to that side has only its
//     foot in it, a line, and touches nothing (side_contact()).
//   * do their materials hold on to each other? (material_bond())
#pragma once

#include "sphorex/cell_shape.hpp"
#include "sphorex/deep_ball.hpp"

#include <array>
#include <cstdint>

namespace sphorex::terrain {

enum class Bond : std::uint8_t {
    None,   ///< apart: air or water between, or they do not touch
    Hangs,  ///< leaves on something firm: it holds them, they do not hold it
    Holds,  ///< each holds the other: two firm ones, or two of leaves
};

/// What a cell holds.
struct CellFill {
    std::uint8_t contents = 0;
    CellShape shape = CellShape::Normal;
};

/// How two materials that touch hold on to each other.
[[nodiscard]] Bond material_bond(std::uint8_t a, std::uint8_t b) noexcept;

/// Do two shapes touch in more than a line in the side they share? Its two
/// ends are these corners (0 a, 1 b, 2 c) of each one's triangle, in the same
/// order.
[[nodiscard]] bool side_contact(CellShape a, const std::array<std::size_t, 2>& corners_a, CellShape b,
                                const std::array<std::size_t, 2>& corners_b) noexcept;

/// How two cells of the ball are joined, that share a side or are one over the
/// other (neighbour_cells() of level 0; of others it means nothing).
[[nodiscard]] Bond cell_bond(const DeepBall& ball, const DeepCellId& a, const CellFill& in_a, const DeepCellId& b,
                             const CellFill& in_b);

}  // namespace sphorex::terrain
