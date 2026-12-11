// Sphorex Viewer — what the shadows that the star casts around the surface
// camera are worked out from. Free of any windowing dependency, like scene.hpp.
#pragma once

#include "culling.hpp"
#include "scene.hpp"

#include <array>

namespace sphorex::viewer {

/// A square of the view from the star, with the depths of what casts shadows
/// over the surroundings of the camera.
struct ShadowBox {
    Vec3 east, north;  ///< unit axes of the square
    Vec3 star;         ///< unit direction to the star, across it
    Vec3 center;
    double reach = 0.0;  ///< half the side of the square
    double texel = 0.0;  ///< side of each of its texels
    /// The matrix from the world to its clip space, by columns. The nearest
    /// depth is over the whole scene, so that nothing that casts is left out.
    std::array<float, 16> clip{};

    /// False only if none of the patch casts a shadow within `reach` of the center.
    [[nodiscard]] bool casts(const Patch& patch) const;
};

inline constexpr int kShadowBoxes = 3;

/// Boxes around an eye, each larger and coarser than the one before: the first
/// one is for the ground at its feet and the last one holds all that it can see.
/// `texels`: per side of a box. `lowest` and `highest`: radii between which
/// lies what is drawn.
[[nodiscard]] std::array<ShadowBox, kShadowBoxes> shadow_boxes(const Vec3& eye, double eye_height, const Vec3& star,
                                                               double lowest, double highest, int texels);

}  // namespace sphorex::viewer
