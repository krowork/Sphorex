// Tests of what an eye sees of a ball of cells: patches, views and levels of detail.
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

TEST_CASE(view_detail_patches_hold_consecutive_columns) {
    CHECK(kDetailPatches == 1536 && detail_patch(0, 7) == 0 && detail_patch(4, 7) == 1);
    const SurfaceTiling fine(7), patches(kDetailPatchDepth);
    bool inside = true;
    for (std::size_t c = 0; c < fine.size(); ++c) {
        inside = inside && patches.tri(detail_patch(c, 7)).contains(fine.tri(c).vertex_centroid());
    }
    CHECK(inside);
}

TEST_CASE(view_patches_far_from_the_eye_take_coarser_levels) {
    // Cells of 0.0001, 0.0004 and 0.0016 rad on a unit ball, a radian of 1000 pixels.
    const std::vector<double> angles{0.0001, 0.0004, 0.0016};
    const SurfaceTiling tiling(kDetailPatchDepth);
    const Vec3 eye{0.0, 0.0, 1.3};
    const int under = detail_level(angles, 1.0, eye.length() - 1.0, 1000.0);
    bool never_finer = true;
    int coarsest = 0;
    for (std::size_t p = 0; p < tiling.size(); ++p) {
        const SphericalTri& t = tiling.tri(p);
        const std::array<float, 9> corners{
            static_cast<float>(t.a.x), static_cast<float>(t.a.y), static_cast<float>(t.a.z),
            static_cast<float>(t.b.x), static_cast<float>(t.b.y), static_cast<float>(t.b.z),
            static_cast<float>(t.c.x), static_cast<float>(t.c.y), static_cast<float>(t.c.z)};
        const Patch rough = point_patch(corners);
        const Patch patch = cone_patch(rough.direction, rough.angle, 0.99, 1.0);
        const int level = detail_level(angles, 1.0, nearest_distance(eye, patch), 1000.0);
        never_finer = never_finer && level >= under;
        coarsest = std::max(coarsest, level);
    }
    CHECK(under == 1);  // from 0.3 away, 1.3 pixels; the coarsest would be 5
    CHECK(never_finer);
    CHECK(coarsest == 2);  // towards the horizon, 0.83 away
}

TEST_CASE(view_coarse_columns_show_the_mean_of_theirs) {
    const double none = std::numeric_limits<double>::quiet_NaN();
    const std::vector<double> fine{1.0, 2.0, 3.0, 6.0, 5.0, none, 7.0, none, none, none, none, none, 0.0, 0.0, 0.0, 4.0};
    const std::vector<double> coarse = coarse_means(fine, 2);
    CHECK(coarse.size() == 4);
    CHECK_NEAR(coarse[0], 3.0, 1e-12);
    CHECK_NEAR(coarse[1], 6.0, 1e-12);  // of those there are
    CHECK(std::isnan(coarse[2]));
    CHECK_NEAR(coarse[3], 1.0, 1e-12);
    // Two levels at once, or one after the other, of full runs.
    const std::vector<double> full{1.0, 2.0, 3.0, 6.0, 5.0, 3.0, 7.0, 1.0, 0.0, 0.0, 0.0, 4.0, 2.0, 2.0, 2.0, 2.0};
    CHECK_NEAR(coarse_means(full, 4)[0], coarse_means(coarse_means(full, 2), 2)[0], 1e-12);
    CHECK(coarse_means(full, 0) == full);
    CHECK_THROWS(coarse_means(std::vector<double>(6, 1.0), 2));
    CHECK_THROWS(coarse_means(full, -1));
}

TEST_CASE(view_coarse_levels_group_shells_within_their_cells) {
    const RadialLayers layers(0.7, 1.0, 70, RadialMode::Linear);
    const double shell = 0.3 / 70.0;
    CHECK(shell_stride(layers, 0.5 * shell) == 1);  // never less than one
    CHECK(shell_stride(layers, 1.5 * shell) == 1);
    CHECK(shell_stride(layers, 3.2 * shell) == 2);
    CHECK(shell_stride(layers, 8.01 * shell) == 8);
    CHECK(shell_stride(layers, 100.0) == 64);  // as many as there are, in powers of two
    // Thinner shells outwards: the thickest run decides.
    const RadialLayers volume(0.5, 1.0, 64, RadialMode::ConstantVolume);
    const double thickest = volume.boundary(4) - volume.boundary(0);
    CHECK(shell_stride(volume, thickest) == 4);
    CHECK(shell_stride(volume, thickest * 0.99) == 2);

    CHECK_NEAR(nearest_boundary(layers, 0.7 + 3.4 * shell, 1), 0.7 + 3.0 * shell, 1e-12);
    CHECK_NEAR(nearest_boundary(layers, 0.7 + 3.4 * shell, 2), 0.7 + 4.0 * shell, 1e-12);
    CHECK_NEAR(nearest_boundary(layers, 0.7 + 4.9 * shell, 4), 0.7 + 4.0 * shell, 1e-12);
    CHECK_NEAR(nearest_boundary(layers, 0.6, 4), 0.7, 1e-12);   // under the bottom
    CHECK_NEAR(nearest_boundary(layers, 1.2, 4), 1.0, 1e-12);   // over the top
    CHECK_NEAR(nearest_boundary(layers, 0.7 + 69.0 * shell, 64), 1.0, 1e-12);  // the top, not a multiple
    CHECK(std::isnan(nearest_boundary(layers, std::numeric_limits<double>::quiet_NaN(), 2)));
    CHECK_THROWS(nearest_boundary(layers, 0.8, 0));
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

TEST_CASE(view_haze_lets_cells_be_larger) {
    CHECK(detail_pixels(1.0) == kDetailPixels);
    CHECK_NEAR(detail_pixels(0.5), 2.0 * kDetailPixels, 1e-12);
    CHECK_NEAR(detail_pixels(0.0), kDetailPixels / kLeastSeen, 1e-12);  // no more than that
    CHECK(detail_pixels(2.0) == kDetailPixels);
}

TEST_CASE(view_runs_of_shells_stand_on_grouped_boundaries) {
    const RadialLayers layers(0.7, 1.0, 70, RadialMode::Linear);
    CHECK(nearest_boundary_index(layers, layers.boundary(5), 2) == 4 || nearest_boundary_index(layers, layers.boundary(5), 2) == 6);
    CHECK(nearest_boundary_index(layers, layers.boundary(7) + 1e-9, 4) == 8);
    CHECK(nearest_boundary_index(layers, 1.0, 64) == 70);  // the top, not a multiple
    using Run = std::array<std::uint32_t, 2>;
    CHECK((group_shells(layers, 10, 20, 1) == Run{10, 20}));
    CHECK((group_shells(layers, 9, 21, 4) == Run{8, 20}));
    // A thin run stays at least one stride deep, and an empty one empty.
    const Run thin = group_shells(layers, 9, 10, 4);
    CHECK(thin[1] - thin[0] == 4 && thin[0] % 4 == 0 && thin[0] <= 9 && thin[1] >= 10);
    CHECK((group_shells(layers, 12, 12, 4) == Run{12, 12}));
    // At the top it fits under it.
    const Run top = group_shells(layers, 69, 70, 4);
    CHECK(top[1] == 70 && top[0] < top[1] && top[0] % 4 == 0);
}

TEST_CASE(view_near_cells_ask_for_finer_ones) {
    // Cells of 0.01 rad on a unit ball, 1000 pixels a radian: 3 pixels from
    // 3.33 away; steps of 0.01 too.
    CHECK(refine_depths(0.01, 0.01, 1.0, 4.0, 1000.0) == 0);
    CHECK(refine_depths(0.01, 0.01, 1.0, 10.0 / 3.0 / std::sqrt(2.0) * 1.01, 1000.0) == 1);
    CHECK(refine_depths(0.01, 0.01, 1.0, 1.0, 1000.0) == 4);  // 10 px: 7.1, 5, 3.5, 2.5
    CHECK(refine_depths(0.01, 0.01, 1.0, 0.01, 1000.0) == kMaxRefineDepths);
    CHECK(refine_depths(0.01, 0.01, 1.0, 0.01, 1000.0, kDetailPixels, 2) == 2);
    CHECK(refine_depths(0.01, 0.01, 1.0, 0.0, 1000.0) == kMaxRefineDepths);  // the eye among them
    CHECK(refine_depths(0.01, 0.01, 1.0, 1.0, 1000.0, 20.0) == 0);  // through haze
    // Steps too low to see: no relief to show.
    CHECK(refine_depths(0.01, 0.002, 1.0, 1.0, 1000.0) == 0);       // 2 px steps
    CHECK(refine_depths(0.01, 0.002, 1.0, 0.5, 1000.0) == 6);       // 4 px steps; 20 px cells
    CHECK(refine_depths(0.01, 0.0, 1.0, 0.0, 1000.0) == kMaxRefineDepths);
}

TEST_CASE(view_refinement_keeps_to_its_budget) {
    std::vector<int> extra{3, 0, 2, 3};
    const std::vector<double> distance{0.1, 0.5, 0.3, 0.2};
    limit_refinement(extra, distance, 10, 1000);  // 80 + 40 + 80: within it
    CHECK((extra == std::vector<int>{3, 0, 2, 3}));
    limit_refinement(extra, distance, 10, 150);   // the farthest give up first
    std::size_t total = 0;
    for (const int e : extra) total += e > 0 ? std::size_t{10} << e : 0;
    CHECK(total <= 150);
    CHECK(extra[0] >= extra[3] && extra[3] >= extra[2] && extra[1] == 0);
    CHECK(extra[0] == 3);
    // Down to none of a patch: all its cells go.
    std::vector<int> one{1, 1};
    limit_refinement(one, std::vector<double>{1.0, 2.0}, 10, 20);
    CHECK((one == std::vector<int>{1, 0}));
    limit_refinement(extra, distance, 10, 0);
    CHECK((extra == std::vector<int>{0, 0, 0, 0}));
    CHECK_THROWS(limit_refinement(extra, std::vector<double>{1.0}, 10, 0));
}
