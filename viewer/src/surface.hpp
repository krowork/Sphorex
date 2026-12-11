// Sphorex Viewer — standing and walking on the planet, for the surface camera.
// Free of any windowing dependency, like scene.hpp.
#pragma once

#include "scene.hpp"

#include <cstddef>
#include <vector>

namespace sphorex::viewer {

/// Whether there is a surface to stand on: that of a planet left whole.
[[nodiscard]] bool surface_fits(const ViewSettings& settings);

/// The columns of dry land: no sea, sea ice, river or lake on them, even if
/// the water is hidden.
[[nodiscard]] std::vector<std::size_t> land_columns(const Scene& scene);

/// Someone on the planet's surface, who walks, falls and jumps. The ground are
/// the tops of the columns, whose cells are the steps between them: one is
/// climbed by walking, up to kJumpShells by jumping, and more not at all.
class Walker {
public:
    static constexpr double kClimbShells = 1.0;
    static constexpr double kJumpShells = 3.0;
    static constexpr double kRunFactor = 2.5;  ///< speed of running over that of walking

    /// In the middle of a column of the scene's planet.
    Walker(const Scene& scene, std::size_t column);

    /// Stays at the same place of another scene, on its ground.
    void settle(const Scene& scene);

    /// Lets some time pass. `way`: where to walk to, any vector along the
    /// ground (its length, up to 1, is the share of the full speed). `run`: faster, over the same steps.
    void move(const Scene& scene, const Vec3& way, bool jump, double seconds, bool run = false);

    /// Unit direction from the planet's centre.
    [[nodiscard]] const Vec3& up() const { return up_; }
    /// Radius of the feet.
    [[nodiscard]] double feet() const { return feet_; }
    [[nodiscard]] bool on_ground() const { return on_ground_; }
    [[nodiscard]] Vec3 eye() const { return up_ * (feet_ + eye_height_ + lag_); }
    [[nodiscard]] double eye_height() const { return eye_height_; }
    /// Distance kept to the walls.
    [[nodiscard]] double body_radius() const { return body_radius_; }

private:
    /// Sets its size, in proportion to the scene's cells.
    void measure(const Scene& scene);
    /// Radius of the highest ground under the body when it is towards `up`.
    [[nodiscard]] double ground(const Scene& scene, const Vec3& up) const;
    /// Walks this far, along the walls in the way; a short distance.
    void step(const Scene& scene, const Vec3& way, double distance);
    /// Sets the feet on the ground at once; the eye follows little by little.
    void set_feet(double radius);

    Vec3 up_{0.0, 0.0, 1.0};
    double feet_ = 1.0;
    double rise_ = 0.0;  ///< vertical speed (radius units per second)
    bool on_ground_ = true;
    double lag_ = 0.0;   ///< of the eye over its place, after a step up or down

    double shell_ = 0.0;  ///< mean thickness of a shell: the height of a step
    double eye_height_ = 0.0;
    double body_radius_ = 0.0;
};

}  // namespace sphorex::viewer
