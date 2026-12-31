// Sphorex — the sphere in quadrilaterals: the triangles of the grid
// (grid.hpp), two by two.
//
// Every triangle of a depth shares its longest edge, the one bisected next,
// with one other of the same depth: the two make a quadrilateral, about a
// square. Those of two depths finer are its quarters, so the quads of the
// depths of one parity nest, 4 in each:
//   * Of even depths, the 24 of depth 0 are the quarters of the faces of a
//     cube, each from the middle of a face to a corner of the cube.
//   * Of odd depths, the 48 of depth 1 are the quarters of the 12 rhombs of a
//     rhombic dodecahedron: turned by 45° from those of even depths.
// 4 quads meet at each corner, but 3 at the 8 corners of the cube. Their
// corners are vertices of the triangles, to the bit.
//
// A quad is a base (0..23 of even depths, 0..47 of odd ones) and a path: two
// bits for each quartering, the first highest. The corners of a quad are 0 to
// 3, counter-clockwise from outside, and a quarter keeps the numbers of its
// parent's: its own corner k is towards the parent's. So a base has axes, x from
// corner 0 to 1 and y from 0 to 3, which run through all the quads within it;
// the two bits are x and, higher, y, and a path is x and y with their bits
// interleaved (Morton's order).
#pragma once

#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <compare>
#include <cstdint>
#include <utility>
#include <vector>

namespace sphorex {

/// A quadrilateral of the unit sphere.
struct SphericalQuad {
    std::array<Vec3, 4> at;  ///< its corners, counter-clockwise from outside
    /// Of its two triangles, the first has its apex (SphericalTri::a) at this
    /// corner, 0 or 1, and the other at the one opposite; the edge they share
    /// joins the other two.
    std::uint8_t apex = 0;

    [[nodiscard]] std::array<SphericalTri, 2> halves() const {
        const std::size_t k = apex;
        return {SphericalTri{at[k], at[k + 1], at[(k + 3) % 4]}, SphericalTri{at[k + 2], at[(k + 3) % 4], at[k + 1]}};
    }
    /// Its quarters, by their two bits of the path.
    [[nodiscard]] std::array<SphericalQuad, 4> quarters() const;
    /// Edge `e` (0..3), from corner e to the next.
    [[nodiscard]] std::pair<Vec3, Vec3> edge(int e) const {
        const auto k = static_cast<std::size_t>(e);
        return {at[k], at[(k + 1) % 4]};
    }
    /// normalize(the sum of its corners).
    [[nodiscard]] Vec3 middle() const { return (at[0] + at[1] + at[2] + at[3]).normalized(); }
    /// Area (steradians), of its two triangles.
    [[nodiscard]] double area() const;
    /// Its area centroid, on the sphere (SphericalTri::centroid()).
    [[nodiscard]] Vec3 centroid() const;
    /// The corner whose quarter holds a direction within it. One between
    /// quarters goes to one of them, always the same.
    [[nodiscard]] std::uint32_t corner_holding(const Vec3& dir) const;
    /// The quarter at a corner: quarters()[quad_digit(corner)].
    [[nodiscard]] SphericalQuad quarter(std::uint32_t corner) const;

    /// Where a direction is in it, each from 0 to 1: x from corner 0 to 1 (and
    /// from 3 to 2) and y from 0 to 3. The ray towards the direction meets the
    /// bilinear patch of its corners there. On an edge one is 0 or 1 and the
    /// other goes along the chord, the same from the quad across: what is
    /// bilinear in them within each quad is continuous over the sphere.
    ///
    /// Along any great circle each only grows or only falls: a part of the quad
    /// bounded by some lies within the x and the y of its corners.
    struct Place {
        double x = 0.0, y = 0.0;
        /// Of the quad's corners, summing to 1.
        [[nodiscard]] std::array<double, 4> weights() const {
            return {(1.0 - x) * (1.0 - y), x * (1.0 - y), x * y, (1.0 - x) * y};
        }
    };
    [[nodiscard]] Place place(const Vec3& unit_dir) const;
};

/// A quad of a depth.
struct QuadPath {
    std::uint8_t base = 0;
    std::uint64_t path = 0;

    friend constexpr auto operator<=>(const QuadPath&, const QuadPath&) = default;
};
/// A triangle of a depth: base (0..47) and bisection path, as in CellId.
struct TrianglePath {
    std::uint8_t base = 0;
    std::uint64_t path = 0;

    friend constexpr auto operator<=>(const TrianglePath&, const TrianglePath&) = default;
};

/// Bases of the quads of a depth: 24, or 48 if it is odd.
[[nodiscard]] constexpr int quad_bases(int depth) noexcept { return (depth & 1) != 0 ? 48 : 24; }
/// Bits of a path at a depth.
[[nodiscard]] constexpr int quad_bits(int depth) noexcept { return depth & ~1; }

/// The corner of its parent a quad with these two last bits is at, and back.
[[nodiscard]] constexpr std::uint32_t quad_corner(std::uint64_t bits) noexcept {
    return static_cast<std::uint32_t>((bits & 1u) != 0 ? 1 + (bits >> 1 & 1u) : 3 * (bits >> 1 & 1u));
}
[[nodiscard]] constexpr std::uint64_t quad_digit(std::uint32_t corner) noexcept {
    return corner == 0 ? 0u : corner == 1 ? 1u : corner == 2 ? 3u : 2u;
}

/// The quad at a path from its base. Throws std::invalid_argument unless 0 ≤
/// depth ≤ kMaxDeepDepth, the base is one of its and the path has no bits past
/// quad_bits(depth).
[[nodiscard]] SphericalQuad path_quad(int base, int depth, std::uint64_t path);

/// The quad a triangle is half of.
[[nodiscard]] QuadPath quad_of(const TrianglePath& triangle, int depth);
/// The two triangles of a quad, in the order of SphericalQuad::halves().
[[nodiscard]] std::array<TrianglePath, 2> triangles_of(const QuadPath& quad, int depth);

/// A quad across an edge, and which of its edges it is.
struct QuadAcross {
    QuadPath quad;
    int edge = 0;
};
/// The quad of the same depth across edge `e` (SphericalQuad::edge()) of
/// one. Nothing is measured: it is found by its place in the base.
[[nodiscard]] QuadAcross quad_across(const QuadPath& quad, int depth, int edge);

/// The quad of a depth that holds a direction (any length but 0, which is
/// +x), and its corners. One on an edge goes to one of them, always the same.
struct QuadHolding {
    QuadPath path;
    SphericalQuad quad;
};
[[nodiscard]] QuadHolding quad_holding(const Vec3& dir, int depth);
/// That `quarterings` steps finer than one that holds the direction, within it.
[[nodiscard]] QuadHolding quad_holding(const QuadHolding& from, const Vec3& dir, int quarterings);

/// The quads of a depth `to` ≤ `from` that hold each of the two triangles of
/// one of depth `from`: twice the same if both are of one parity.
[[nodiscard]] std::array<QuadPath, 2> quads_over(const QuadPath& quad, int from, int to);
/// The quads of a depth `to`, coarser or finer, that a quad of depth `from`
/// (with the corners `quad`) shares some of its area with, by path: those
/// within it if both are of one parity and `to` is the finer.
[[nodiscard]] std::vector<QuadHolding> quads_reached(const QuadPath& path, const SphericalQuad& quad, int from, int to);

}  // namespace sphorex
