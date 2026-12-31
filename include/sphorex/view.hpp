// Sphorex — what an eye sees of a ball of cells, and how finely it needs them.
//
//  * Culling. Geometry is culled in patches (Patch): a cone from the origin
//    with the farthest its geometry gets from there, and a sphere that holds
//    it. A View, the eye and the sides of its window, sees a patch unless the
//    patch lies wholly outside a side, or wholly behind an opaque ball around
//    the origin (over the horizon).
//  * Levels of detail. How large a cell looks follows from how near the eye
//    gets to it (nearest_distance()) and the pixels a radian of the view
//    takes (pixels_per_radian()). ChunkSelection picks its chunks by it.
//
// Nothing here depends on how the geometry is drawn: the eye, its window and
// its pixels are numbers.
#pragma once

#include "sphorex/types.hpp"

#include <array>
#include <span>

namespace sphorex {

// ---------------------------------------------------------------------------
// Culling
// ---------------------------------------------------------------------------

/// Bounds of some geometry that is culled together.
struct Patch {
    /// The cone from the origin that holds it, and the farthest it gets from there.
    Vec3 direction{0.0, 0.0, 1.0};
    double angle = 0.0;
    double highest = 0.0;
    /// The nearest it gets to the origin.
    double lowest = 0.0;
    /// A sphere that holds it.
    Vec3 center;
    double radius = 0.0;
};

/// Bounds of triangles or segments with these vertices (xyz each).
[[nodiscard]] Patch point_patch(std::span<const float> positions);
/// Bounds of what lies between two radii within a cone.
[[nodiscard]] Patch cone_patch(const Vec3& direction, double angle, double lowest, double highest);

/// What an eye sees.
struct View {
    Vec3 eye;
    /// Planes (a, b, c, d) of the sides of the window, through the eye: a
    /// point p is inside where a·x + b·y + c·z + d >= 0. Unit (a, b, c).
    std::array<std::array<double, 4>, 4> sides{};
    /// Ball around the origin that hides what is behind it (0: none).
    double opaque_radius = 0.0;
    /// How far out of a side a patch still counts as seen (m), for the rounding
    /// of the sides; under 0, a share of the ball's radius, for those of a
    /// matrix of floats. That is 64 m on the Earth: far too much for sides
    /// taken in doubles from an eye on the ground, all around which would be
    /// seen.
    double slack_m = -1.0;

    /// `clip`: the matrix from the world to clip space, by columns (as OpenGL
    /// takes it). Only its x, y and w rows are used: there are no near and
    /// far planes.
    View(const Vec3& eye, std::span<const float, 16> clip, double opaque_radius);

    /// False only if none of the patch can be seen.
    [[nodiscard]] bool sees(const Patch& patch) const;
};

// ---------------------------------------------------------------------------
// Levels of detail
// ---------------------------------------------------------------------------

/// The cells are drawn up to this size (in pixels, the side of a square of
/// their area) where they are nearest to the eye: the triangles of their
/// edges are about twice as long, and from 4 pixels on coasts begin to show them.
inline constexpr double kDetailPixels = 3.0;

/// Pixels that a radian of the view takes, for a window `pixels` high whose
/// height spans `fovy` radians. Less field of view (a zoom) is more pixels.
[[nodiscard]] double pixels_per_radian(double fovy, double pixels);

/// The point of a patch nearest to the eye: within its cone and between its
/// lowest and highest radius (the eye itself, from within).
[[nodiscard]] Vec3 nearest_point(const Vec3& eye, const Patch& patch);
/// How near the eye gets to a patch (to nearest_point()). Never more than
/// the distance to any of its geometry.
[[nodiscard]] double nearest_distance(const Vec3& eye, const Patch& patch);

}  // namespace sphorex
