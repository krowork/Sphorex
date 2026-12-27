#include "scene/deep_eye.hpp"

#include <cmath>

namespace sphorex::viewer {

namespace {

/// Come up from the isometric view, the orbit's window widens in about this (s).
constexpr double kWidenEaseS = 0.5;

/// From the centre to the ground or the water in a direction (m).
double surface_radius(const DeepWorld& world, const Vec3& dir) {
    return world.terrain().sea_radius() + world.surface_elevation(dir);
}

/// Moves a camera up or down to a height over the ground.
void keep_height(DeepCamera& camera, const DeepWorld& world, double height) {
    const double now = world.height_over_ground(camera.eye);
    camera.eye = camera.eye + camera.eye.normalized() * (height - now);
}

}  // namespace

void DeepEye::go_to(DeepCameraMode to, const DeepWorld& world) {
    const DeepCameraMode from = mode();
    if (to == from) return;
    if (from == DeepCameraMode::Surface) left_ = camera;
    orbit_.reset();
    iso_.reset();
    switch (to) {
        case DeepCameraMode::Surface: camera = left_; break;
        case DeepCameraMode::Orbit:
            // Up from the ground (or the water) under the eye.
            orbit_.emplace();
            orbit_->start(camera, world.terrain().sea_radius(), least_orbit_m_, false,
                          surface_radius(world, camera.eye.normalized()));
            camera.focus_m = 0.0;
            // The zoom is the binoculars', on the surface.
            if (from == DeepCameraMode::Surface) camera.fovy = DeepCamera::kWideFovy;
            break;
        case DeepCameraMode::Isometric:
            // From orbit, as far as it goes, over the clouds.
            iso_.emplace();
            iso_->start(camera, world, from == DeepCameraMode::Orbit ? DeepIso::kMostM : DeepIso::kStartM);
            break;
    }
}

void DeepEye::start_in_orbit(const DeepWorld& world) {
    orbit_.emplace();
    orbit_->start(camera, world.terrain().sea_radius(), least_orbit_m_, true);
    orbit_->step(camera, DeepInput{}, 0.0);
    camera.fovy = DeepCamera::kWideFovy;  // the zoom is the binoculars', on the surface
}

void DeepEye::start_isometric(const DeepWorld& world, double distance_m, double pixels_high) {
    iso_.emplace();
    iso_->start(camera, world, distance_m, true);
    iso_->step(camera, world, DeepInput{}, pixels_high, 0.0);
}

void DeepEye::click(const DeepWorld& world, double x, double y, double aspect, double eye_height) {
    if (orbit_) {
        const std::optional<Vec3> place = orbit_->pick(camera, x, y, aspect);
        if (place) orbit_->fly_to(*place, surface_radius(world, place->normalized()), eye_height);
    } else if (iso_ && !iso_->flying()) {
        const std::optional<Vec3> place = DeepIso::pick(camera, world, x, y, aspect);
        if (place) iso_->land_at(camera, world, *place, eye_height);
    }
}

bool DeepEye::step(const DeepWorld& world, const DeepInput& input, double pixels_high, double dt) {
    if (orbit_) {
        orbit_->step(camera, input, dt);
        // Come from the isometric view, its window is still narrow.
        if (camera.fovy != DeepCamera::kWideFovy) {
            camera.fovy += (DeepCamera::kWideFovy - camera.fovy) * (1.0 - std::exp(-dt / kWidenEaseS));
            if (DeepCamera::kWideFovy - camera.fovy < 1e-3) camera.fovy = DeepCamera::kWideFovy;
        }
        return orbit_->landed();
    }
    if (iso_) {
        iso_->step(camera, world, input, pixels_high, dt);
        return iso_->landed();
    }
    return false;
}

void DeepEye::land() noexcept {
    orbit_.reset();
    iso_.reset();
    camera.focus_m = 0.0;
    camera.fovy = DeepCamera::kWideFovy;
}

DeepEye::Heights DeepEye::heights_over(const DeepWorld& world) const {
    return {world.height_over_ground(camera.eye), world.height_over_ground(left_.eye)};
}

void DeepEye::keep_heights(const DeepWorld& world, const Heights& heights) {
    if (!from_above()) keep_height(camera, world, heights.camera);
    keep_height(left_, world, heights.left);
}

}  // namespace sphorex::viewer
