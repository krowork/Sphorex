// Sphorex — spherical geometry: slerp, spherical triangles and bisection.
//
// Every operation works on unit directions (sphere of radius 1); the physical
// radius is applied later (see SphorexCell / mesh_builder). Polar coordinates
// are never used to partition the sphere, so there are no singularities at
// the poles. latitude() and tangent_frame() are only for reading positions
// off it, with z as the polar axis (+z = north).
#pragma once

#include "sphorex/types.hpp"

#include <array>
#include <utility>
#include <vector>

namespace sphorex {

/// Angle (radians, [0, π]) between two vectors. Uses atan2(|a×b|, a·b), which
/// is numerically stable even for very small angles or angles close to π.
[[nodiscard]] double angle_between(const Vec3& a, const Vec3& b);

/// Spherical interpolation between two unit directions. t = 0 → a, t = 1 → b,
/// and the swept angle is linear in t (constant angular speed).
/// For nearly parallel directions it falls back to normalized linear
/// interpolation. Undefined for antipodal directions (no Sphorex edge exceeds
/// 90°, so this never happens).
[[nodiscard]] Vec3 slerp(const Vec3& a, const Vec3& b, double t);

/// Geodesic midpoint (of the minor great-circle arc) between two unit
/// directions: slerp(a, b, 0.5), renormalized.
[[nodiscard]] Vec3 geodesic_midpoint(const Vec3& a, const Vec3& b);

/// Latitude (radians, [−π/2, π/2]) of a direction, with z as the polar axis:
/// atan2(z, √(x² + y²)), accurate near the poles as well. The direction need
/// not be unit length; the zero vector gives 0.
[[nodiscard]] double latitude(const Vec3& dir);

/// Local horizontal frame at a direction (z = polar axis): `up` is the unit
/// direction, `east` the unit tangent of increasing longitude and `north`
/// = up × east, the unit tangent towards +z. (east, north, up) is
/// right-handed. At the poles, where east is undefined, east = +x.
struct TangentFrame {
    Vec3 east;
    Vec3 north;
    Vec3 up;
};
[[nodiscard]] TangentFrame tangent_frame(const Vec3& dir);

/// Area (steradians) of the unit spherical triangle with vertices a, b, c,
/// using the Van Oosterom–Strackee formula:
///   tan(E/2) = |a·(b×c)| / (1 + a·b + b·c + c·a).
/// It is exact (not an approximation) and stable for small triangles.
[[nodiscard]] double spherical_triangle_area(const Vec3& a, const Vec3& b, const Vec3& c);

/// Spherical triangle with unit vertices.
///
/// Conventions (invariants maintained throughout Sphorex):
///  * Orientation: (a, b, c) counter-clockwise as seen from outside the
///    sphere, i.e. triple(a, b, c) > 0.
///  * Refinement edge: the edge b–c (opposite `a`). `bisect()` always splits at
///    the geodesic midpoint of b–c. In the 48 base triangles `a` is the
///    right-angle vertex and b–c is the hypotenuse (longest edge), so the first
///    split is exactly along the longest edge.
struct SphericalTri {
    Vec3 a;
    Vec3 b;
    Vec3 c;

    /// det[a b c]; > 0 for correctly oriented triangles.
    [[nodiscard]] double orientation() const { return triple(a, b, c); }

    /// Area in steradians (unit sphere).
    [[nodiscard]] double area() const { return spherical_triangle_area(a, b, c); }
    /// Area on a sphere of radius `radius`.
    [[nodiscard]] double area(double radius) const { return area() * radius * radius; }

    /// Arc lengths (radians) of the edges opposite a, b and c:
    /// {|bc|, |ca|, |ab|}.
    [[nodiscard]] std::array<double, 3> edge_lengths() const;

    /// Edge `e` (0..2), the one opposite vertex a, b or c: {b, c}, {c, a} or
    /// {a, b}, walked counter-clockwise. The order of edge_lengths() and of
    /// edge_neighbors().
    [[nodiscard]] std::pair<Vec3, Vec3> edge(int e) const {
        return e == 0 ? std::pair{b, c} : (e == 1 ? std::pair{c, a} : std::pair{a, b});
    }

    /// Interior angles (radians) at vertices a, b and c.
    [[nodiscard]] std::array<double, 3> angles() const;

    /// Cheap representative: normalize(a + b + c).
    [[nodiscard]] Vec3 vertex_centroid() const;

    /// First moment of the surface: ∫_T n dΩ (a vector).
    /// By Stokes' theorem, ∫_T n dΩ = ½ Σ_edges θ_e · n̂_e, where θ_e is the arc
    /// length and n̂_e the unit normal of the great-circle plane (u×v
    /// normalized, walking the boundary counter-clockwise).
    /// It is additive: the parent's moment is the sum of its two children's.
    [[nodiscard]] Vec3 area_moment() const;

    /// Area centroid projected onto the sphere: normalize(area_moment()).
    [[nodiscard]] Vec3 centroid() const;

    /// Does the triangle contain direction `dir` (need not be unit length)?
    /// It is inside when it lies on the inner side of the three edge planes
    /// with tolerance `eps` (eps > 0 includes the boundary, eps < 0 requires a
    /// strict interior) and in the same hemisphere as the triangle.
    [[nodiscard]] bool contains(const Vec3& dir, double eps = 1e-12) const;

    /// Bisection at the geodesic midpoint m of edge b–c.
    /// Children (both keep counter-clockwise orientation):
    ///   child0 = (m, a, b)   — contains b; its refinement edge is a–b
    ///   child1 = (m, c, a)   — contains c; its refinement edge is c–a
    /// This is the "newest vertex bisection" scheme: the new vertex becomes the
    /// apex and the opposite edge is split next. The plane separating the
    /// children is the great circle through m and a.
    [[nodiscard]] std::pair<SphericalTri, SphericalTri> bisect() const;

    /// Index (0 or 1) of the `bisect()` child containing `dir`. Boundaries are
    /// assigned to child 0, so the result is an exact partition.
    /// It is bit-for-bit consistent with `bisect()` (same midpoint).
    [[nodiscard]] int child_containing(const Vec3& dir) const;
};

/// Recursively subdivides `depth` levels: returns 2^depth triangles.
/// The index of each triangle in the vector is exactly its bisection path
/// (most significant bit = first bisection), which matches the `path` field of
/// CellId.
[[nodiscard]] std::vector<SphericalTri> subdivide(const SphericalTri& tri, int depth);

}  // namespace sphorex
