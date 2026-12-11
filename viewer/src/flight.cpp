#include "flight.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

namespace {

/// Share of the descent at which it is already over the landing place.
constexpr double kTravel = 0.6;
/// Share of the descent at which it begins to raise its eyes.
constexpr double kLookDown = 0.4;

double smooth(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}

double mix(double a, double b, double share) { return a + (b - a) * share; }

/// `v` turned around a unit axis across it.
Vec3 turned(const Vec3& v, const Vec3& axis, double angle) {
    return v * std::cos(angle) + cross(axis, v) * std::sin(angle);
}

}  // namespace

FlightPath::FlightPath(const CameraPose& orbit, const CameraPose& surface, double eye_height, double top)
    : from_(orbit.eye.normalized()), start_fovy_(orbit.fovy), end_fovy_(surface.fovy),
      ground_(surface.eye.length() - eye_height), start_height_(orbit.eye.length() - ground_),
      clear_height_(top - ground_ + eye_height), end_height_(eye_height) {
    const Vec3 to = surface.eye.normalized();
    const Vec3 across = cross(from_, to);
    angle_ = std::atan2(across.length(), dot(from_, to));
    // Any way is as good to the same place or to the opposite one.
    axis_ = across.length() > 1e-6 ? across.normalized() : tangent_frame(from_).east;

    auto gaze = [&](const CameraPose& pose, const Vec3& zenith) {
        const double pitch = std::asin(std::clamp(dot(pose.ahead, zenith), -1.0, 1.0));
        // Where it would look after raising its eyes to the horizon.
        const Vec3 level = pose.ahead * std::cos(pitch) - pose.up * std::sin(pitch);
        return Gaze{std::atan2(dot(level, axis_), dot(level, cross(axis_, zenith))), pitch};
    };
    start_gaze_ = gaze(orbit, from_);
    end_gaze_ = gaze(surface, to);
    // The shortest turn.
    end_gaze_.turn = start_gaze_.turn + std::remainder(end_gaze_.turn - start_gaze_.turn, 2.0 * kPi);

    if (!fits()) return;
    // High enough while it travels, and more the farther it goes: else the
    // ground would rush by. The logarithm of the height is a concave parabola,
    // so until then it is never lower than at both ends.
    const double least = std::log(std::max(clear_height_, 0.25 * angle_ * top));
    const double straight = mix(std::log(start_height_), std::log(end_height_), kTravel);
    lift_ = std::max(0.0, (least - straight) / (4.0 * kTravel * (1.0 - kTravel)));
}

FlightPath::Point FlightPath::at(double share) const {
    const double s = smooth(share);
    Point p;
    p.descent = s;
    p.height = std::exp(mix(std::log(start_height_), std::log(end_height_), s) + 4.0 * s * (1.0 - s) * lift_);
    p.clearance = std::max(0.0, p.height - clear_height_);

    const Vec3 zenith = turned(from_, axis_, angle_ * smooth(s / kTravel));
    const double turn = mix(start_gaze_.turn, end_gaze_.turn, s);
    const double pitch = mix(start_gaze_.pitch, end_gaze_.pitch, smooth((s - kLookDown) / (1.0 - kLookDown)));
    const Vec3 level = cross(axis_, zenith) * std::cos(turn) + axis_ * std::sin(turn);
    p.pose.eye = zenith * (ground_ + p.height);
    p.pose.ahead = level * std::cos(pitch) + zenith * std::sin(pitch);
    p.pose.up = zenith * std::cos(pitch) - level * std::sin(pitch);
    p.pose.fovy = mix(start_fovy_, end_fovy_, s);
    return p;
}

bool Flight::advance(double seconds) {
    const double step = std::clamp(seconds, 0.0, 0.05) / kSeconds;  // a long frame does not skip it
    share = std::clamp(share + (landing ? step : -step), 0.0, 1.0);
    return share == (landing ? 1.0 : 0.0);
}

}  // namespace sphorex::viewer
