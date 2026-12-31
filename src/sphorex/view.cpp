#include "sphorex/view.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sphorex {

namespace {

/// Slack for the rounding of the GPU's floats (rad, and share of the radius).
constexpr double kSlack = 1e-5;

double angle_to(const Vec3& unit, const Vec3& p) {
    const double length = p.length();
    return length > 0.0 ? std::acos(std::clamp(dot(unit, p) / length, -1.0, 1.0)) : std::numbers::pi;
}

Vec3 vertex(std::span<const float> positions, std::size_t i) {
    return {positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]};
}

}  // namespace

Patch point_patch(std::span<const float> positions) {
    Patch patch;
    const std::size_t count = positions.size() / 3;
    if (count == 0) return patch;
    Vec3 sum, low = vertex(positions, 0), high = low;
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 p = vertex(positions, i);
        const double length = p.length();
        if (length > 0.0) sum = sum + p / length;
        patch.highest = std::max(patch.highest, length);
        patch.lowest = i == 0 ? length : std::min(patch.lowest, length);
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    if (sum.length() > 0.0) patch.direction = sum.normalized();
    patch.center = 0.5 * (low + high);
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 p = vertex(positions, i);
        patch.angle = std::max(patch.angle, angle_to(patch.direction, p));
        patch.radius = std::max(patch.radius, (p - patch.center).length());
    }
    // A cone wider than half the space does not hold the triangles between its points.
    if (patch.angle >= 0.5 * std::numbers::pi) patch.angle = std::numbers::pi;
    return patch;
}

Patch cone_patch(const Vec3& direction, double angle, double lowest, double highest) {
    Patch patch{direction, angle, highest, lowest, {}, 0.0};
    const double middle = 0.5 * (lowest + highest);
    patch.center = direction * middle;
    // The farthest points from the centre are on the rim, at either radius.
    for (const double r : {lowest, highest}) {
        const double squared = r * r + middle * middle - 2.0 * r * middle * std::cos(angle);
        patch.radius = std::max(patch.radius, std::sqrt(std::max(0.0, squared)));
    }
    return patch;
}

View::View(const Vec3& eye_in, std::span<const float, 16> clip, double opaque) : eye(eye_in), opaque_radius(opaque) {
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const std::size_t row = i / 2;  // x, then y
        const double sign = i % 2 == 0 ? 1.0 : -1.0;
        std::array<double, 4>& side = sides[i];
        for (std::size_t k = 0; k < 4; ++k) {
            side[k] = static_cast<double>(clip[4 * k + 3]) + sign * static_cast<double>(clip[4 * k + row]);
        }
        const double length = Vec3{side[0], side[1], side[2]}.length();
        for (double& x : side) x /= length;
    }
}

bool View::sees(const Patch& patch) const {
    const double slack = slack_m >= 0.0 ? slack_m : kSlack * patch.highest;
    for (const auto& [a, b, c, d] : sides) {
        if (dot({a, b, c}, patch.center) + d < -patch.radius - slack) return false;
    }
    const double distance = eye.length();
    if (opaque_radius <= 0.0 || distance <= opaque_radius || patch.highest <= opaque_radius) return true;
    // Over the horizon: the sight line that grazes the ball reaches the
    // patch's top no farther round than this.
    const double horizon = std::acos(opaque_radius / distance) + std::acos(opaque_radius / patch.highest);
    return angle_to(patch.direction, eye) - patch.angle <= horizon + kSlack;
}

double pixels_per_radian(double fovy, double pixels) { return pixels / (2.0 * std::tan(0.5 * fovy)); }

Vec3 nearest_point(const Vec3& eye, const Patch& patch) {
    const double e = eye.length();
    if (e <= 0.0) return eye;
    const Vec3 up = eye / e;
    // The nearest points are on the side of the cone towards the eye, `off`
    // from it (or anywhere in it, if the eye is within its angle).
    const double towards = angle_to(patch.direction, eye);
    Vec3 side = up;
    double off = 0.0;
    if (patch.angle < std::numbers::pi && towards > patch.angle) {
        off = towards - patch.angle;
        // From the axis, `angle` of the way to the eye's direction.
        side = (patch.direction * std::sin(off) + up * std::sin(patch.angle)) / std::sin(towards);
    }
    // Along that side, the distance to the eye is least at the foot of the
    // perpendicular from the eye, within the radii.
    return side * std::clamp(e * std::cos(off), patch.lowest, patch.highest);
}

double nearest_distance(const Vec3& eye, const Patch& patch) { return (nearest_point(eye, patch) - eye).length(); }

}  // namespace sphorex
