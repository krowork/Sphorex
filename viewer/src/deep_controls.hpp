// Sphorex Viewer — how the eye moves over a deep planet (deep_app.cpp reads
// the keys and the mouse into a DeepInput): flying, or walking on the ground
// with gravity, never into anything solid; and when it is an hour of its day.
#pragma once

#include "deep_world.hpp"

#include <algorithm>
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
    /// Walks (or flies), from at rest.
    void set_walking(bool walking) noexcept {
        walking_ = walking;
        fall_ = 0.0;
    }
    /// The speed it moves at (m/s; the wheel changes it).
    [[nodiscard]] double speed() const noexcept { return speed_; }
    /// Walking, how fast it goes up (m/s; falling, < 0).
    [[nodiscard]] double fall() const noexcept { return fall_; }

private:
    double speed_ = 6.0;
    bool walking_ = false;
    double fall_ = 0.0;
};

/// An eye in orbit round a deep planet: over a latitude and longitude, some
/// height over its sea, looking straight down at its centre with the north
/// up. The mouse (or W A S D) turns the planet under it, as if dragged, the
/// slower the nearer it is; the wheel brings it nearer or farther. It eases
/// to where it is asked to be.
class DeepOrbit {
public:
    /// Over the sea, at least `least_m` (over the air and the clouds) and at
    /// most kMostRadii of its radius.
    static constexpr double kMostRadii = 20.0;
    /// Where it goes on starting: so high that the whole planet is in view.
    static constexpr double kStartRadii = 2.0;

    /// Starts over where `camera` is, from its height (at least the least)
    /// going out to kStartRadii, or there already (`at_once`).
    void start(const DeepCamera& camera, double sea_radius, double least_m, bool at_once = false);
    /// Moves as `input` asks, and puts the camera where it is now.
    void step(DeepCamera& camera, const DeepInput& input, double dt);

    /// Its height over the sea now (m), and that it eases to.
    [[nodiscard]] double height() const noexcept { return height_; }
    [[nodiscard]] double height_asked() const noexcept { return to_height_; }
    /// Asks for a height over the sea (m), within least_m() and most_m().
    void set_height(double height_m) noexcept { to_height_ = std::clamp(height_m, least_m_, most_m()); }
    [[nodiscard]] double least_m() const noexcept { return least_m_; }
    [[nodiscard]] double most_m() const noexcept { return kMostRadii * sea_radius_; }
    /// Latitude and longitude under it now (radians).
    [[nodiscard]] double latitude() const noexcept { return lat_; }
    [[nodiscard]] double longitude() const noexcept { return lon_; }

private:
    double sea_radius_ = 1.0;
    double least_m_ = 0.0;
    double lat_ = 0.0, lon_ = 0.0, height_ = 1.0;
    double to_lat_ = 0.0, to_lon_ = 0.0, to_height_ = 1.0;
};

/// The first time from `t_days` on when the star's local hour at a place (a
/// direction, need not be unit) is `hour`; `t_days` itself where the star
/// stands still in the sky (a tidally locked planet).
[[nodiscard]] double time_at_hour(const star::StarSystem& star, double t_days, const Vec3& place, double hour);

}  // namespace sphorex::viewer
