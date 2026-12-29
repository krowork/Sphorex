// Sphorex — the shape of a cell: the whole prism, or one with a corner or
// an edge collapsed, so that the ground can slope.
//
// A cell is a prism: its triangle (a, b, c) under it, at its inner radius,
// and over it at its outer one, its corners joined by three upright edges.
// A shape lowers corners of the top onto the bottom (a slope up from them,
// as the ground's) or raises corners of the bottom to the top (a slope down
// from them, as a ceiling's):
//
// | Shape | Collapsed | What is left |
// |---|---|---|
// | Normal | nothing | the prism |
// | TopA, TopB, TopC | one corner of the top | a pyramid on the bottom, its apex at that corner (⅔) |
// | TopAB, TopBC, TopCA | two corners of the top | a tetrahedron, its top sloping down to that edge (⅓) |
// | BottomA, BottomB, BottomC | one corner of the bottom | a pyramid under the top (⅔) |
// | BottomAB, BottomBC, BottomCA | two corners of the bottom | a tetrahedron under the top (⅓) |
//
// Corner heights. Each shape is the room between two planes over the
// triangle, given by their heights at its corners in cells (0 the bottom, 1
// the top): `bottom` and `top` (CellHeights). The heights of a top lowered
// at corners are those corners' only, so a ground whose height at each
// corner of the triangles is known to the cell has its shape at once
// (top_shape()), and cells that share a corner agree on it.
//
// The rest. What a shape leaves of the prism is the shape of the
// complement (rest()): TopA's is BottomBC, TopAB's BottomC. It holds what
// the cell over it holds, for a top shape (air over the ground, water under
// the sea), and what the one under it holds, for a bottom shape (deep_mesh.hpp).
//
// Two contents. A cell may hold something of its own in its rest instead
// (CellFill::rest): the two shapes fill the prism between them, so earth and
// the trunk lying on it may share one. Only edits do so; the terrain's cells
// take what is beside them.
//
// Wet shapes. Where a slope comes out of the water, the cell over it is air,
// but its rest is under the water's surface. Each top shape has a wet twin
// (WetTopA…), the same but that its rest holds water where the cell over it
// is empty: without it a gap would show between the shore and the water.
#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace sphorex {

enum class CellShape : std::uint8_t {
    Normal,
    TopA,
    TopB,
    TopC,
    TopAB,
    TopBC,
    TopCA,
    BottomA,
    BottomB,
    BottomC,
    BottomAB,
    BottomBC,
    BottomCA,
    WetTopA,
    WetTopB,
    WetTopC,
    WetTopAB,
    WetTopBC,
    WetTopCA,
};

/// Shapes there are, but for the wet ones: 13.
inline constexpr int kCellShapes = 13;
/// And with them, which go after the others: 19.
inline constexpr int kCellShapesWithWet = 19;

/// Is a byte a CellShape?
[[nodiscard]] constexpr bool is_cell_shape(std::uint8_t byte) noexcept { return byte < kCellShapesWithWet; }

/// Is it a top shape whose rest holds water under an empty cell?
[[nodiscard]] constexpr bool is_wet_shape(CellShape s) noexcept { return s >= CellShape::WetTopA; }
/// The shape without its water: itself, unless it is wet.
[[nodiscard]] constexpr CellShape dry_shape(CellShape s) noexcept {
    return is_wet_shape(s) ? static_cast<CellShape>(static_cast<int>(s) - 12) : s;
}
/// The wet twin of a top shape; any other shape, itself.
[[nodiscard]] constexpr CellShape wet_shape(CellShape s) noexcept {
    return s >= CellShape::TopA && s <= CellShape::TopCA ? static_cast<CellShape>(static_cast<int>(s) + 12) : s;
}

/// Does the shape lower corners of the top (a slope over the cell)?
[[nodiscard]] constexpr bool is_top_shape(CellShape s) noexcept {
    return (s >= CellShape::TopA && s <= CellShape::TopCA) || is_wet_shape(s);
}
/// Does it raise corners of the bottom (a slope under the cell)?
[[nodiscard]] constexpr bool is_bottom_shape(CellShape s) noexcept {
    return s >= CellShape::BottomA && s <= CellShape::BottomCA;
}

/// The corners a shape collapses, by bit (1 for a, 2 for b, 4 for c): one or
/// two of them, or none for Normal.
[[nodiscard]] constexpr unsigned collapsed_corners(CellShape s) noexcept {
    constexpr std::array<unsigned, 6> kCorners{1u, 2u, 4u, 3u, 6u, 5u};
    if (s == CellShape::Normal) return 0;
    const auto k = static_cast<unsigned>(s) - 1u;
    return kCorners[k % 6u];
}

/// The shape collapsing those corners (bits as collapsed_corners(): one or
/// two of them) of the top, or of the bottom; Normal for none, nullopt for
/// all three (nothing would be left).
[[nodiscard]] constexpr std::optional<CellShape> shape_collapsing(unsigned corners, bool top) noexcept {
    constexpr std::array<int, 8> kIndex{-1, 0, 1, 3, 2, 5, 4, -1};
    if (corners == 0) return CellShape::Normal;
    if (corners >= 7) return std::nullopt;
    return static_cast<CellShape>(1 + (top ? 0 : 6) + kIndex[corners]);
}

/// The top shape of a cell of the ground whose corners lie, by bit, under
/// its top (bits as collapsed_corners()): Normal if none does, nullopt if
/// all do (the cell is not of the ground but over it).
[[nodiscard]] constexpr std::optional<CellShape> top_shape(unsigned low_corners) noexcept {
    return shape_collapsing(low_corners, true);
}

/// The heights of the planes under and over a shape at the triangle's
/// corners a, b, c, in cells (0 the bottom, 1 the top).
struct CellHeights {
    std::array<std::uint8_t, 3> bottom{0, 0, 0};
    std::array<std::uint8_t, 3> top{1, 1, 1};

    friend constexpr bool operator==(const CellHeights&, const CellHeights&) = default;
};

[[nodiscard]] constexpr CellHeights cell_heights(CellShape s) noexcept {
    CellHeights h;
    const unsigned corners = collapsed_corners(s);
    for (std::size_t k = 0; k < 3; ++k) {
        if ((corners >> k & 1u) == 0) continue;
        if (is_top_shape(s)) {
            h.top[k] = 0;
        } else {
            h.bottom[k] = 1;
        }
    }
    return h;
}

/// The shape of what a shape leaves of the prism (nullopt for Normal, which
/// leaves nothing): a top shape's is the bottom shape of the other corners.
[[nodiscard]] constexpr std::optional<CellShape> rest(CellShape s) noexcept {
    if (s == CellShape::Normal) return std::nullopt;
    return shape_collapsing(7u & ~collapsed_corners(s), !is_top_shape(s));
}

/// The share of the prism a shape fills, in a prism whose top is as large
/// as its bottom (a cell's are within a cell's thickness over the radius):
/// 1, ⅔ with one corner collapsed, ⅓ with two.
[[nodiscard]] constexpr double volume_share(CellShape s) noexcept {
    const unsigned corners = collapsed_corners(s);
    const int count = static_cast<int>(corners & 1u) + static_cast<int>(corners >> 1 & 1u) +
                      static_cast<int>(corners >> 2 & 1u);
    return 1.0 - count / 3.0;
}

/// Of a cell's rest: it holds what the cell over it holds, or under it. No
/// contents are this byte.
inline constexpr std::uint8_t kRestAsBeside = 0xFF;

/// What a cell holds.
struct CellFill {
    std::uint8_t contents = 0;
    CellShape shape = CellShape::Normal;
    /// What the rest of its shape holds, if it is its own; of a Normal one,
    /// which has none, kRestAsBeside.
    std::uint8_t rest = kRestAsBeside;

    [[nodiscard]] constexpr bool own_rest() const noexcept { return rest != kRestAsBeside; }
    /// What it has all over its top, and its bottom, for the cell there to
    /// take in its rest: its contents, but for a rest of its own.
    [[nodiscard]] constexpr std::uint8_t at_top() const noexcept {
        return own_rest() && is_top_shape(shape) ? rest : contents;
    }
    [[nodiscard]] constexpr std::uint8_t at_bottom() const noexcept {
        return own_rest() && is_bottom_shape(shape) ? rest : contents;
    }

    friend constexpr bool operator==(const CellFill&, const CellFill&) = default;
};

}  // namespace sphorex
