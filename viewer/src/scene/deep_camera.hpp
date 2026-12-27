// Sphorex Viewer — an eye over a planet of cells of a metre (DeepWorld):
// where it is, which way it looks, and how it moves and turns.
#pragma once

#include <sphorex/sphorex.hpp>

#include <algorithm>

namespace sphorex::viewer {

/// The cameras: on the surface, isometric (DeepIso) and in orbit (DeepOrbit).
enum class DeepCameraMode { Surface, Isometric, Orbit };

/// An eye over a planet: its place and which way it looks, from the north
/// towards the east (heading) and over the horizon (pitch).
struct DeepCamera {
    Vec3 eye;
    double heading = 0.0;  ///< radians
    double pitch = 0.0;    ///< radians, within ±89° (in orbit, -90°: straight down)
    double fovy = kWideFovy;  ///< radians, of the window's height
    /// How far ahead is what it looks at from afar (m), as DeepIso's eye does;
    /// 0: it looks around where it is.
    double focus_m = 0.0;

    /// Its field of view without a zoom (60°), and with the most, as through
    /// binoculars that show things 60 times bigger (1°).
    static constexpr double kWideFovy = 1.0471975511965976;
    static constexpr double kMostZoom = 60.0;
    /// How many times bigger than without the zoom, and setting it (within 1
    /// and kMostZoom).
    [[nodiscard]] double zoom() const noexcept { return kWideFovy / fovy; }
    void set_zoom(double zoom) noexcept { fovy = kWideFovy / std::clamp(zoom, 1.0, kMostZoom); }
    /// The field of view, but never narrower than without the zoom: what is
    /// picked all around the eye takes its detail from it, so that a zoom
    /// makes finer only what is in the window.
    [[nodiscard]] double wide_fovy() const noexcept { return std::max(fovy, kWideFovy); }
    /// The field of view the detail of what is in the window is picked for:
    /// with a zoom, it grows as the square root of it, not as the zoom, which
    /// along the horizon would ask for tens of thousands of chunks. So zoomed
    /// in, the far cells look larger than without it. Looking down at a place
    /// from afar (focus_m) there is no horizon in the window: in full then.
    [[nodiscard]] double detail_fovy() const noexcept {
        if (focus_m > 0.0) return fovy;
        return std::max(fovy, kWideFovy) / std::sqrt(std::max(1.0, zoom()));
    }

    /// The way it looks, and the directions to the right and up of the view.
    struct Frame {
        Vec3 ahead, right, up;
    };
    [[nodiscard]] Frame frame() const;
    /// The local vertical, east and north at the eye (north is +z where it can
    /// be).
    [[nodiscard]] Frame local() const;

    /// What it looks at from afar, or its own place.
    [[nodiscard]] Vec3 watched() const { return focus_m > 0.0 ? eye + frame().ahead * focus_m : eye; }

    /// Moves by metres along the view projected on the horizontal (forward),
    /// to its right and up the vertical.
    void move(double forward, double right, double up);
    /// Turns by radians, keeping the pitch within ±89°.
    void turn(double heading_change, double pitch_change);
};

}  // namespace sphorex::viewer
