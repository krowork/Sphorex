// Tests of what an eye sees of a ball of cells: patches, views and distances.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

using namespace sphorex;

namespace {

/// A view from `eye` towards `target`, with a square window this wide (tangent of half its angle).
View look(const Vec3& eye, const Vec3& target, double half, double opaque) {
    const Vec3 ahead = (target - eye).normalized();
    const Vec3 right = cross(ahead, Vec3{0.0, 0.0, 1.0}).normalized();
    const Vec3 up = cross(right, ahead);
    // Clip x, y and w of a point; z is not used.
    const std::array<Vec3, 4> rows{right / half, up / half, Vec3{}, ahead};
    std::array<float, 16> clip{};
    for (std::size_t r = 0; r < 4; ++r) {
        clip[r] = static_cast<float>(rows[r].x);
        clip[4 + r] = static_cast<float>(rows[r].y);
        clip[8 + r] = static_cast<float>(rows[r].z);
        clip[12 + r] = static_cast<float>(-dot(rows[r], eye));
    }
    return View(eye, clip, opaque);
}

/// Whether a point is in the window and no ball of radius `opaque` hides it.
bool point_in_sight(const View& view, const Vec3& p, double opaque) {
    for (const auto& [a, b, c, d] : view.sides) {
        if (dot({a, b, c}, p) + d < 0.0) return false;
    }
    const Vec3 way = p - view.eye;
    const double t = std::clamp(-dot(view.eye, way) / way.length_squared(), 0.0, 1.0);
    return (view.eye + way * t).length() >= opaque;
}

/// The flat triangles of the surface cells of a depth on the unit sphere (xyz of each corner).
std::vector<float> flat_cells(int depth) {
    const SurfaceTiling tiling(depth);
    std::vector<float> positions;
    for (std::size_t i = 0; i < tiling.size(); ++i) {
        for (const SphericalTri& t : tiling.quad(i).halves()) {
            for (const Vec3& p : {t.a.normalized(), t.b.normalized(), t.c.normalized()}) {
                for (const double x : {p.x, p.y, p.z}) positions.push_back(static_cast<float>(x));
            }
        }
    }
    return positions;
}

}  // namespace

TEST_CASE(view_patches_hold_their_triangles) {
    const std::vector<float> cells = flat_cells(5);
    constexpr std::size_t kFloats = 9 * 50;
    bool held = true;
    for (std::size_t first = 0; first + kFloats <= cells.size(); first += kFloats) {
        const auto part = std::span(cells).subspan(first, kFloats);
        const Patch patch = point_patch(part);
        const Patch cone = cone_patch(patch.direction, patch.angle, 0.9, 1.0);
        for (std::size_t i = 0; i < kFloats; i += 3) {
            const Vec3 p{part[i], part[i + 1], part[i + 2]};
            held = held && (p - patch.center).length() <= patch.radius + 1e-9 && p.length() <= patch.highest + 1e-9 &&
                   dot(p.normalized(), patch.direction) >= std::cos(patch.angle) - 1e-9;
            for (const double r : {0.9, 0.95, 1.0}) {
                held = held && (p.normalized() * r - cone.center).length() <= cone.radius + 1e-6;
            }
        }
    }
    CHECK(held);
    // Triangles around the origin are in every direction.
    const std::array<float, 9> around{1.0f, 0.0f, 0.0f, -1.0f, 0.1f, 0.0f, 0.0f, -1.0f, 0.0f};
    CHECK(point_patch(around).angle > 3.14);
    CHECK(point_patch(std::span<const float>{}).radius == 0.0);
}

TEST_CASE(view_culls_nothing_in_sight) {
    const std::vector<float> cells = flat_cells(6);
    constexpr double kOpaque = 0.99;  // under every flat cell of that depth
    constexpr std::size_t kFloats = 9 * 16;  // the cells of one of depth 2 each
    for (const double distance : {1.02, 1.5, 4.0}) {
        for (const double half : {0.1, 0.5}) {
            const Vec3 eye = Vec3{0.5, -0.7, 0.4}.normalized() * distance;
            const View view = look(eye, {0.0, 0.2, 0.1}, half, kOpaque);
            std::size_t seen = 0, patches = 0;
            bool none_lost = true;
            for (std::size_t first = 0; first < cells.size(); first += kFloats) {
                const std::size_t count = std::min(kFloats, cells.size() - first);
                const auto part = std::span(cells).subspan(first, count);
                ++patches;
                if (view.sees(point_patch(part))) {
                    ++seen;
                    continue;
                }
                for (std::size_t i = 0; i < count; i += 3) {
                    none_lost = none_lost && !point_in_sight(view, {part[i], part[i + 1], part[i + 2]}, kOpaque);
                }
            }
            CHECK(none_lost);
            CHECK(seen > 0 && seen < patches * 6 / 10);  // the far side, at least, is
        }
    }
}

TEST_CASE(view_hides_what_is_over_the_horizon) {
    constexpr double kOpaque = 0.99;
    // The far side, seen through where there is no ball, or from within it.
    const Patch far_side = cone_patch({-1.0, 0.0, 0.0}, 0.1, 0.99, 1.0);
    CHECK(!look({3.0, 0.0, 0.0}, {}, 0.5, kOpaque).sees(far_side));
    CHECK(look({3.0, 0.0, 0.0}, {}, 0.5, 0.0).sees(far_side));
    CHECK(look({0.5, 0.0, 0.0}, {}, 0.5, kOpaque).sees(far_side));
    // What stands high enough shows over the horizon.
    const Vec3 over{std::cos(1.5), std::sin(1.5), 0.0};
    CHECK(!look({3.0, 0.0, 0.0}, {}, 0.5, kOpaque).sees(cone_patch(over, 0.01, 0.99, 1.0)));
    CHECK(look({3.0, 0.0, 0.0}, {}, 0.5, kOpaque).sees(cone_patch(over, 0.01, 0.99, 1.2)));
    // And what is behind the eye, never.
    CHECK(!look({3.0, 0.0, 0.0}, {}, 0.5, 0.0).sees(cone_patch({1.0, 0.0, 0.0}, 0.01, 4.0, 5.0)));
}

TEST_CASE(view_zoom_is_more_pixels_per_radian) {
    // A window 1000 pixels high over 90°: its edge is a tangent of 1 from the middle.
    CHECK_NEAR(pixels_per_radian(0.5 * std::numbers::pi, 1000.0), 500.0, 1e-9);
    CHECK(pixels_per_radian(0.1, 1000.0) > pixels_per_radian(0.5, 1000.0));
    // For a narrow view, about the pixels over the angle.
    CHECK_NEAR(pixels_per_radian(0.01, 1000.0), 1000.0 / 0.01, 1.0);
}

TEST_CASE(view_nearest_distance_is_the_least_to_the_patch) {
    // Under the eye, its height; from within, none.
    CHECK_NEAR(nearest_distance({3.0, 0.0, 0.0}, cone_patch({1.0, 0.0, 0.0}, 0.1, 0.99, 1.0)), 2.0, 1e-12);
    CHECK(nearest_distance({0.995, 0.0, 0.0}, cone_patch({1.0, 0.0, 0.0}, 0.1, 0.99, 1.0)) == 0.0);
    // Never more than the distance to any point within it, and about the least.
    Random random(7);
    bool below = true, near = true;
    for (int i = 0; i < 200; ++i) {
        auto direction = [&] {
            return Vec3{random.uniform(-1.0, 1.0), random.uniform(-1.0, 1.0), random.uniform(-1.0, 1.0)}.normalized();
        };
        const Vec3 eye = direction() * random.uniform(1.05, 5.0);
        const Patch patch = cone_patch(direction(), random.uniform(0.01, 0.4), 0.95, 1.05);
        const double least = nearest_distance(eye, patch);
        const Vec3 east = cross(patch.direction, Vec3{0.3, 0.5, 0.8}).normalized();
        const Vec3 north = cross(patch.direction, east);
        double sampled = std::numeric_limits<double>::max();
        for (int k = 0; k < 2000; ++k) {
            const double angle = patch.angle * std::sqrt(random.uniform(0.0, 1.0));
            const double turn = random.uniform(0.0, 2.0 * std::numbers::pi);
            const Vec3 d = patch.direction * std::cos(angle) +
                           (east * std::cos(turn) + north * std::sin(turn)) * std::sin(angle);
            const double r = random.uniform(patch.lowest, patch.highest);
            const double distance = (d * r - eye).length();
            below = below && least <= distance + 1e-12;
            sampled = std::min(sampled, distance);
        }
        near = near && sampled - least < 0.05;
    }
    CHECK(below);
    CHECK(near);
}

TEST_CASE(view_patches_know_how_low_they_reach) {
    const std::array<float, 6> two{0.0f, 0.0f, 2.0f, 0.0f, 0.5f, 0.0f};
    const Patch patch = point_patch(two);
    CHECK_NEAR(patch.lowest, 0.5, 1e-7);
    CHECK_NEAR(patch.highest, 2.0, 1e-7);
    CHECK(cone_patch({0.0, 0.0, 1.0}, 0.1, 0.9, 1.1).lowest == 0.9);
}

TEST_CASE(view_nearest_point_lies_in_the_patch) {
    const Patch patch = cone_patch({1.0, 0.0, 0.0}, 0.2, 0.9, 1.1);
    // Under the eye, the top; beside the cone, on its rim.
    const Vec3 under = nearest_point({3.0, 0.0, 0.0}, patch);
    CHECK((under - Vec3{1.1, 0.0, 0.0}).length() < 1e-12);
    const Vec3 rim = nearest_point({0.0, 3.0, 0.0}, patch);
    CHECK_NEAR(std::acos(rim.normalized().x), 0.2, 1e-12);
    CHECK(rim.y > 0.0 && std::abs(rim.z) < 1e-12);
    // From within the patch, the eye itself.
    CHECK((nearest_point({1.0, 0.05, 0.0}, patch) - Vec3{1.0, 0.05, 0.0}).length() < 1e-12);
    // From under the patch, its bottom.
    CHECK((nearest_point({0.5, 0.0, 0.0}, patch) - Vec3{0.9, 0.0, 0.0}).length() < 1e-12);
}
