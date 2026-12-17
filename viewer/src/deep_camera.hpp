// Sphorex Viewer — an eye over a planet of cells of a metre (DeepWorld):
// where it is, which way it looks, and how it moves and turns.
#pragma once

#include <sphorex/sphorex.hpp>

namespace sphorex::viewer {

/// An eye over a planet: its place and which way it looks, from the north
/// towards the east (heading) and over the horizon (pitch).
struct DeepCamera {
    Vec3 eye;
    double heading = 0.0;  ///< radians
    double pitch = 0.0;    ///< radians, within ±89° (in orbit, -90°: straight down)
    double fovy = 1.0472;  ///< radians, of the window's height

    /// The way it looks, and the directions to the right and up of the view.
    struct Frame {
        Vec3 ahead, right, up;
    };
    [[nodiscard]] Frame frame() const;
    /// The local vertical, east and north at the eye (north is +z where it can
    /// be).
    [[nodiscard]] Frame local() const;

    /// Moves by metres along the view projected on the horizontal (forward),
    /// to its right and up the vertical.
    void move(double forward, double right, double up);
    /// Turns by radians, keeping the pitch within ±89°.
    void turn(double heading_change, double pitch_change);
};

}  // namespace sphorex::viewer
