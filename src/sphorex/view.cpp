#include "sphorex/view.hpp"

#include "sphorex/cell_id.hpp"
#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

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
    Patch patch{direction, angle, highest, {}, 0.0};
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
    for (const auto& [a, b, c, d] : sides) {
        if (dot({a, b, c}, patch.center) + d < -patch.radius - kSlack * patch.highest) return false;
    }
    const double distance = eye.length();
    if (opaque_radius <= 0.0 || distance <= opaque_radius || patch.highest <= opaque_radius) return true;
    // Over the horizon: the sight line that grazes the ball reaches the
    // patch's top no farther round than this.
    const double horizon = std::acos(opaque_radius / distance) + std::acos(opaque_radius / patch.highest);
    return angle_to(patch.direction, eye) - patch.angle <= horizon + kSlack;
}

double pixels_per_radian(double fovy, double pixels) { return pixels / (2.0 * std::tan(0.5 * fovy)); }

int detail_level(std::span<const double> cell_angles, double radius, double eye_height, double pixels_per_radian,
                 double pixels) {
    if (!(eye_height > 0.0)) return 0;
    int level = 0;
    for (std::size_t i = 1; i < cell_angles.size(); ++i) {
        if (cell_angles[i] * radius / eye_height * pixels_per_radian <= pixels) level = static_cast<int>(i);
    }
    return level;
}

std::vector<int> coarse_depths(int depth) {
    std::vector<int> depths;
    if (depth < kCoarseFromDepth) return depths;
    for (int d = depth - 2; d >= kCoarsestDepth; d -= 2) depths.push_back(d);
    return depths;
}

CoarseLevel coarse_level(int depth, int grid_depth) {
    if (depth < 0 || depth >= grid_depth || grid_depth > CellId::kMaxDepth) {
        throw std::invalid_argument("coarse_level: needs 0 <= depth < grid_depth <= 40");
    }
    const SurfaceTiling tiling(depth);
    CoarseLevel level;
    level.depth = depth;
    level.shift = grid_depth - depth;
    level.tris.reserve(tiling.size());
    level.across.reserve(tiling.size());
    for (std::size_t j = 0; j < tiling.size(); ++j) {
        level.tris.push_back(tiling.tri(j));
        level.across.push_back(tiling.neighbors(j));
    }
    return level;
}

}  // namespace sphorex
