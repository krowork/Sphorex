// Tests of the boxes that the shadows are worked out from (no window or GPU required).
#include "shadows.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kLowest = 0.9, kHighest = 1.0, kEyeHeight = 0.01;
constexpr int kTexels = 1024;

Vec3 to_clip(const ShadowBox& box, const Vec3& p) {
    auto row = [&](std::size_t r) {
        return static_cast<double>(box.clip[r]) * p.x + static_cast<double>(box.clip[4 + r]) * p.y +
               static_cast<double>(box.clip[8 + r]) * p.z + static_cast<double>(box.clip[12 + r]);
    };
    return {row(0), row(1), row(2)};
}

bool holds(const ShadowBox& box, const Vec3& p) {
    const Vec3 c = to_clip(box, p);
    return std::abs(c.x) <= 1.0 && std::abs(c.y) <= 1.0 && std::abs(c.z) <= 1.0;
}

/// Calls f(eye, star) for several of both.
template <class F>
void for_each_view(F&& f) {
    for (const Vec3& up : {Vec3{0.0, 0.0, 1.0}, Vec3{0.6, -0.5, 0.2}.normalized(), Vec3{-0.3, 0.8, -0.7}.normalized()}) {
        for (const Vec3& star : {Vec3{1.0, 0.0, 0.0}, Vec3{0.3, -0.9, 0.35}.normalized(), Vec3{-0.2, 0.5, -0.4}.normalized()}) {
            f(up * (0.95 + kEyeHeight), star);
        }
    }
}

}  // namespace

TEST_CASE(shadow_boxes_grow_up_to_all_that_is_seen) {
    for_each_view([](const Vec3& eye, const Vec3& star) {
        const auto boxes = shadow_boxes(eye, kEyeHeight, star, kLowest, kHighest, kTexels);
        CHECK(boxes[0].reach < 10.0 * kEyeHeight);
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            CHECK(i == 0 || boxes[i].reach > boxes[i - 1].reach);
            CHECK((boxes[i].center - eye).length() <= boxes[i].texel);
        }
        // All points that the ball of the lowest ground does not hide.
        bool held = true;
        const TangentFrame frame = tangent_frame(eye.normalized());
        for (int i = 0; i < 36; ++i) {
            const double a = kPi * i / 18.0;
            const Vec3 way = frame.east * std::cos(a) + frame.north * std::sin(a);
            const double farthest = std::acos(kLowest / eye.length()) + std::acos(kLowest / kHighest);
            for (const double share : {0.01, 0.3, 0.7, 1.0}) {
                const Vec3 p = eye.normalized() * std::cos(share * farthest) + way * std::sin(share * farthest);
                held = held && holds(boxes.back(), p * kHighest);
            }
        }
        CHECK(held);
    });
}

TEST_CASE(shadow_boxes_look_from_the_star) {
    for_each_view([](const Vec3& eye, const Vec3& star) {
        for (const ShadowBox& box : shadow_boxes(eye, kEyeHeight, star, kLowest, kHighest, kTexels)) {
            // What is nearer to the star is over the same point, at less depth.
            const Vec3 here = to_clip(box, eye), nearer = to_clip(box, eye + star * 0.02);
            CHECK_NEAR(nearer.x, here.x, 1e-3);
            CHECK_NEAR(nearer.y, here.y, 1e-3);
            CHECK(nearer.z < here.z);
            // The highest there can be, towards the star, is still in front.
            CHECK(to_clip(box, star * kHighest).z >= -1.0 - 1e-5);
        }
    });
}

TEST_CASE(shadow_boxes_move_by_whole_texels) {
    const Vec3 star = Vec3{0.3, -0.9, 0.35}.normalized();
    const Vec3 eye{0.0, 0.0, 0.96};
    const auto before = shadow_boxes(eye, kEyeHeight, star, kLowest, kHighest, kTexels);
    const auto after = shadow_boxes(Vec3{0.0123, 0.0045, 0.9598}.normalized() * 0.96, kEyeHeight, star, kLowest,
                                    kHighest, kTexels);
    for (std::size_t i = 0; i < before.size(); ++i) {
        CHECK_NEAR(after[i].texel, before[i].texel, 1e-12);
        const double moved = dot(after[i].center - before[i].center, before[i].east) / before[i].texel;
        CHECK_NEAR(moved, std::round(moved), 1e-6);
    }
}

TEST_CASE(only_what_casts_into_a_shadow_box_is_kept) {
    for_each_view([](const Vec3& eye, const Vec3& star) {
        const ShadowBox box = shadow_boxes(eye, kEyeHeight, star, kLowest, kHighest, kTexels)[0];
        auto at = [&](const Vec3& center) {
            Patch patch;
            patch.center = center;
            patch.radius = 0.1 * box.reach;
            return patch;
        };
        CHECK(box.casts(at(eye)));
        CHECK(box.casts(at(eye + star * 0.5)));                                 // far, but towards the star
        CHECK(box.casts(at(eye + box.east * (1.05 * box.reach))));              // only in part
        CHECK(!box.casts(at(eye + box.east * (1.2 * box.reach))));              // beside
        CHECK(!box.casts(at(eye + star * 0.5 - box.north * (1.2 * box.reach))));
        CHECK(!box.casts(at(eye - star * (1.2 * box.reach))));                  // behind
    });
}
