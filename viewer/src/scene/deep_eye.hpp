// Sphorex Viewer — the eye over a deep planet and the camera it is in: on the
// surface, in orbit (DeepOrbit) or isometric (DeepIso); how it goes from one to
// another, and back to where it was. It knows nothing of the window:
// deep_app.cpp reads the keys and the mouse for it.
#pragma once

#include "scene/deep_controls.hpp"

#include <optional>

namespace sphorex::viewer {

class DeepEye {
public:
    /// On the surface. In orbit it will keep `least_orbit_m` over the sea at
    /// least.
    DeepEye(const DeepCamera& at, double least_orbit_m) : camera(at), left_(at), least_orbit_m_(least_orbit_m) {}

    /// Where it is now and how it looks, whichever camera it is in.
    DeepCamera camera;

    [[nodiscard]] DeepCameraMode mode() const noexcept {
        return orbit_ ? DeepCameraMode::Orbit : iso_ ? DeepCameraMode::Isometric : DeepCameraMode::Surface;
    }
    /// In orbit or in the isometric view: it is off the surface, and the
    /// mouse moves the planet under it.
    [[nodiscard]] bool from_above() const noexcept { return mode() != DeepCameraMode::Surface; }
    /// In sight of the surface around it: on it, or flying between it and
    /// orbit.
    [[nodiscard]] bool near_surface() const noexcept {
        return !iso_ && (!orbit_ || orbit_->height() < orbit_->least_m());
    }
    /// The orbit and the isometric view while it is in them, else null.
    [[nodiscard]] DeepOrbit* orbit() noexcept { return orbit_ ? &*orbit_ : nullptr; }
    [[nodiscard]] const DeepOrbit* orbit() const noexcept { return orbit_ ? &*orbit_ : nullptr; }
    [[nodiscard]] DeepIso* iso() noexcept { return iso_ ? &*iso_ : nullptr; }
    [[nodiscard]] const DeepIso* iso() const noexcept { return iso_ ? &*iso_ : nullptr; }
    /// The eye left on the surface, to go back to.
    [[nodiscard]] const DeepCamera& left() const noexcept { return left_; }

    /// To another camera: to the surface, back to where it was, with its
    /// zoom; to the others, flying over where it is.
    void go_to(DeepCameraMode to, const DeepWorld& world);
    /// In orbit, or in the isometric view from `distance_m`, from the start:
    /// there at once.
    void start_in_orbit(const DeepWorld& world);
    void start_isometric(const DeepWorld& world, double distance_m, double pixels_high);

    /// From above, a click at a point of the window (as DeepOrbit::pick()):
    /// flies down to stand there, `eye_height` over the ground or the water.
    void click(const DeepWorld& world, double x, double y, double aspect, double eye_height);
    /// From above, moves as `input` asks (its look in pixels of a window
    /// `pixels_high`). True once a flight down is over, to land().
    [[nodiscard]] bool step(const DeepWorld& world, const DeepInput& input, double pixels_high, double dt);
    /// Stays on the surface, where the flight down left it.
    void land() noexcept;

    /// How high the eye, and that left on the surface, are over the ground.
    struct Heights {
        double camera, left;
    };
    [[nodiscard]] Heights heights_over(const DeepWorld& world) const;
    /// Puts them as high over ground made again (from above, the eye stays
    /// where it is).
    void keep_heights(const DeepWorld& world, const Heights& heights);

private:
    DeepCamera left_;
    std::optional<DeepOrbit> orbit_;
    std::optional<DeepIso> iso_;  ///< never with orbit_
    double least_orbit_m_;
};

}  // namespace sphorex::viewer
