// Sphorex Viewer — the orbit camera and the time speed scale.
#pragma once

#include <raylib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace sphorex::viewer {

/// Time speed slider: position 0 stops the time; positions 1..100 go
/// logarithmically from 1 simulated minute to 100 simulated days per second.
struct TimeSpeed {
    static constexpr double kMaxPosition = 100.0;
    static constexpr double kDefaultPosition = 50.0;  // about 6 hours per second

    [[nodiscard]] static double days_per_second(double position) {
        if (position <= 0.0) return 0.0;
        const double lo = std::log10(1.0 / 1440.0);
        const double hi = std::log10(100.0);
        const double t = (std::min(position, kMaxPosition) - 1.0) / (kMaxPosition - 1.0);
        return std::pow(10.0, lo + (hi - lo) * t);
    }

    [[nodiscard]] static std::string format(double position) {
        const double d = days_per_second(position);
        char b[48];
        if (d <= 0.0) return "stopped";
        if (d < 1.0 / 24.0) std::snprintf(b, sizeof b, "%.1f min/s", d * 1440.0);
        else if (d < 1.0) std::snprintf(b, sizeof b, "%.2f h/s", d * 24.0);
        else std::snprintf(b, sizeof b, "%.1f days/s", d);
        return b;
    }
};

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

}  // namespace sphorex::viewer
