#include "scene/deep_camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sphorex::viewer {

namespace {

constexpr double kMaxPitch = 89.0 * std::numbers::pi / 180.0;

}  // namespace

DeepCamera::Frame DeepCamera::local() const {
    const Vec3 up = eye.normalized();
    Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, up);
    east = east.length() > 1e-9 ? east.normalized() : Vec3{0.0, 1.0, 0.0};
    const Vec3 north = cross(up, east);
    return {north, east, up};
}

DeepCamera::Frame DeepCamera::frame() const {
    const Frame l = local();  // ahead = north, right = east
    const Vec3 level = l.ahead * std::cos(heading) + l.right * std::sin(heading);
    const Vec3 ahead = (level * std::cos(pitch) + l.up * std::sin(pitch)).normalized();
    // From the level way, not the view's: so even straight down (in orbit).
    const Vec3 right = cross(level, l.up).normalized();
    return {ahead, right, cross(right, ahead)};
}

void DeepCamera::move(double forward, double right, double up) {
    const Frame l = local();
    const Vec3 level = l.ahead * std::cos(heading) + l.right * std::sin(heading);
    const Vec3 side = cross(level, l.up).normalized();
    eye += level * forward + side * right + l.up * up;
}

void DeepCamera::turn(double heading_change, double pitch_change) {
    heading = std::remainder(heading + heading_change, 2.0 * std::numbers::pi);
    pitch = std::clamp(pitch + pitch_change, -kMaxPitch, kMaxPitch);
}

}  // namespace sphorex::viewer
