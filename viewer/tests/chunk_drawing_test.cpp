// Tests of which chunks are drawn while others are being made (no window or
// GPU required).
#include "scene/chunk_drawing.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <random>
#include <set>
#include <unordered_set>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

using Keys = std::vector<ChunkKey>;
using Parts = std::vector<ChunkPart>;

const DeepBall& ball() {
    static const DeepBall ball({.radius = 6.371e6, .depth = 45});
    return ball;
}

ChunkKey chunk_at(int level, const Vec3& towards = {0.3, 0.5, 0.8}) {
    return ball().chunk_of(*ball().locate(towards.normalized() * 6.3e6), level);
}

/// The four chunks a level finer of one's inner half.
Keys layer_under(const ChunkKey& key) {
    Keys out;
    for (const ChunkKey& child : ball().child_chunks(key)) {
        if (child.group == 2 * key.group) out.push_back(child);
    }
    return out;
}

Keys sorted(Keys keys) {
    std::ranges::sort(keys);
    return keys;
}

Keys without(Keys keys, const Keys& gone) {
    std::erase_if(keys, [&](const ChunkKey& key) { return std::ranges::find(gone, key) != gone.end(); });
    return keys;
}

Keys with(Keys keys, const ChunkKey& key) {
    keys.push_back(key);
    return keys;
}

struct Case {
    Keys picked;
    ChunkDrawing before{};
    Keys missing{};
    std::unordered_set<ChunkKey> backdrop{};
    std::size_t unseen = 0;  ///< the last of those picked

    [[nodiscard]] ChunkDrawing next() const {
        const ChunkTest ready = [&](const ChunkKey& key) { return std::ranges::find(missing, key) == missing.end(); };
        return next_drawing(ball(), {picked, picked.size() - unseen, backdrop}, before, ready);
    }
};

/// Two levels under a chunk, one layer of them: its 16 columns.
struct Sixteen {
    ChunkKey over = chunk_at(6);
    Keys children = layer_under(over);
    Keys all = [this] {
        Keys out;
        for (const ChunkKey& child : children) std::ranges::copy(layer_under(child), std::back_inserter(out));
        return out;
    }();
};

}  // namespace

TEST_CASE(chunk_drawing_draws_those_picked_once_ready) {
    const Keys children = ball().child_chunks(chunk_at(4));
    CHECK((Case{.picked = children}.next() == ChunkDrawing{children, {}}));
    // Whatever was drawn before.
    const ChunkDrawing before{{chunk_at(4), chunk_at(4, {-0.6, 0.2, -0.7})}, {}};
    CHECK((Case{.picked = children, .before = before}.next() == ChunkDrawing{children, {}}));
    // With nothing to draw in the place of one missing, the rest.
    CHECK((Case{.picked = children, .missing = {children[0]}}.next() ==
           ChunkDrawing{without(children, {children[0]}), {}}));
}

TEST_CASE(chunk_drawing_keeps_a_chunk_whole_until_the_finer_ones_are_all_ready) {
    const ChunkKey over = chunk_at(5);
    const Keys children = ball().child_chunks(over);
    const ChunkKey far = chunk_at(4, {-0.6, 0.2, -0.7});  // drawn before, picked no more
    const Case one{.picked = children, .before = {{over, far}, {}}, .missing = {children[0]}};
    CHECK((one.next() == ChunkDrawing{{over}, {}}));
    // And a frame later, as it was left.
    CHECK((Case{.picked = children, .before = one.next(), .missing = {children[0]}}.next() == one.next()));
    CHECK((Case{.picked = children, .before = one.next()}.next() == ChunkDrawing{children, {}}));
    // What is missing cannot be seen: it does not hold it.
    Keys last = with(without(children, {children[0]}), children[0]);
    CHECK((Case{.picked = last, .before = {{over}, {}}, .missing = {children[0]}, .unseen = 1}.next() ==
           ChunkDrawing{without(children, {children[0]}), {}}));
    // It is gone from the GPU: it cannot stay.
    CHECK((Case{.picked = children, .before = {{over}, {}}, .missing = {children[0], over}}.next() ==
           ChunkDrawing{without(children, {children[0]}), {}}));
}

TEST_CASE(chunk_drawing_keeps_finer_chunks_until_the_coarser_one_is_ready) {
    const Sixteen of;
    const Keys coarse{of.over};
    const Keys drawn = sorted(of.all);
    CHECK((Case{.picked = coarse, .before = {drawn, {}}, .missing = coarse}.next() == ChunkDrawing{drawn, {}}));
    CHECK((Case{.picked = coarse, .before = {drawn, {}}}.next() == ChunkDrawing{coarse, {}}));
}

TEST_CASE(chunk_drawing_fills_only_the_gaps) {
    const Sixteen of;
    CHECK(of.all.size() == 16);
    if (of.all.size() != 16) return;
    const auto gap = [&](const Keys& missing) {
        return Case{.picked = of.all, .missing = missing, .backdrop = {of.over}}.next();
    };
    // One missing: over its quad. The four of a child: over the child's.
    CHECK((gap({of.all[5]}) ==
           ChunkDrawing{with(without(of.all, {of.all[5]}), of.over), {{of.over, column_of(of.all[5]), false}}}));
    const Keys four(of.all.begin() + 4, of.all.begin() + 8);
    CHECK((gap(four) == ChunkDrawing{with(without(of.all, four), of.over), {{of.over, column_of(of.children[1]), false}}}));
    // All: whole. The same if it was drawn before, instead of the backdrop.
    CHECK((gap(of.all) == ChunkDrawing{{of.over}, {}}));
    CHECK((Case{.picked = of.all, .before = {{of.over}, {}}, .missing = of.all}.next() == ChunkDrawing{{of.over}, {}}));
    // One that cannot be seen leaves no gap.
    CHECK((Case{.picked = of.all, .missing = {of.all[15]}, .backdrop = {of.over}, .unseen = 1}.next() ==
           ChunkDrawing{without(of.all, {of.all[15]}), {}}));

    // Under another drawn: only its layer.
    ChunkKey above = of.all[5];
    ++above.group;
    const Keys two = with(of.all, above);
    CHECK((Case{.picked = two, .missing = {of.all[5]}, .backdrop = {of.over}}.next().parts ==
           Parts{{of.over, of.all[5], true}}));

    // Where the finer ones kept leave one.
    const Keys three(of.all.begin(), of.all.begin() + 3);
    const Case between{.picked = {of.children[0]}, .before = {three, {}}, .missing = {of.children[0]}, .backdrop = {of.over}};
    CHECK((between.next() == ChunkDrawing{sorted(with(three, of.over)), {{of.over, column_of(of.all[3]), false}}}));
}

TEST_CASE(chunk_drawing_never_overlaps_nor_leaves_a_gap) {
    // Walks at random, with chunks that take a while to be ready: whatever is
    // drawn, each of the 64 columns two levels under is covered once.
    std::mt19937 random(7);
    const ChunkKey top = chunk_at(7);
    Keys finest{top};
    for (int i = 0; i < 3; ++i) {
        Keys next;
        for (const ChunkKey& key : finest) std::ranges::copy(layer_under(key), std::back_inserter(next));
        finest = next;
    }
    CHECK(finest.size() == 64);
    const auto over_at = [&](ChunkKey key, int level) {
        while (key.level < level) key = ball().parent_chunk(key);
        return key;
    };
    const std::unordered_set<ChunkKey> backdrop{top};
    ChunkDrawing drawing;
    std::set<ChunkKey> ready_ones{top};
    int bad = 0, coarser = 0;
    for (int step = 0; step < 400; ++step) {
        // Finer near a place that moves, at three levels.
        const std::size_t eye = (static_cast<std::size_t>(step) / 5) % finest.size();
        std::set<ChunkKey> picks;
        for (std::size_t i = 0; i < finest.size(); ++i) {
            const int level = i / 16 != eye / 16 ? 6 : (i / 4 != eye / 4 ? 5 : 4);
            picks.insert(over_at(finest[i], level));
        }
        const Keys picked(picks.begin(), picks.end());
        for (const ChunkKey& key : picked) {
            if (random() % 6 == 0) ready_ones.insert(key);
        }
        if (step % 50 == 49) ready_ones = {top};  // all let go of
        const ChunkDrawing next = next_drawing(
            ball(), {picked, picked.size(), backdrop}, drawing,
            [&](const ChunkKey& key) { return ready_ones.contains(key); });
        for (const ChunkKey& place : finest) {
            int times = 0;
            for (const ChunkKey& key : next.chunks) {
                if (over_at(place, key.level) != key) continue;
                const auto parts = parts_of(next.parts, key);
                times += parts.empty() || std::ranges::any_of(parts, [&](const ChunkPart& part) {
                             const ChunkKey within = over_at(place, part.within.level);
                             return part.layer ? within == part.within : column_of(within) == part.within;
                         });
            }
            bad += times == 1 ? 0 : 1;
        }
        coarser += next.parts.empty() ? 0 : 1;
        drawing = next;
    }
    CHECK(bad == 0);
    CHECK(coarser > 0);
}
