// Sphorex Viewer — the cameras the viewer looks through: the orbit camera, the
// surface camera and the flight from one to the other. It needs raylib's
// Camera3D but no window, so it can be tested.
#pragma once

#include "camera.hpp"
#include "flight.hpp"

#include <raylib.h>

#include <optional>

namespace sphorex::viewer {

class CameraRig {
public:
    OrbitCamera orbit;
    /// Kept while in orbit, to go back to it; unset until first used. It is
    /// set whenever on_surface().
    std::optional<SurfaceCamera> surface;

    /// The surface camera is in use, instead of the orbit one, or the camera
    /// flies from one to the other.
    [[nodiscard]] bool on_surface() const { return on_surface_; }
    /// Changes the camera in use at once, ending any flight. Returns whether
    /// it changed (nothing does if it was already in use).
    bool use_surface(bool on);

    /// Begins the flight down to the surface camera (`landing`) or back to
    /// orbit; it must be on_surface(). Returns false, and begins none, if
    /// there is no way over the ground (see FlightPath::fits()). `top`:
    /// radius that no ground rises over.
    bool fly(bool landing, double top);
    [[nodiscard]] bool flying() const { return flight_.has_value(); }
    /// Turns the flight under way back the way it came.
    void turn_back() { flight_->landing = !flight_->landing; }
    /// Lets some time of the flight under way pass. Once it has arrived, ends
    /// it and returns where: true on the surface, false in orbit.
    std::optional<bool> advance(double seconds);
    /// Where the flight under way is, if any.
    [[nodiscard]] std::optional<FlightPath::Point> flight_point() const;

    /// From 0 = in orbit to 1 = on the surface, smoothly along a flight.
    [[nodiscard]] double descent() const;
    /// How much of what is only seen from the surface shows (the air and the
    /// shadows): none in orbit, coming little by little over the last half of
    /// the way down.
    [[nodiscard]] double arrival() const;

    /// The camera in use.
    [[nodiscard]] Camera3D camera() const;

private:
    bool on_surface_ = false;
    std::optional<Flight> flight_;  ///< under way, if any
};

}  // namespace sphorex::viewer
