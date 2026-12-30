// Sphorex terrain — whether two cells beside each other are joined, and how:
// what falls when another goes (cell_fall.hpp) is told by it alone.
//
// Cells are whole, so two that share a side, or are one over the other, always
// touch: whether they are joined is told by what they hold.
#pragma once

#include <cstdint>

namespace sphorex::terrain {

enum class Bond : std::uint8_t {
    None,   ///< apart: air or water in one of them
    Hangs,  ///< leaves on something firm: it holds them, they do not hold it
    Holds,  ///< each holds the other: two firm ones, or two of leaves
};

/// How what two cells beside each other hold is joined.
[[nodiscard]] Bond material_bond(std::uint8_t a, std::uint8_t b) noexcept;

}  // namespace sphorex::terrain
