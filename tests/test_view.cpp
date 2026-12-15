// Tests of what an eye sees of a ball of cells: patches, views and levels of detail.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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
        const SphericalTri& t = tiling.tri(i);
        for (const Vec3& p : {t.a.normalized(), t.b.normalized(), t.c.normalized()}) {
            for (const double x : {p.x, p.y, p.z}) positions.push_back(static_cast<float>(x));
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

TEST_CASE(view_from_afar_takes_the_coarsest_level_whose_cells_stay_small) {
    const std::vector<double> angles{0.001, 0.002, 0.004};
    // A radian takes 1000 pixels: from one radius over the ground the cells
    // are 1, 2 and 4 pixels, from two radii half that, and from close all show.
    CHECK(detail_level(angles, 1.0, 1.0, 1000.0, 3.0) == 1);
    CHECK(detail_level(angles, 1.0, 2.0, 1000.0, 3.0) == 2);
    CHECK(detail_level(angles, 1.0, 0.1, 1000.0, 3.0) == 0);
    CHECK(detail_level(angles, 1.0, -0.1, 1000.0, 3.0) == 0);  // from within
    CHECK(detail_level(std::vector<double>{0.001}, 1.0, 100.0, 1000.0) == 0);
    // A zoom shows the cells larger, and so takes a finer level.
    CHECK(detail_level(angles, 1.0, 2.0, 4000.0, 3.0) == 0);
}

TEST_CASE(view_fine_grids_have_coarse_levels_two_depths_apart) {
    CHECK(coarse_depths(11).empty() && coarse_depths(kCoarseFromDepth) == std::vector<int>{10});
    CHECK((coarse_depths(16) == std::vector<int>{14, 12, 10}) && (coarse_depths(15) == std::vector<int>{13, 11}));
    CoarseLevel level;
    level.shift = 2;  // four of the grid's columns each
    CHECK(level.representative(0) == 2 && level.representative(5) == 22);
}

TEST_CASE(view_coarse_columns_hold_their_representatives) {
    constexpr int kDepth = 7;
    const CoarseLevel level = coarse_level(4, kDepth);
    const SurfaceTiling fine(kDepth), coarse(4);
    CHECK(level.depth == 4 && level.shift == 3 && level.size() == coarse.size());
    bool right = true;
    for (std::size_t j = 0; j < level.size(); ++j) {
        right = right && level.across[j] == coarse.neighbors(j) &&
                level.tris[j].contains(fine.tri(level.representative(j)).vertex_centroid());
        // Every fine column of the coarse one lies in it.
        for (std::size_t c = j << level.shift; c < (j + 1) << level.shift; ++c) {
            right = right && level.tris[j].contains(fine.tri(c).vertex_centroid());
        }
    }
    CHECK(right);
    CHECK_THROWS(coarse_level(7, 7));
    CHECK_THROWS(coarse_level(-1, 7));
    CHECK_THROWS(coarse_level(3, 41));
}
