// Sphorex Viewer — which parts of what is drawn can be seen: those in the
// window and not behind the planet. Free of any windowing dependency, like
// scene.hpp.
#pragma once

#include "scene.hpp"

#include <array>
#include <span>

namespace sphorex::viewer {

/// Bounds of some geometry that is culled together.
struct Patch {
    /// The cone from the origin that holds it, and the farthest it gets from there.
    Vec3 direction{0.0, 0.0, 1.0};
    double angle = 0.0;
    double highest = 0.0;
    /// A sphere that holds it.
    Vec3 center;
    double radius = 0.0;
};

/// Bounds of triangles or segments with these vertices (xyz each).
[[nodiscard]] Patch point_patch(std::span<const float> positions);
/// Bounds of what lies between two radii within a cone.
[[nodiscard]] Patch cone_patch(const Vec3& direction, double angle, double lowest, double highest);

/// The largest ball around the origin that a whole scene (see is_whole())
/// hides; 0 for any other scene.
[[nodiscard]] double opaque_radius(const Scene& scene);

/// What the camera sees.
struct View {
    Vec3 eye;
    /// Planes (a, b, c, d) of the sides of the window, through the eye: a
    /// point p is inside where a·x + b·y + c·z + d >= 0. Unit (a, b, c).
    std::array<std::array<double, 4>, 4> sides{};
    /// Ball around the origin that hides what is behind it (0: none).
    double opaque_radius = 0.0;

    /// `clip`: the matrix from the world to clip space, by columns.
    View(const Vec3& eye, std::span<const float, 16> clip, double opaque_radius);

    /// False only if none of the patch can be seen.
    [[nodiscard]] bool sees(const Patch& patch) const;
};

}  // namespace sphorex::viewer
