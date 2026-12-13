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

namespace {

using Due = ShadowRefresh::Due;

std::array<ShadowBox, kShadowBoxes> boxes_at(const Vec3& eye, const Vec3& star) {
    return shadow_boxes(eye, kEyeHeight, star, kLowest, kHighest, kTexels);
}

std::size_t count(const std::array<bool, kShadowBoxes>& due) {
    return static_cast<std::size_t>(std::count(due.begin(), due.end(), true));
}

}  // namespace

TEST_CASE(shadow_boxes_are_drawn_again_only_when_they_change) {
    const Vec3 eye{0.0, 0.0, 0.96};
    const Vec3 star = Vec3{0.3, -0.9, 0.35}.normalized();
    ShadowRefresh refresh;
    const ShadowRefresh::Sources sources{1, 1, 1.0};
    Due due = refresh.due(boxes_at(eye, star), sources);  // never drawn
    CHECK(count(due.depths) == kShadowBoxes && count(due.clouds) == kShadowBoxes);
    due = refresh.due(boxes_at(eye, star), sources);  // as they were
    CHECK(count(due.depths) == 0 && count(due.clouds) == 0);
    // Other faces cast other shadows: all at once.
    due = refresh.due(boxes_at(eye, star), {2, 1, 1.0});
    CHECK(count(due.depths) == kShadowBoxes && count(due.clouds) == kShadowBoxes);
    refresh.reset();
    CHECK(count(refresh.due(boxes_at(eye, star), sources).depths) == kShadowBoxes);
}

TEST_CASE(changed_shadow_boxes_are_drawn_one_a_frame_the_oldest_first) {
    const Vec3 eye{0.0, 0.0, 0.96};
    ShadowRefresh refresh;
    ShadowRefresh::Sources sources{1, 1, 0.0};
    (void)refresh.due(boxes_at(eye, Vec3{1.0, 0.0, 0.0}), sources);
    // As the star and the clouds move, every box changes in every frame.
    std::array<int, kShadowBoxes> drawn{};
    std::array<int, kShadowBoxes> last{};
    const int frames = 4 * kShadowBoxes;
    for (int f = 1; f <= frames; ++f) {
        sources.fade = 0.01 * f;
        const Due due = refresh.due(boxes_at(eye, Vec3{1.0, 0.01 * f, 0.0}.normalized()), sources);
        CHECK(count(due.clouds) == 1);
        CHECK(due.depths == due.clouds);
        for (std::size_t i = 0; i < due.clouds.size(); ++i) {
            if (!due.clouds[i]) continue;
            ++drawn[i];
            CHECK(f - last[i] == kShadowBoxes || last[i] == 0);  // round the boxes in turn
            last[i] = f;
        }
    }
    for (const int d : drawn) CHECK(d == frames / kShadowBoxes);
}

TEST_CASE(shadow_boxes_are_kept_while_the_eye_stays_near) {
    const Vec3 star = Vec3{0.3, -0.9, 0.35}.normalized();
    const Vec3 eye{0.0, 0.0, 0.96};
    ShadowRefresh refresh;
    const ShadowRefresh::Sources sources{1, 0, 0.0};
    const auto boxes = boxes_at(eye, star);
    (void)refresh.due(boxes, sources);
    // Some texels away: their depths are those of the boxes wanted there.
    Vec3 step = boxes[0].east * (1.5 * boxes[0].texel);
    CHECK(count(refresh.due(boxes_at(eye + step, star), sources).clouds) == 0);
    // A step over the slack of the finest box, under that of the others.
    step = boxes[0].east * (1.5 * kShadowBoxSlack * boxes[0].reach);
    CHECK(1.5 * kShadowBoxSlack * boxes[0].reach < kShadowBoxSlack * boxes[1].reach);
    const Due due = refresh.due(boxes_at(eye + step, star), sources);
    CHECK(due.depths[0]);
    CHECK(count(due.depths) == 1 && count(due.clouds) == 1);
}

TEST_CASE(a_kept_shadow_box_holds_the_depths_wanted) {
    const Vec3 star = Vec3{0.3, -0.9, 0.35}.normalized();
    const Vec3 eye{0.0, 0.0, 0.96};
    const ShadowBox kept = boxes_at(eye, star)[0];
    for (const Vec3& way : {kept.east, kept.north, kept.star, kept.star * -1.0}) {
        const ShadowBox wanted = boxes_at(eye + way * (0.9 * kShadowBoxSlack * kept.reach), star)[0];
        CHECK(kept.stands_for(wanted));
        // The deepest point under the wanted one is still in the kept one.
        const Vec3 deepest = wanted.center - wanted.star * (0.999 * wanted.reach);
        CHECK(to_clip(kept, deepest).z <= 1.0);
    }
}

TEST_CASE(shadow_boxes_are_kept_while_the_star_turns_less_than_half_a_texel) {
    const Vec3 eye{0.0, 0.0, 0.96};
    const Vec3 star{1.0, 0.0, 0.0};
    const ShadowBox box = boxes_at(eye, star)[0];
    const double half_texel = 0.5 * box.texel / box.reach;
    auto turned = [&](double angle) { return Vec3{std::cos(angle), std::sin(angle), 0.0}; };
    CHECK(box.stands_for(boxes_at(eye, turned(0.9 * half_texel))[0]));
    CHECK(!box.stands_for(boxes_at(eye, turned(1.1 * half_texel))[0]));
}

TEST_CASE(shadow_boxes_keep_their_size_as_the_eye_goes_a_little_up) {
    const Vec3 star = Vec3{0.3, -0.9, 0.35}.normalized();
    const Vec3 up = Vec3{0.6, -0.5, 0.2}.normalized();
    const auto low = boxes_at(up * 0.96, star), high = boxes_at(up * 0.9601, star);
    for (std::size_t i = 0; i < low.size(); ++i) {
        // Sizes go by steps: the same step, or the next one.
        const double steps = kShadowReachSteps * std::log2(high[i].reach / low[i].reach);
        CHECK_NEAR(steps, std::round(steps), 1e-9);
        CHECK(steps >= -1e-9 && steps <= 1.0 + 1e-9);
    }
    CHECK(low[0].reach == high[0].reach);  // its size depends on the eye's height alone
}

TEST_CASE(only_the_clouds_of_a_kept_shadow_box_are_drawn_again) {
    const Vec3 eye{0.0, 0.0, 0.96};
    const Vec3 star = Vec3{0.3, -0.9, 0.35}.normalized();
    ShadowRefresh refresh;
    (void)refresh.due(boxes_at(eye, star), {1, 1, 0.2});
    const Due due = refresh.due(boxes_at(eye, star), {1, 1, 0.3});
    CHECK(count(due.depths) == 0);
    CHECK(count(due.clouds) == 1);
}
