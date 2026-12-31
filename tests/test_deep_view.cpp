// Tests of the chunks an eye needs: they never overlap, look no larger than
// a few pixels, follow the eye from one update to the next, and pass over
// what is uniform or out of sight.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <set>
#include <unordered_set>
#include <vector>

using namespace sphorex;

namespace {

constexpr double kEarth = 6.371e6;  // m

/// A ball whose contents change only at radius `surface`.
ChunkClassifier sphere_at(double surface) {
    return [surface](const ChunkBounds& b) {
        return b.r_inner <= surface && surface <= b.r_outer ? ChunkFill::Mixed : ChunkFill::Uniform;
    };
}

/// A view from `eye` towards `target`, with a square window this wide
/// (tangent of half its angle).
View look(const Vec3& eye, const Vec3& target, double half, double opaque) {
    const Vec3 ahead = (target - eye).normalized();
    const Vec3 right = cross(ahead, Vec3{0.0, 1.0, 0.0}).normalized();
    const Vec3 up = cross(right, ahead);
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

double chunk_volume(const DeepBall& ball, const ChunkKey& key) {
    const ChunkBounds b = ball.bounds(key);
    return b.quad.area() * (std::pow(b.r_outer, 3) - std::pow(b.r_inner, 3)) / 3.0;
}

/// No chunk selected holds another selected one.
bool none_overlap(const DeepBall& ball, const std::vector<ChunkKey>& chunks) {
    const std::set<ChunkKey> all(chunks.begin(), chunks.end());
    for (ChunkKey key : chunks) {
        while (key.level < kMaxChunkLevel) {
            key = ball.parent_chunk(key);
            if (all.contains(key)) return false;
        }
    }
    return true;
}

/// The mean pixels of the Earth tests: a 1080-pixel window, 60° high.
LodSettings screen() { return {pixels_per_radian(std::numbers::pi / 3.0, 1080.0), kDetailPixels, 0.25}; }

}  // namespace

TEST_CASE(chunk_parents_and_children) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    std::mt19937_64 rng(1);
    for (int k = 0; k < 40; ++k) {
        const double r = kEarth - static_cast<double>(rng() % 2'000'000);
        const Vec3 dir = Vec3{std::sin(k * 1.3), std::cos(k * 0.7), std::sin(k * 2.9)}.normalized();
        const DeepCellId id = *ball.locate(dir * r);
        for (int level = 1; level <= kMaxChunkLevel; ++level) {
            const ChunkKey key = ball.chunk_of(id, level);
            CHECK(ball.parent_chunk(ball.chunk_of(id, level - 1)) == key);
            const std::vector<ChunkKey> children = ball.child_chunks(key);
            CHECK(!children.empty() && children.size() <= 8u);
            CHECK(std::is_sorted(children.begin(), children.end()));
            CHECK(std::find(children.begin(), children.end(), ball.chunk_of(id, level - 1)) != children.end());
            double volume = 0.0;
            for (const ChunkKey& c : children) {
                CHECK(ball.is_chunk(c));
                CHECK(ball.parent_chunk(c) == key);
                volume += chunk_volume(ball, c);
            }
            CHECK_NEAR(volume / chunk_volume(ball, key), 1.0, 1e-7);
        }
        CHECK_THROWS(ball.parent_chunk(ball.chunk_of(id, kMaxChunkLevel)));
        CHECK_THROWS(ball.child_chunks(ball.chunk_of(id, 0)));
    }
}

TEST_CASE(chunk_distance_is_a_lower_bound) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    std::mt19937_64 rng(2);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const DeepCellId id = *ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * (kEarth - 300.0));
    for (int level = 0; level <= kMaxChunkLevel; level += 2) {
        const ChunkBounds b = ball.bounds(ball.chunk_of(id, level));
        for (int k = 0; k < 50; ++k) {
            // A point in the chunk, and an eye near it or far away.
            const double u = unit(rng), v = unit(rng);
            const std::array<Vec3, 4>& at = b.quad.at;
            const Vec3 dir = ((at[0] * (1.0 - u) + at[1] * u) * (1.0 - v) + (at[3] * (1.0 - u) + at[2] * u) * v).normalized();
            const Vec3 inside = dir * (b.r_inner + unit(rng) * (b.r_outer - b.r_inner));
            const Vec3 eye = inside + Vec3{unit(rng) - 0.5, unit(rng) - 0.5, unit(rng) - 0.5} *
                                          std::pow(10.0, 1.0 + 6.0 * unit(rng));
            CHECK(chunk_distance(eye, b) <= (inside - eye).length() * (1.0 + 1e-9) + 1e-6);
        }
        CHECK(chunk_distance(b.quad.middle() * (0.5 * (b.r_inner + b.r_outer)), b) == 0.0);
    }
}

TEST_CASE(chunk_selection_of_the_whole_volume) {
    // Without a classifier: the whole ball, in chunks that never overlap.
    const DeepBall ball({.radius = 1.0, .depth = 16});
    ChunkSelection selection(ball);
    for (const Vec3& eye : {Vec3{0.0, 0.0, 3.0}, Vec3{0.2, 0.1, 0.4}}) {
        selection.update(eye, {200.0, kDetailPixels, 0.25});
        const std::vector<ChunkKey>& chunks = selection.chunks();
        CHECK(std::is_sorted(chunks.begin(), chunks.end()));
        double volume = 0.0;
        for (const ChunkKey& key : chunks) volume += chunk_volume(ball, key);
        CHECK_NEAR(volume, 4.0 / 3.0 * kPi, 1e-9);
        CHECK(none_overlap(ball, chunks));
    }
}

TEST_CASE(chunk_selection_on_the_earth) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    // The ground half a shell over a boundary, 600 shells under the top.
    const double ground = ball.boundary(ball.num_shells() - 600) + 0.5 * ball.shell_thickness();
    const LodSettings settings = screen();
    for (const double height : {2.0, 300.0, 20'000.0, 2e7}) {
        ChunkSelection selection(ball, sphere_at(ground));
        const Vec3 eye = Vec3{0.6, -0.48, 0.64} * (ground + height);
        const ChunkChanges changes = selection.update(eye, settings);
        const std::vector<ChunkKey>& chunks = selection.chunks();
        CHECK(changes.removed.empty());
        CHECK(changes.added.size() == chunks.size());
        CHECK(chunks.size() < 20'000u);
        CHECK(none_overlap(ball, chunks));
        // Every direction meets the ground in exactly one chunk.
        double angle = 0.0;
        for (const ChunkKey& key : chunks) {
            const ChunkBounds b = ball.bounds(key);
            CHECK(b.r_inner <= ground && ground <= b.r_outer);
            angle += b.quad.area();
            // As fine as it must be, or as fine as there is.
            if (key.level > 0) {
                const double cells = 24.0 * std::ldexp(1.0, key.cell_depth());
                const double width = b.r_outer * std::sqrt(4.0 * kPi / cells);
                const double thickness = std::min<double>(1u << key.level, b.end_shell - b.first_shell) *
                                         ball.shell_thickness();
                CHECK(std::max(width, thickness) <=
                      settings.pixels * chunk_distance(eye, b) / settings.pixels_per_radian * (1.0 + 1e-12));
            }
        }
        CHECK_NEAR(angle, 4.0 * kPi, 1e-6);
        // The nearest first.
        for (std::size_t i = 1; i < changes.added.size(); ++i) {
            CHECK(chunk_distance(eye, ball.bounds(changes.added[i - 1])) <=
                  chunk_distance(eye, ball.bounds(changes.added[i])));
        }
        // Under the eye on the ground, the finest chunks.
        if (height < 10.0) {
            const ChunkKey under = ball.chunk_of(*ball.locate(eye.normalized() * ground));
            CHECK(std::binary_search(chunks.begin(), chunks.end(), under));
        }
    }
}

TEST_CASE(chunk_selection_coarsens_what_is_far) {
    LodSettings settings = screen();
    CHECK(coarser_at(settings, 1e6) == 1.0);  // unless asked for, none
    settings.far_coarser = 2.0;
    settings.full_m = 15.0;
    CHECK(coarser_at(settings, 0.0) == 1.0 && coarser_at(settings, 15.0) == 1.0);
    CHECK_NEAR(coarser_at(settings, 22.5), 1.5, 1e-12);
    CHECK(coarser_at(settings, 30.0) == 2.0 && coarser_at(settings, 1e6) == 2.0);

    const DeepBall ball({.radius = kEarth, .depth = 50});
    const double ground = ball.boundary(ball.num_shells() - 600) + 0.5 * ball.shell_thickness();
    const Vec3 eye = Vec3{0.6, -0.48, 0.64} * (ground + 2.0);
    ChunkSelection even(ball, sphere_at(ground)), coarser(ball, sphere_at(ground));
    even.update(eye, screen());
    coarser.update(eye, settings);
    CHECK(2 * coarser.chunks().size() < even.chunks().size());
    CHECK(none_overlap(ball, coarser.chunks()));
    // The same chunks where nothing may be coarser, and none coarser than it may.
    for (const SelectedChunk& chunk : even.selected()) {
        if (chunk.distance > 5.0) continue;
        CHECK(std::ranges::binary_search(coarser.chunks(), chunk.bounds.key));
    }
    for (const SelectedChunk& chunk : coarser.selected()) {
        const ChunkBounds& b = chunk.bounds;
        if (b.key.level == 0) continue;
        const double width = b.r_outer * std::sqrt(4.0 * kPi / (24.0 * std::ldexp(1.0, b.key.cell_depth())));
        CHECK(width <= settings.pixels * coarser_at(settings, chunk.distance) * chunk.distance /
                           settings.pixels_per_radian * (1.0 + 1e-12));
    }

    settings.far_coarser = 0.5;
    CHECK_THROWS(coarser.update(eye, settings));
    settings.far_coarser = 2.0;
    settings.full_m = -1.0;
    CHECK_THROWS(coarser.update(eye, settings));
}

TEST_CASE(chunk_selection_follows_the_eye) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    const double ground = ball.boundary(ball.num_shells() - 600) + 0.5 * ball.shell_thickness();
    ChunkSelection selection(ball, sphere_at(ground));
    const Vec3 up = Vec3{0.0, 0.6, 0.8};
    const Vec3 east = Vec3{1.0, 0.0, 0.0};
    selection.update(up * (ground + 2.0), screen());
    // Again from the same place: nothing changes.
    const ChunkChanges same = selection.update(up * (ground + 2.0), screen());
    CHECK(same.added.empty() && same.removed.empty());
    std::set<ChunkKey> held(selection.chunks().begin(), selection.chunks().end());
    const std::size_t count = held.size();
    for (int step = 1; step <= 20; ++step) {
        const Vec3 eye = up * (ground + 2.0) + east * (5.0 * step);
        const ChunkChanges changes = selection.update(eye, screen());
        // The changes take the chunks held to those selected, and are few.
        for (const ChunkKey& k : changes.removed) CHECK(held.erase(k) == 1u);
        for (const ChunkKey& k : changes.added) CHECK(held.insert(k).second);
        CHECK(std::equal(held.begin(), held.end(), selection.chunks().begin(), selection.chunks().end()));
        CHECK(changes.added.size() + changes.removed.size() < count / 4);
    }
    // Back and forth by a metre: the hysteresis keeps the chunks.
    const Vec3 at = up * (ground + 2.0) + east * 100.0;
    selection.update(at, screen());
    selection.update(at + east, screen());
    std::size_t churn = 0;
    for (int k = 0; k < 6; ++k) {
        const ChunkChanges changes = selection.update(at + east * (k % 2), screen());
        churn += changes.added.size() + changes.removed.size();
    }
    CHECK(churn == 0u);
}

TEST_CASE(chunk_selection_out_of_view) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    const double ground = ball.boundary(ball.num_shells() - 600) + 0.5 * ball.shell_thickness();
    const Vec3 eye = Vec3{0.0, 0.0, 1.0} * (ground + 50.0);
    const Vec3 ahead = Vec3{0.0, 1.0, 0.0};  // towards the horizon
    const View view = look(eye, eye + ahead, 0.577, ground);
    ChunkSelection all(ball, sphere_at(ground));
    ChunkSelection seen(ball, sphere_at(ground));
    all.update(eye, screen());
    seen.update(eye, screen(), &view);
    CHECK(!seen.chunks().empty());
    CHECK(seen.chunks().size() < all.chunks().size() / 2);
    CHECK(seen.visited() < all.visited());
    // The view leaves chunks out, and splits none differently.
    for (const ChunkKey& k : seen.chunks()) {
        CHECK(std::binary_search(all.chunks().begin(), all.chunks().end(), k));
    }
}

TEST_CASE(chunk_selection_comes_back_into_view_as_it_went) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    const double ground = ball.boundary(ball.num_shells() - 600) + 0.5 * ball.shell_thickness();
    const Vec3 near = Vec3{0.0, 0.0, 1.0} * (ground + 20.0), ahead{0.0, 1.0, 0.0};
    const auto view = [&](const Vec3& from, double way) { return look(from, from + ahead * way, 0.577, ground); };
    const View first = view(near, 1.0), away = view(near, -1.0);
    int told = 0;
    for (const double back : {5.0, 10.0, 15.0, 20.0, 30.0, 40.0}) {
        const Vec3 eye = near - ahead * back;
        const View last = view(eye, 1.0);
        ChunkSelection turned(ball, sphere_at(ground)), still(ball, sphere_at(ground)), fresh(ball, sphere_at(ground));
        turned.update(near, screen(), &first);
        still.update(near, screen(), &first);
        turned.update(near, screen(), &away);
        turned.update(eye, screen(), &last);
        still.update(eye, screen(), &last);
        fresh.update(eye, screen(), &last);
        CHECK(turned.chunks() == still.chunks());
        if (fresh.chunks() != still.chunks()) ++told;
    }
    CHECK(told > 0);  // some were within the hysteresis, or it would tell nothing
}

TEST_CASE(chunk_selection_checks) {
    ChunkSelection selection(DeepBall({.radius = 1.0, .depth = 10}));
    CHECK_THROWS(selection.update({0.0, 0.0, 2.0}, {0.0, 3.0, 0.25}));
    CHECK_THROWS(selection.update({0.0, 0.0, 2.0}, {100.0, 0.0, 0.25}));
    CHECK_THROWS(selection.update({0.0, 0.0, 2.0}, {100.0, 3.0, -1.0}));
}

TEST_CASE(chunk_selection_gives_what_it_found_of_each_chunk_to_the_bit) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    ChunkSelection selection(ball);
    const Vec3 eye = Vec3{1.0, 0.3, -0.2}.normalized() * (kEarth - 300.0);
    selection.update(eye, screen());
    const std::vector<ChunkKey>& keys = selection.chunks();
    const std::vector<SelectedChunk>& selected = selection.selected();
    CHECK(!keys.empty());
    CHECK(selected.size() == keys.size());
    bool same = true;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const ChunkBounds b = ball.bounds(keys[i]);
        const Cone cone = cone_of(b.quad);
        const SelectedChunk& s = selected[i];
        same = same && s.bounds.key == keys[i] && s.bounds.r_inner == b.r_inner && s.bounds.r_outer == b.r_outer &&
               s.bounds.quad.at == b.quad.at &&
               s.cone.angle == cone.angle && s.cone.axis == cone.axis && s.distance == chunk_distance(eye, b);
    }
    CHECK(same);
}
