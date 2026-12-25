// Sphorex Viewer — how the eye moves over a deep planet (deep_app.cpp reads
// the keys and the mouse into a DeepInput): flying, or walking on the ground
// with gravity, never into anything solid; and when it is an hour of its day.
#pragma once

#include "deep_world.hpp"

#include <algorithm>
#include <optional>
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
/// meets. Walking, it climbs steps of up to a cell or so, falls, and, on
/// the ground, keeps its feet on its top, up and down the slopes of the
/// cells and steps down of up to 0.6 m; it moves and falls in parts of half a cell, so as not to go through thin walls
/// or floors (flying, in one).
class DeepWalker {
public:
    /// Of the eye over the feet (m).
    static constexpr double kEyeHeight = 1.7;
    static constexpr double kGravity = 9.81;  ///< m/s²
    static constexpr double kJumpSpeed = 5.0;  ///< m/s

    void step(const DeepWorld& world, DeepCamera& camera, const DeepInput& input, double dt);

    /// Is some of the body in a cell? Filled, it would hold it fast.
    [[nodiscard]] bool occupies(const DeepWorld& world, const DeepCamera& camera, const DeepCellId& cell) const;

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
/// up. The mouse dragged (or W A S D) turns the planet under it, the slower
/// the nearer it is; the wheel brings it nearer or farther. It eases to
/// where it is asked to be, or flies to a place clicked on (fly_to()).
class DeepOrbit {
public:
    /// Over the sea, at least `least_m` (over the air and the clouds) and at
    /// most kMostRadii of its radius.
    static constexpr double kMostRadii = 20.0;
    /// Where it goes on starting: so high that the whole planet is in view.
    static constexpr double kStartRadii = 2.0;

    /// Starts over where `camera` is, flying up from it to kStartRadii in
    /// kRiseS, turning to look straight down with the north up (with the
    /// ground under it `ground_radius` from the centre; 0: the sea's); or
    /// there already (`at_once`).
    void start(const DeepCamera& camera, double sea_radius, double least_m, bool at_once = false,
               double ground_radius = 0.0);
    /// How long the flight up from the surface takes (s): slow, so that what
    /// is seen from higher has the time to be made.
    static constexpr double kRiseS = 8.0;
    /// Moves as `input` asks, and puts the camera where it is now.
    void step(DeepCamera& camera, const DeepInput& input, double dt);

    /// Its height over the sea now (m), and that it eases to.
    [[nodiscard]] double height() const noexcept { return height_; }
    [[nodiscard]] double height_asked() const noexcept { return to_height_; }
    /// Asks for a height over the sea (m), within least_m() and most_m();
    /// a flight stops where it is.
    void set_height(double height_m) noexcept {
        stop_flight();
        to_height_ = std::clamp(height_m, least_m_, most_m());
    }
    /// Landed, the eye looks this much under the horizon (radians).
    static constexpr double kLandPitch = -0.1;
    /// Flies down to a place (a direction, need not be unit) whose ground is
    /// `ground_radius` from the centre, to `eye_height` over it: along the
    /// great circle, rising on the way the farther it goes, then down,
    /// turning to look at the horizon to the north (or as `heading` and
    /// `pitch` say, in radians). In kFlyLeastS to kFlyMostS; then it has
    /// landed(), for the eye to stand there. A drag, a key or the wheel
    /// stops it where it is, in orbit.
    void fly_to(const Vec3& place, double ground_radius, double eye_height, double heading = 0.0,
                double pitch = kLandPitch);
    [[nodiscard]] bool flying() const noexcept { return flight_.has_value(); }
    [[nodiscard]] bool landed() const noexcept { return landed_; }
    static constexpr double kFlyLeastS = 4.0;
    static constexpr double kFlyMostS = 6.0;

    /// The place on the sea's sphere seen at a point of the window, from
    /// its centre (`x` to the right, `y` up, each from -1 to 1 across it)
    /// by `camera`, in a window `aspect` times as wide as high; none off the
    /// planet.
    [[nodiscard]] std::optional<Vec3> pick(const DeepCamera& camera, double x, double y, double aspect) const;
    [[nodiscard]] double least_m() const noexcept { return least_m_; }
    [[nodiscard]] double most_m() const noexcept { return kMostRadii * sea_radius_; }
    /// Latitude and longitude under it now (radians).
    /// Turns the planet under the eye at once: the eye goes `east` radians
    /// to the east (as --record-spin does between frames).
    void spin(DeepCamera& camera, double east);
    [[nodiscard]] double latitude() const noexcept { return lat_; }
    [[nodiscard]] double longitude() const noexcept { return lon_; }

private:
    struct Flight {
        Vec3 from, to;  ///< unit directions
        double ground_radius;
        double from_over, to_over;  ///< the eye's height over that ground (m)
        double far;        ///< how far across: 1 to the far side of the planet
        double down_from;  ///< the share of the time the way up or down starts at
        double seconds;
        bool lands;        ///< down to the surface, or up from it
        /// The way the eye looks near the ground (high, straight down with
        /// the north up), and from how high (m).
        double low_heading, low_pitch, low_over;
        double t = 0.0;
    };
    void stop_flight() noexcept;
    void fly(DeepCamera& camera, double dt);

    std::optional<Flight> flight_;
    bool landed_ = false;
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
