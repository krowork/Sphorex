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

/// Camera of someone who walks on the planet and looks around.
struct SurfaceCamera {
    Walker walker;
    float heading = 0.0f;  ///< from the north towards the east
    float pitch = 0.0f;    ///< over the horizontal

    void rotate(float d_heading, float d_pitch) {
        heading = std::remainder(heading + d_heading, 2.0f * PI);
        pitch = std::clamp(pitch + d_pitch, -1.55f, 1.55f);
    }

    /// Lets some time pass, walking (or running) `forward` and to the
    /// `right` (-1 to 1).
    void walk(const Scene& scene, double forward, double right, bool jump, double seconds, bool run = false) {
        const Vec3 ahead = level();
        const Vec3 way = ahead * forward + cross(ahead, walker.up()) * right;
        walker.move(scene, way.length() > 1.0 ? way.normalized() : way, jump, seconds, run);
        // Straight on, although the north turns on the way (a lot near the poles).
        const TangentFrame frame = tangent_frame(walker.up());
        heading = static_cast<float>(std::atan2(dot(ahead, frame.east), dot(ahead, frame.north)));
    }

    /// Distance to the nearest that is drawn: less than to any wall, even at
    /// the corners of a wide window.
    [[nodiscard]] double near_distance() const {
        return std::min(0.1 * walker.eye_height(), 0.4 * walker.body_radius());
    }

    [[nodiscard]] Camera3D camera() const {
        const double p = static_cast<double>(pitch);
        const Vec3 eye = walker.eye();
        const Vec3 target = eye + level() * std::cos(p) + walker.up() * std::sin(p);
        auto to_rl = [](const Vec3& v) {
            return Vector3{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
        };
        Camera3D cam{};
        cam.position = to_rl(eye);
        cam.target = to_rl(target);
        cam.up = to_rl(walker.up());
        cam.fovy = 60.0f;
        cam.projection = CAMERA_PERSPECTIVE;
        return cam;
    }

private:
    /// Unit vector it looks along, over the horizontal.
    [[nodiscard]] Vec3 level() const {
        const TangentFrame frame = tangent_frame(walker.up());
        const double h = static_cast<double>(heading);
        return frame.north * std::cos(h) + frame.east * std::sin(h);
    }
};

}  // namespace sphorex::viewer
