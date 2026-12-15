#include "culling.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace sphorex::viewer {

namespace {

/// Slack for the rounding of the GPU's floats (share of the radius).
constexpr double kSlack = 1e-5;

Vec3 vertex(std::span<const float> positions, std::size_t i) {
    return {positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]};
}

}  // namespace

double opaque_radius(const Scene& scene) {
    if (!is_whole(scene.settings) || scene.geometry.positions.empty()) return 0.0;
    double least = scene.settings.radius;
    for (std::size_t t = 0; t < scene.geometry.triangle_count(); ++t) {
        const std::span<const float> triangle = std::span(scene.geometry.positions).subspan(9 * t, 9);
        const std::array<Vec3, 3> p{vertex(triangle, 0), vertex(triangle, 1), vertex(triangle, 2)};
        // A flat triangle dips under its corners: towards the mean of their
        // directions, each of its points is at least as far as the nearest corner.
        const Vec3 sum = p[0].normalized() + p[1].normalized() + p[2].normalized();
        const Vec3 middle = sum.normalized();
        for (const Vec3& corner : p) least = std::min(least, dot(corner, middle));
    }
    return std::max(0.0, least * (1.0 - kSlack));
}

}  // namespace sphorex::viewer
