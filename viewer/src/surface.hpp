// Sphorex Viewer — standing and walking on the planet, for the surface camera.
// Free of any windowing dependency, like scene.hpp.
#pragma once

#include "scene.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sphorex::viewer {

/// Whether there is a surface to stand on: that of a planet left whole.
[[nodiscard]] bool surface_fits(const ViewSettings& settings);

/// The columns of dry land: no sea, sea ice, river or lake on them, even if
/// the water is hidden.
[[nodiscard]] std::vector<std::size_t> land_columns(const Scene& scene);

/// Someone on the planet's surface, who walks, falls, jumps and swims. The
/// ground are the tops of the columns, whose cells are the steps between them:
/// one is climbed by walking, up to kJumpShells by jumping, and more not at
/// all. Water at least kDeepShells deep is no ground: its bottom is, and in
/// it one floats and swims, under the water if one dives; out of it, onto
/// ground up to kClimbShells over the water.
class Walker {
public:
    static constexpr double kClimbShells = 1.0;
    static constexpr double kJumpShells = 3.0;
    static constexpr std::uint32_t kDeepShells = 2;
    static constexpr double kRunFactor = 2.5;  ///< speed of running over that of walking

    /// In the middle of a column of the scene's planet.
    Walker(const Scene& scene, std::size_t column);

    /// Stays at the same place of another scene, on its ground.
    void settle(const Scene& scene);
    /// Stands on cells `extra` depths finer than the planet's, as they are
    /// drawn where it is (refine.hpp): on the ground of each column moved
    /// up or down as far as their rock is (finer_rock()). 0: the planet's.
    /// It steps onto that ground at once, or falls onto it.
    void set_finer(const Scene& scene, int extra);
    [[nodiscard]] int finer() const { return finer_; }

    /// Lets some time pass. `way`: where to walk to, any vector along the
    /// ground (its length, up to 1, is the share of the full speed). `run`: faster, over the same steps.
    /// `swim`: in the water, up (1) or down (-1) or between; with none, it floats up.
    void move(const Scene& scene, const Vec3& way, bool jump, double seconds, bool run = false, double swim = 0.0);

    /// Unit direction from the planet's centre.
    [[nodiscard]] const Vec3& up() const { return up_; }
    /// Radius of the feet.
    [[nodiscard]] double feet() const { return feet_; }
    [[nodiscard]] bool on_ground() const { return on_ground_; }
    [[nodiscard]] bool in_water() const { return in_water_; }
    /// Whether the eye is under the water's surface.
    [[nodiscard]] bool under_water() const { return surface_ > 0.0 && feet_ + body_ + lag_ < surface_; }
    [[nodiscard]] Vec3 eye() const { return up_ * (feet_ + body_ + lag_); }
    /// Of the eye over the feet, standing (swimming, it is lower).
    [[nodiscard]] double eye_height() const { return eye_height_; }
    /// Distance kept to the walls.
    [[nodiscard]] double body_radius() const { return body_radius_; }

private:
    /// Sets its size, in proportion to the scene's cells.
    void measure(const Scene& scene);
    /// The column towards `dir`, if any. That of the last call is tried first:
    /// the walker is mostly over the same one.
    [[nodiscard]] std::optional<std::size_t> column_at(const Scene& scene, const Vec3& dir) const;
    /// Radius of the highest ground under the body when it is towards `up`.
    [[nodiscard]] double ground(const Scene& scene, const Vec3& up) const;
    /// Shells under what can be stood on towards `dir`, of a column (as
    /// column_at() gives it), on the finer cells if it stands on them.
    [[nodiscard]] std::uint32_t standing_shells(const Scene& scene, std::size_t column, const Vec3& dir) const;
    /// Walks this far, along the walls in the way; a short distance.
    void step(const Scene& scene, const Vec3& way, double distance);
    /// Sets the feet on the ground at once; the eye follows little by little.
    void set_feet(double radius);
    /// Starts or stops swimming, the eye following little by little.
    void set_in_water(bool in_water);
    /// Limits the lag of the eye so that it stays over the feet.
    void keep_eye_up();
    /// Radius of the surface of the deep water over the column towards `up`, 0 if none.
    [[nodiscard]] double water_surface(const Scene& scene, const Vec3& up) const;

    Vec3 up_{0.0, 0.0, 1.0};
    double feet_ = 1.0;
    double rise_ = 0.0;  ///< vertical speed (radius units per second)
    bool on_ground_ = true;
    bool in_water_ = false;  ///< swimming, with the feet under the water's surface
    double surface_ = 0.0;   ///< of the deep water where it is (0: none)
    double body_ = 0.0;      ///< height of the eye over the feet now
    double lag_ = 0.0;   ///< of the eye over its place, after a step up or down

    double shell_ = 0.0;  ///< mean thickness of a shell: the height of a step
    double eye_height_ = 0.0;
    double swim_height_ = 0.0;  ///< of the eye over the feet, swimming
    double body_radius_ = 0.0;
    int finer_ = 0;

    // The column column_at() found last, and the depth of its grid.
    mutable std::size_t last_column_ = 0;
    mutable int last_depth_ = -1;
};

}  // namespace sphorex::viewer
