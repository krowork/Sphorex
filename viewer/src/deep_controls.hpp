// Sphorex Viewer — how the eye moves over a deep planet (deep_app.cpp reads
// the keys and the mouse into a DeepInput): flying, or walking on the ground
// with gravity, never into anything solid; and when it is an hour of its day.
#pragma once

#include "deep_world.hpp"

#include <sphorex/star/star_system.hpp>

namespace sphorex::viewer {

/// What is asked of the eye in a frame.
struct DeepInput {
    /// Each from -1 to 1: ahead (W, S), to the right (D, A) and, flying, up
    /// (Space, C).
    double forward = 0.0, right = 0.0, up = 0.0;
    bool fast = false;            ///< Shift
    bool jump = false;            ///< walking: Space pressed in this frame
    bool switch_walking = false;  ///< G
    /// The mouse's move (pixels; y down) and its wheel's (notches).
    double look_x = 0.0, look_y = 0.0, wheel = 0.0;
};

/// Moves an eye as a DeepInput asks, frame by frame: a body some half a
/// metre wide that keeps out of what is solid, going along the walls it
/// meets. Walking, it climbs steps of up to a cell or so, falls, and moves
/// and falls in parts of half a cell, so as not to go through thin walls
/// or floors (flying, in one).
class DeepWalker {
public:
    /// Of the eye over the feet (m).
    static constexpr double kEyeHeight = 1.7;
    static constexpr double kGravity = 9.81;  ///< m/s²
    static constexpr double kJumpSpeed = 5.0;  ///< m/s

    void step(const DeepWorld& world, DeepCamera& camera, const DeepInput& input, double dt);

    [[nodiscard]] bool walking() const noexcept { return walking_; }
    /// The speed it moves at (m/s; the wheel changes it).
    [[nodiscard]] double speed() const noexcept { return speed_; }
    /// Walking, how fast it goes up (m/s; falling, < 0).
    [[nodiscard]] double fall() const noexcept { return fall_; }

private:
    double speed_ = 6.0;
    bool walking_ = false;
    double fall_ = 0.0;
};

/// The first time from `t_days` on when the star's local hour at a place (a
/// direction, need not be unit) is `hour`; `t_days` itself where the star
/// stands still in the sky (a tidally locked planet).
[[nodiscard]] double time_at_hour(const star::StarSystem& star, double t_days, const Vec3& place, double hour);

}  // namespace sphorex::viewer
