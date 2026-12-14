// Sphorex Viewer — the cameras: in orbit and on the surface.
#pragma once

#include "raylib_convert.hpp"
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

    /// Turns round the planet (of this radius, at the origin) until `target`
    /// shows above it, just past its edge and a little to the side, with the
    /// planet in the middle of the view: there the panels on both sides
    /// leave it in sight.
    void aim_beside(const Vec3& target, double planet_radius) {
        const double far = target.length();
        if (!(far > 0.0)) return;
        const Vec3 t = target / far;
        // Up and down on the screen: about a horizontal axis.
        Vec3 axis = cross(t, Vec3{0.0, 0.0, 1.0});
        if (axis.length() < 1e-6) axis = Vec3{1.0, 0.0, 0.0};
        axis = axis.normalized();
        const double d = distance;
        const double wanted = std::min(std::asin(std::min(planet_radius / d, 1.0)) + 0.08, 0.36);
        auto eye_at = [&](double turn) {
            return -(t * std::cos(turn) + cross(axis, t) * std::sin(turn)) * d;
        };
        auto seen_at = [&](double turn) {  // angle between the planet and the target, from the eye
            const Vec3 eye = eye_at(turn);
            const Vec3 a = (target - eye).normalized(), b = (-eye).normalized();
            return std::atan2(cross(a, b).length(), dot(a, b));
        };
        double lo = 0.0, hi = 0.5 * PI;
        for (int i = 0; i < 40; ++i) {
            const double mid = 0.5 * (lo + hi);
            (seen_at(mid) < wanted ? lo : hi) = mid;
        }
        // Of the two ways, the higher eye: looking down past the planet, it
        // sees the far target above it.
        const double turn = 0.5 * (lo + hi);
        const Vec3 one = eye_at(turn), other = eye_at(-turn);
        const Vec3 eye = (one.z > other.z ? one : other) / d;
        // A little to one side: the z axis is drawn up the middle of the view.
        yaw = static_cast<float>(std::atan2(eye.y, eye.x)) - 0.05f;
        pitch = std::clamp(static_cast<float>(std::asin(std::clamp(eye.z, -1.0, 1.0))), -1.55f, 1.55f);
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
    /// Field of view (degrees, top to bottom): less is a zoom, as through
    /// binoculars or a telescope, which shows things bigger but no nearer.
    float fovy = kWideFovy;

    static constexpr float kWideFovy = 60.0f;
    static constexpr float kNarrowestFovy = 1.0f;

    void zoom(float factor) { fovy = std::clamp(fovy * factor, kNarrowestFovy, kWideFovy); }
    /// How many times bigger than without the zoom.
    [[nodiscard]] float magnification() const { return kWideFovy / fovy; }

    void rotate(float d_heading, float d_pitch) {
        heading = std::remainder(heading + d_heading, 2.0f * PI);
        pitch = std::clamp(pitch + d_pitch, -1.55f, 1.55f);
    }

    /// Turns to look towards `target` (a point of the scene).
    void look_at(const Vec3& target) {
        const Vec3 dir = (target - walker.eye()).normalized();
        const Vec3 up = walker.up();
        const double rise = std::clamp(dot(dir, up), -1.0, 1.0);
        pitch = std::clamp(static_cast<float>(std::asin(rise)), -1.55f, 1.55f);
        const Vec3 level_dir = dir - up * rise;
        if (level_dir.length() < 1e-9) return;  // straight up or down: keep the heading
        const TangentFrame frame = tangent_frame(up);
        heading = static_cast<float>(std::atan2(dot(level_dir, frame.east), dot(level_dir, frame.north)));
    }

    /// Lets some time pass, walking (or running) `forward` and to the
    /// `right` (-1 to 1). In the water `jump` swims up and `dive` down, as
    /// does going forward while looking up or down.
    void walk(const Scene& scene, double forward, double right, bool jump, double seconds, bool run = false,
              bool dive = false) {
        const Vec3 ahead = level();
        const Vec3 way = ahead * forward + cross(ahead, walker.up()) * right;
        const double swim = (jump ? 1.0 : 0.0) - (dive ? 1.0 : 0.0) + forward * std::sin(static_cast<double>(pitch));
        walker.move(scene, way.length() > 1.0 ? way.normalized() : way, jump, seconds, run, swim);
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
        Camera3D cam{};
        cam.position = to_rl(eye);
        cam.target = to_rl(target);
        cam.up = to_rl(walker.up());
        cam.fovy = fovy;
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
