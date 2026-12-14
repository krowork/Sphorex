#include "camera_rig.hpp"

#include "raylib_convert.hpp"

#include <algorithm>

namespace sphorex::viewer {

namespace {

CameraPose pose_of(const Camera3D& cam) {
    const Vec3 eye = from_rl(cam.position);
    const Vec3 ahead = (from_rl(cam.target) - eye).normalized();
    const Vec3 up = from_rl(cam.up);
    return {eye, ahead, (up - ahead * dot(up, ahead)).normalized(), static_cast<double>(cam.fovy)};
}

Camera3D camera_at(const CameraPose& pose) {
    return {to_rl(pose.eye), to_rl(pose.eye + pose.ahead), to_rl(pose.up), static_cast<float>(pose.fovy),
            CAMERA_PERSPECTIVE};
}

}  // namespace

bool CameraRig::use_surface(bool on) {
    if (on == on_surface_) return false;
    on_surface_ = on;
    flight_.reset();
    return true;
}

bool CameraRig::fly(bool landing, double top) {
    const FlightPath path(pose_of(orbit.camera()), pose_of(surface->camera()), surface->walker.eye_height(), top);
    if (!path.fits()) return false;
    flight_ = Flight{path, landing, landing ? 0.0 : 1.0};
    return true;
}

std::optional<bool> CameraRig::advance(double seconds) {
    if (!flight_->advance(seconds)) return std::nullopt;
    const bool landed = flight_->landing;
    flight_.reset();
    return landed;
}

std::optional<FlightPath::Point> CameraRig::flight_point() const {
    if (!flight_) return std::nullopt;
    return flight_->path.at(flight_->share);
}

double CameraRig::descent() const {
    if (flight_) return flight_->path.at(flight_->share).descent;
    return on_surface_ ? 1.0 : 0.0;
}

double CameraRig::arrival() const { return std::clamp(2.0 * descent() - 1.0, 0.0, 1.0); }

Camera3D CameraRig::camera() const {
    if (flight_) return camera_at(flight_->path.at(flight_->share).pose);
    return on_surface_ ? surface->camera() : orbit.camera();
}

}  // namespace sphorex::viewer
