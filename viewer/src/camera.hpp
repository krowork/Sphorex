// Sphorex Viewer — the cameras: in orbit and on the surface.
#pragma once

#include "surface.hpp"

#include <raylib.h>

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

/// Orbit camera around the origin with z up (Sphorex's natural frame).
struct OrbitCamera {
    float yaw = 0.85f;
    float pitch = 0.42f;
    float distance = 3.4f;

    void reset() { *this = OrbitCamera{}; }

    void rotate(float d_yaw, float d_pitch) {
        yaw += d_yaw;
        pitch = std::clamp(pitch + d_pitch, -1.55f, 1.55f);
    }

    static constexpr float kMinDistance = 0.3f;
    static constexpr float kMaxDistance = 40.0f;

    void zoom(float factor) { distance = std::clamp(distance * factor, kMinDistance, kMaxDistance); }

    /// Zoom as a percentage (0 = farthest, 100 = closest) on a logarithmic
    /// scale, so every step of the slider zooms by the same factor.
    [[nodiscard]] double zoom_percent() const {
        return 100.0 * std::log(distance / kMaxDistance) / std::log(kMinDistance / kMaxDistance);
    }
    void set_zoom_percent(double percent) {
        distance = static_cast<float>(kMaxDistance * std::pow(kMinDistance / kMaxDistance, percent / 100.0));
        distance = std::clamp(distance, kMinDistance, kMaxDistance);
    }

    [[nodiscard]] Camera3D camera() const {
        Camera3D cam{};
        cam.position = {distance * std::cos(pitch) * std::cos(yaw), distance * std::cos(pitch) * std::sin(yaw),
                        distance * std::sin(pitch)};
        cam.target = {0.0f, 0.0f, 0.0f};
        cam.up = {0.0f, 0.0f, 1.0f};
        cam.fovy = 45.0f;
        cam.projection = CAMERA_PERSPECTIVE;
        return cam;
    }
};

/// Camera that stands on the planet and looks around.
struct SurfaceCamera {
    SurfaceSpot spot;
    float heading = 0.0f;  ///< from the north towards the east
    float pitch = 0.0f;    ///< over the horizontal

    /// Looks to the horizon again.
    void reset() { *this = SurfaceCamera{spot}; }

    void rotate(float d_heading, float d_pitch) {
        heading = std::remainder(heading + d_heading, 2.0f * PI);
        pitch = std::clamp(pitch + d_pitch, -1.55f, 1.55f);
    }

    /// Distance to the nearest that is drawn: well within the cell it stands on.
    [[nodiscard]] double near_distance() const { return 0.1 * spot.eye_height; }

    [[nodiscard]] Camera3D camera() const {
        const TangentFrame frame = tangent_frame(spot.up);
        const double h = static_cast<double>(heading), p = static_cast<double>(pitch);
        const Vec3 ahead = (frame.north * std::cos(h) + frame.east * std::sin(h)) * std::cos(p) + spot.up * std::sin(p);
        const Vec3 eye = spot.eye();
        const Vec3 target = eye + ahead;
        auto to_rl = [](const Vec3& v) {
            return Vector3{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
        };
        Camera3D cam{};
        cam.position = to_rl(eye);
        cam.target = to_rl(target);
        cam.up = to_rl(spot.up);
        cam.fovy = 60.0f;
        cam.projection = CAMERA_PERSPECTIVE;
        return cam;
    }
};

}  // namespace sphorex::viewer
