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
    /// True if this box, once drawn, still gives the shadows that `wanted`
    /// would: as large, from a star less than half a texel of it away, and
    /// near enough to hold what `wanted` holds (its depths reach that far).
    /// Both are on the same grid of texels, so where they overlap they hold
    /// the same depths.
    [[nodiscard]] bool stands_for(const ShadowBox& wanted) const;
};

/// A box is drawn again once the eye is this share of its reach away from
/// where it was drawn for, and its depths go this much farther than its reach.
inline constexpr double kShadowBoxSlack = 1.0 / 16.0;

inline constexpr int kShadowBoxes = 3;
inline constexpr double kShadowReachSteps = 16.0;

/// Boxes around an eye, each larger and coarser than the one before: the first
/// one is for the ground at its feet and the last one holds all that it can see.
/// Their sizes go by steps (kShadowReachSteps a doubling), so that they stay
/// as they are while the eye walks up and down.
/// `texels`: per side of a box. `lowest` and `highest`: radii between which
/// lies what is drawn.
[[nodiscard]] std::array<ShadowBox, kShadowBoxes> shadow_boxes(const Vec3& eye, double eye_height, const Vec3& star,
                                                               double lowest, double highest, int texels);

/// Which boxes of the shadow map to draw again. Each box keeps the shadows of
/// the place and moment it was drawn for, which the faces look up through its
/// own matrix: one drawn a few frames ago is a little late, not wrong. So only
/// the boxes whose sources changed are drawn again, and few in each frame: a
/// box that still stands for the one wanted (ShadowBox::stands_for()) is kept,
/// and only the map of its clouds is drawn again when they change.
class ShadowRefresh {
public:
    /// What the boxes are drawn from, besides where they are.
    struct Sources {
        unsigned long long faces = 0;   ///< revision of the faces that cast them
        unsigned long long clouds = 0;  ///< revision of the clouds that cast them (0: none)
        double fade = 0.0;              ///< between the clouds before and those (see draw_clouds())

        friend bool operator==(const Sources&, const Sources&) = default;
    };

    /// What of each box to draw now.
    struct Due {
        std::array<bool, kShadowBoxes> depths{};  ///< the box, as wanted, with the depths of the faces
        std::array<bool, kShadowBoxes> clouds{};  ///< what its clouds let through (also when its depths are)
    };

    /// What to draw now of the `wanted` boxes, from these sources: all of
    /// them if the faces changed, or none was ever drawn; else, of the one
    /// drawn longest ago of those that changed, if any, its depths if it no
    /// longer stands for the one wanted, and its clouds. Takes those as drawn.
    [[nodiscard]] Due due(const std::array<ShadowBox, kShadowBoxes>& wanted, const Sources& sources);
    /// Forgets what was drawn: all boxes are due next time.
    void reset() { *this = ShadowRefresh{}; }

private:
    struct Drawn {
        ShadowBox box;
        Sources sources;
        unsigned long long frame = 0;  ///< when (0: never)
    };
    std::array<Drawn, kShadowBoxes> drawn_{};
    unsigned long long frame_ = 0;
};

}  // namespace sphorex::viewer
