// Tests of the cells that fall in the world, and of how they are seen.
#include "scene/deep_controls.hpp"
#include "scene/deep_world.hpp"
#include "scene/falling_cells.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(terrain::DeepMaterial::Water);
constexpr auto kRock = static_cast<std::uint8_t>(terrain::DeepMaterial::Rock);

/// A pillar on the ground beside a place, one cell wide.
struct Pillar {
    DeepWorld world;
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    DeepCellId foot;  ///< its first cell over the ground

    explicit Pillar(std::uint32_t high, const DeepWorldOptions& options = {})
        : world(terrain::DeepTerrainParams{}, options) {
        const Vec3 place = camera.eye + camera.local().ahead * 3.0;
        foot = world.cast(place + place.normalized() * 5.0, -place.normalized(), 20.0)->cell;
        while (at(foot) != kAir) ++foot.shell;
        for (std::uint32_t n = 0; n < high; ++n) world.changes().put(up(n), kRock);
    }
    DeepCellId up(std::uint32_t n) const {
        DeepCellId id = foot;
        id.shell += n;
        return id;
    }
    std::uint8_t at(const DeepCellId& id) { return world.edits().contents(world.ball().cell_of(id)); }
    void dig(const DeepCellId& id) { world.changes().put(id, kAir); }
};

}  // namespace

TEST_CASE(falling_cells_fall_in_the_world_and_are_kept) {
    Pillar p(6);
    CHECK(p.world.changes().fall(0.02).changed == false);
    while (!p.world.changes().settled()) p.world.changes().fall(0.02);
    p.dig(p.up(0));
    p.dig(p.up(1));
    DeepChanges::Fallen first;  // looked for so long a frame at most
    for (int i = 0; i < 1000 && !first.changed; ++i) first = p.world.changes().fall(0.02);
    CHECK(first.changed && first.stopped == 0);
    CHECK(p.at(p.up(5)) == kAir && p.world.changes().falling().size() == 1);
    double down = 0.0;
    std::size_t stopped = 0;
    for (int i = 0; i < 100 && stopped == 0; ++i) {
        stopped = p.world.changes().fall(0.02).stopped;
        const std::vector<FallingCells::Look> looks = p.world.changes().falling();
        CHECK(looks.size() == 1);
        if (looks.empty()) return;
        const FallingCells::Look& look = looks.front();
        // Down all the time; on the grid, from some cells to others.
        CHECK(look.down >= down);
        down = look.down;
        const double cell = p.world.ball().shell_thickness();
        for (const double at : {look.from, look.next}) CHECK_NEAR(at / cell, std::round(at / cell), 1e-9);
        CHECK(look.from <= look.next && look.share >= 0.0 && look.share <= 1.0);
        CHECK(look.stopped || stopped == 0);
    }
    CHECK(stopped == 4);
    CHECK_NEAR(down, 2.0 * p.world.ball().shell_thickness(), 1e-9);
    CHECK(p.at(p.up(0)) == kRock && p.at(p.up(3)) == kRock && p.at(p.up(4)) == kAir);
    // Drawn some more, whole where it stopped, and then no more.
    for (int i = 0; i < 12; ++i) p.world.changes().fall(0.02);
    CHECK(p.world.changes().falling().size() == 1);
    CHECK_NEAR(p.world.changes().falling().front().share, 1.0, 0.0);
    CHECK_NEAR(p.world.changes().falling().front().next, down, 1e-9);
    for (int i = 0; i < 30; ++i) p.world.changes().fall(0.02);
    CHECK(p.world.changes().falling().empty() && p.world.changes().settled());
}

TEST_CASE(falling_cells_stop_before_they_are_saved) {
    const auto folder = std::filesystem::temp_directory_path() / ("sphorex_falling_" + std::to_string(std::random_device{}()));
    DeepWorldOptions options;
    options.edits = folder;
    Pillar p(5, options);
    p.world.changes().settle();
    p.dig(p.up(0));
    while (!p.world.changes().fall(0.02).changed && !p.world.changes().settled()) {}
    CHECK(!p.world.changes().settled());
    p.world.save();
    CHECK(p.world.changes().settled() && p.world.changes().falling().empty());
    CHECK(p.at(p.up(0)) == kRock && p.at(p.up(3)) == kRock && p.at(p.up(4)) == kAir);
    std::filesystem::remove_all(folder);
}

TEST_CASE(falling_cells_are_not_waited_for_if_nothing_is_kept) {
    // The viewer closes at once, with a tree midway down.
    Pillar p(5);
    p.world.changes().settle();
    p.dig(p.up(0));
    while (!p.world.changes().fall(0.02).changed && !p.world.changes().settled()) {}
    p.world.save();
    CHECK(!p.world.changes().settled());
}

TEST_CASE(falling_cells_come_down_after_a_blast) {
    Pillar p(9);
    while (!p.world.changes().settled()) p.world.changes().fall(0.02);
    const Vec3 ahead = p.camera.local().ahead;
    // Beside its foot, on the side of the eye.
    const Vec3 beside = p.camera.eye + ahead * 1.5;
    const auto ground = p.world.cast(beside, -beside.normalized(), 20.0);
    CHECK(ground.has_value());
    if (!ground) return;
    // This high over it: what flies, and how far, changes much with the place.
    const DeepBall& ball = p.world.ball();
    const double top = ball.boundary(ground->cell.shell + 1);
    const Vec3 charge = beside.normalized() * (top + 0.0823 * ball.shell_thickness());
    const std::size_t taken = p.world.changes().explode(charge, 100.0);
    CHECK(taken > 20 && taken < 1'000);
    CHECK(!p.world.changes().settled() && p.world.contents(ground->point) == kAir);
    // What it throws is drawn flying, in every frame of its way, whatever is being written.
    std::size_t flying = 0, stuck = 0;
    double before = 0.0;
    std::uint64_t followed = 0;
    std::set<std::shared_ptr<const ChunkMesh>> in;  // the cells it was drawn in
    for (int i = 0; i < 5'000 && !p.world.changes().settled(); ++i) {
        p.world.changes().fall(1.0 / 60.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));  // their meshes are made on other threads
        std::size_t now = 0;
        for (const FallingCells::Look& look : p.world.changes().falling()) {
            if (!look.flown || look.stopped) continue;
            ++now;
            if (followed == 0) followed = look.number;
            if (look.number != followed) continue;
            CHECK(look.turn.has_value() && !look.meshes.empty() && !look.next_meshes.empty());
            in.insert(look.next_meshes.begin(), look.next_meshes.end());
            stuck += look.flown->length() == before;
            before = look.flown->length();
        }
        flying = std::max(flying, now);
    }
    CHECK(flying > 3 && before > 1.0 && stuck <= 1 && in.size() > 2);
    CHECK(p.world.changes().settled() && p.at(p.up(8)) == kAir);
}

TEST_CASE(explosions_on_another_thread_are_as_those_waited_for) {
    Pillar waited(9), meanwhile(9);
    std::vector<Vec3> places;
    for (const double ahead : {1.5, 4.0, 6.0}) {
        const Vec3 over = waited.camera.eye + waited.camera.local().ahead * ahead;
        const auto ground = waited.world.cast(over, -over.normalized(), 20.0);
        CHECK(ground.has_value());
        if (ground) places.push_back(ground->before);
    }
    for (Pillar* p : {&waited, &meanwhile}) p->world.changes().settle();
    std::size_t taken = 0;  // the next ones, of what the first left
    for (const Vec3& place : places) taken += waited.world.changes().explode(place, 60.0);
    CHECK(taken > 20);
    for (const Vec3& place : places) meanwhile.world.changes().explode_meanwhile(place, 60.0);
    CHECK(meanwhile.world.changes().exploding() && !meanwhile.world.changes().settled() && !meanwhile.world.changes().only_falls());
    // The world is looked at meanwhile; and an edit waits for all of them.
    for (const Vec3& place : places) (void)meanwhile.world.cast_to_dig(place, -place.normalized(), 10.0);
    CHECK(!meanwhile.world.changes().still());
    CHECK(!meanwhile.world.changes().put(meanwhile.up(200), kAir));
    CHECK(!meanwhile.world.changes().exploding());
    CHECK(meanwhile.world.edits().edit_count() == waited.world.edits().edit_count());
    const DeepCamera::Frame l = waited.camera.local();
    std::size_t air = 0;
    for (double x = -4.0; x < 12.0; x += 0.45) {
        for (double y = -7.0; y < 7.0; y += 0.45) {
            for (double z = -9.0; z < 3.0; z += 0.45) {
                const Vec3 at = waited.camera.eye + l.ahead * x + l.right * y + l.up * z;
                const std::uint8_t holds = waited.world.contents(at);
                CHECK(meanwhile.world.contents(at) == holds);
                air += holds == kAir ? 1 : 0;
            }
        }
    }
    CHECK(air > 0);
    // It is told of, once, and all comes to rest.
    CHECK(meanwhile.world.changes().fall(0.0).changed);
    for (int i = 0; i < 5'000 && !meanwhile.world.changes().settled(); ++i) {
        meanwhile.world.changes().fall(1.0 / 60.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(meanwhile.world.changes().settled());
}

TEST_CASE(explosions_go_on_with_the_frames_and_with_the_end) {
    {
        Pillar p(3);
        p.world.changes().settle();
        p.world.changes().explode_meanwhile(p.camera.eye - p.camera.local().up * 1.5, 100.0);
        bool told = false;
        for (int i = 0; i < 10'000 && !told; ++i) {
            const bool before = p.world.changes().exploding();
            told = p.world.changes().fall(1.0 / 60.0).changed && before;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(told && !p.world.changes().exploding() && p.world.edits().edit_count() > 20);
        // Settled, those asked for are done too.
        p.world.changes().explode_meanwhile(p.camera.eye - p.camera.local().up * 4.0, 50.0);
        p.world.changes().settle();
        CHECK(p.world.changes().settled() && !p.world.changes().exploding());
    }
    // Closed with one going on and another to begin.
    Pillar p(3);
    for (int i = 0; i < 2; ++i) p.world.changes().explode_meanwhile(p.camera.eye - p.camera.local().up * 1.5, 100.0);
}

TEST_CASE(falling_cells_have_the_faces_of_their_piece) {
    const DeepBall ball({.radius = 6.371e6, .depth = 45});
    const DeepCellId cell = *ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6);
    terrain::FallingPiece piece;
    piece.parts.push_back({cell, kRock});
    const auto meshes = falling_meshes(ball, piece);
    CHECK(meshes.size() == 1);
    // Its six faces, of two triangles each.
    CHECK(meshes.front()->opaque.size() == 3 * 12 && meshes.front()->translucent.empty());
    // Every cell of a chunk's edge and those across: a mesh each, closed.
    piece.parts.clear();
    std::size_t most = 0;
    DeepCellId next = cell;
    for (int i = 0; i < 200; ++i) {
        piece.parts.push_back({next, kRock});
        // Straight on: into the one farthest from the first.
        DeepCellId far = next;
        for (std::size_t e = 0; e < 4; ++e) {
            const DeepCellId to = ball.first_cell(neighbour_cells(ball, ball.cell_of(next))[e]);
            const auto away = [&](const DeepCellId& id) {
                return (ball.quad(id).middle() - ball.quad(cell).middle()).length();
            };
            if (std::ranges::find(piece.parts, to, &terrain::FallingPiece::Part::cell) != piece.parts.end()) continue;
            if (far == next || away(to) > away(far)) far = to;
        }
        next = far;
        most = std::max(most, falling_meshes(ball, piece).size());
        if (most > 1) break;
    }
    CHECK(most == 2);
}

TEST_CASE(falling_cells_turn_with_their_tree) {
    const DeepBall ball({.radius = 6.371e6, .depth = 45});
    constexpr auto kBark = static_cast<std::uint8_t>(terrain::DeepMaterial::Bark);
    const DeepCellId foot = *ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6);
    terrain::FallingPiece tree;
    tree.number = 1;
    for (std::uint32_t n = 0; n < 8; ++n) {
        DeepCellId cell = foot;
        cell.shell += n;
        tree.parts.push_back({cell, kBark});
    }
    const Vec3 up = ball.quad(foot).middle();
    FallingCells falling;
    falling.advance(ball, {tree}, {}, 0.02);
    const auto upright = falling.looks().front().next_meshes;
    CHECK(upright == falling.looks().front().meshes);
    tree.turn = terrain::Turn{.pivot = up * ball.boundary(foot.shell),
                              .axis = cross(up, Vec3{0.0, 0.0, 1.0}).normalized()};
    bool turned = false;
    // In other cells in time: they are made on another thread.
    for (int i = 0; i < 2000 && !turned; ++i) {
        tree.turn->angle = std::min(1.0, tree.turn->angle + 0.02);
        falling.advance(ball, {tree}, {}, 0.02);
        const FallingCells::Look look = falling.looks().front();
        CHECK(look.turn && look.turn->angle == tree.turn->angle && look.whole == 1.0);
        turned = look.next_meshes != upright;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(turned);
    // Lying: in the cells it is in, and then no more.
    tree.landed = terrain::turned_cells(ball, tree, *tree.turn);
    falling.advance(ball, {}, {tree}, 0.02);
    CHECK(falling.looks().front().stopped && !falling.looks().front().next_meshes.empty());
    falling.advance(ball, {}, {}, 0.2);
    CHECK(falling.looks().front().share == 1.0 && falling.looks().front().whole < 1.0);
    falling.advance(ball, {}, {}, 0.2);
    CHECK(falling.empty());
}

TEST_CASE(falling_cells_make_nothing_for_the_grid_when_smooth) {
    const DeepBall ball({.radius = 6.371e6, .depth = 45});
    const DeepCellId foot = *ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6);
    terrain::FallingPiece tree;
    tree.number = 1;
    for (std::uint32_t n = 0; n < 8; ++n) {
        DeepCellId cell = foot;
        cell.shell += n;
        tree.parts.push_back({cell, kRock});
    }
    FallingCells falling;
    falling.show_on_grid(false);
    const auto look = [&] { return falling.looks().front(); };
    const auto smooth = [&] {
        return !look().on_grid && look().meshes.size() == 1 && look().from_meshes.empty() && look().next_meshes.empty();
    };
    tree.fallen = 1.5;
    falling.advance(ball, {tree}, {}, 0.02);
    CHECK(smooth());
    CHECK_NEAR(look().down, 1.5 * ball.shell_thickness(), 1e-9);
    // Over to the grid at once as it comes straight down, and back.
    falling.show_on_grid(true);
    falling.advance(ball, {tree}, {}, 0.02);
    CHECK(look().on_grid && look().next_meshes == look().meshes);
    falling.show_on_grid(false);
    falling.advance(ball, {tree}, {}, 0.02);
    CHECK(!look().on_grid);
    // Turning, it is seen smooth until it has its cells there, whole then.
    const Vec3 up = ball.quad(foot).middle();
    tree.turn = terrain::Turn{.pivot = up * ball.boundary(foot.shell),
                              .axis = cross(up, Vec3{0.0, 0.0, 1.0}).normalized()};
    tree.turn->angle = 0.4;
    falling.advance(ball, {tree}, {}, 0.02);
    CHECK(!look().on_grid && look().turn && look().turn->angle == 0.4);
    falling.show_on_grid(true);
    for (int i = 0; i < 2000 && !look().on_grid; ++i) {
        falling.advance(ball, {tree}, {}, 0.02);
        CHECK(look().on_grid || look().turn);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(look().on_grid && !look().next_meshes.empty() && look().next_meshes != look().meshes && look().share == 1.0);
    // Lying, smooth: only what it is of goes, as it was.
    falling.show_on_grid(false);
    tree.landed = terrain::turned_cells(ball, tree, *tree.turn);
    falling.advance(ball, {}, {tree}, 0.02);
    CHECK(look().stopped && !look().on_grid);
    falling.advance(ball, {}, {}, 0.4);
    CHECK(falling.empty());
}

TEST_CASE(deep_walker_rises_out_of_what_falls_on_it) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    DeepWalker walker;
    walker.set_walking(true);
    const Vec3 before = camera.eye;
    walker.rise_out(world, camera);
    CHECK(camera.eye == before);  // nothing there
    world.changes().fill(camera.eye, 3.0, kRock);
    CHECK(world.solid(camera.eye));
    walker.rise_out(world, camera);
    CHECK(!world.solid(camera.eye));
    const double risen = (camera.eye - before).length();
    CHECK(risen > 3.0 && risen < 7.0);
}

TEST_CASE(what_falls_on_another_thread_ends_as_what_is_waited_for) {
    // Too low to turn over: where that ends is by how long the steps are.
    Pillar waited(6), meanwhile(6);
    for (Pillar* p : {&waited, &meanwhile}) {
        p->world.changes().settle();
        p->dig(p->up(0));
        p->dig(p->up(1));
    }
    std::size_t stopped = 0;
    for (int i = 0; i < 5'000 && !waited.world.changes().settled(); ++i) stopped += waited.world.changes().fall(1.0 / 60.0).stopped;
    CHECK(waited.world.changes().settled() && stopped > 0);
    std::size_t its = 0, seen = 0;
    bool changed = false;
    double down = 0.0;
    for (int i = 0; i < 5'000 && (!meanwhile.world.changes().settled() || !meanwhile.world.changes().falling().empty()); ++i) {
        const DeepChanges::Fallen fallen = meanwhile.world.changes().fall_meanwhile(1.0 / 60.0);
        its += fallen.stopped;
        changed = changed || fallen.changed;
        // The world is looked at, as the frames do.
        (void)meanwhile.world.cast_to_dig(meanwhile.camera.eye, meanwhile.camera.local().ahead, 8.0);
        for (const FallingCells::Look& look : meanwhile.world.changes().falling()) {
            ++seen;
            CHECK(look.down >= down);
            down = look.down;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(changed && its == stopped && seen > 10 && down > 0.0);
    CHECK(meanwhile.world.changes().settled() && meanwhile.world.changes().still() && meanwhile.world.changes().falling().empty());
    for (std::uint32_t n = 0; n < 6; ++n) CHECK(meanwhile.at(meanwhile.up(n)) == waited.at(waited.up(n)));
    CHECK(meanwhile.world.edits().edit_count() == waited.world.edits().edit_count());
    // Nothing more is told, nor begun.
    const DeepChanges::Fallen after = meanwhile.world.changes().fall_meanwhile(1.0 / 60.0);
    CHECK(!after.changed && after.stopped == 0 && meanwhile.world.changes().settled());
}

TEST_CASE(the_world_is_edited_while_it_falls_on_another_thread) {
    Pillar p(12);
    p.world.changes().settle();
    p.dig(p.up(0));
    // A blast, edits and water in the midst of it, and the end of it all at once.
    for (int i = 0; i < 300; ++i) {
        p.world.changes().fall_meanwhile(1.0 / 60.0, p.camera.eye);
        if (i == 5) p.world.changes().explode_meanwhile(p.camera.eye - p.camera.local().up * 1.5, 60.0);
        if (i == 40) p.world.changes().put(p.up(20), kWater);
        if (i % 50 == 20) {
            const auto hit = p.world.cast_to_dig(p.camera.eye, -p.camera.local().up, 10.0);
            if (hit) {
                p.dig(hit->cell);
                CHECK(p.at(hit->cell) == kAir);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!p.world.changes().exploding());
    p.world.changes().settle();
    CHECK(p.world.changes().settled() && p.world.changes().falling().empty());
    // Closed while it goes on.
    p.world.changes().put(p.up(25), kRock);
    p.world.changes().fall_meanwhile(1.0 / 60.0);
}

TEST_CASE(falling_cells_are_seen_evenly_however_long_the_steps) {
    const auto at = [](double down) {
        FallingCells::Look look;
        look.number = 7;
        look.down = down;
        return std::vector{look};
    };
    FallingSeen seen;
    CHECK(seen.looks().empty());
    constexpr double kFrame = 1.0 / 60.0;
    // At 6 m/s, in steps of one frame and, each ten, one of three.
    seen.add(at(0.0), 0.0);
    double pending = 0.0, worked = 0.0, down = 0.0;
    int left = 0;
    for (int i = 0; i < 300; ++i) {
        pending += kFrame;
        double step = 0.0;
        if (left == 0) {
            step = pending;
            pending = 0.0;
            worked += step;
            seen.add(at(6.0 * worked), step);
            left = i % 10 == 0 ? 3 : 1;
        }
        --left;
        seen.advance(kFrame, pending);
        const double now = seen.looks().front().down;
        if (i > 30) {
            CHECK(now - down > 0.5 * 6.0 * kFrame && now - down < 1.5 * 6.0 * kFrame);
            CHECK(now <= 6.0 * worked && now > 6.0 * (i * kFrame - 3.0 * FallingSeen::kBehindS));
        }
        down = now;
    }
    // Another let loose since is there at once; one that broke off it, not before its time.
    std::vector<FallingCells::Look> more = at(6.0 * worked);
    more.resize(3);
    more[1].number = 8;
    more[2].number = 9;
    more[2].turn.emplace().angle = 1.0;
    seen.add(more, 0.2);
    CHECK(seen.looks().size() == 2 && seen.looks().back().number == 8);
    // With nothing going on, it is seen to its end.
    seen.add({}, kFrame);
    for (int i = 0; i < 60; ++i) seen.advance(kFrame, std::nullopt);
    CHECK(seen.looks().empty());
}

TEST_CASE(falling_cells_are_seen_turned_and_flown_between_steps) {
    FallingCells::Look from, to;
    from.number = to.number = 1;
    from.down = to.down = 2.0;
    to.turn = terrain::Turn{.pivot = {1.0, 0.0, 0.0}, .axis = {0.0, 0.0, 1.0}, .angle = 0.4};
    FallingSeen seen;
    seen.show({from});
    seen.add({to}, 0.1);
    to.turn->angle = 1.0;
    seen.add({to}, 0.1);
    double angle = 0.0;
    for (int i = 0; i < 40; ++i) {
        seen.advance(0.01, 0.05);
        const FallingCells::Look look = seen.looks().front();
        const double now = look.turn ? look.turn->angle : 0.0;
        CHECK(now >= angle && now - angle < 0.1 && look.down == 2.0);
        angle = now;
    }
    CHECK_NEAR(angle, 1.0, 1e-12);
    from.turn = to.turn;
    from.flown = Vec3{};
    to = from;
    to.flown = Vec3{4.0, 0.0, 0.0};
    seen.show({from});
    seen.add({to}, 0.1);
    seen.advance(0.05, 0.05);
    const Vec3 flown = *seen.looks().front().flown;
    CHECK(flown.x > 0.5 && flown.x < 3.5);
}

TEST_CASE(cells_are_put_in_their_turn_while_it_falls_on_another_thread) {
    Pillar p(6);
    p.world.changes().settle();
    // With nothing going on, at once.
    CHECK(p.world.changes().put_meanwhile(p.up(20), kRock) && p.at(p.up(20)) == kRock);
    CHECK(!p.world.changes().put_meanwhile(p.up(20), kRock));
    CHECK(p.world.changes().put_meanwhile(p.up(20), kAir) && p.at(p.up(20)) == kAir);
    p.world.changes().settle();
    // After an explosion, in the order asked for.
    const Vec3 place = p.camera.eye - p.camera.local().up * 1.5;
    p.world.changes().explode_meanwhile(place, 60.0);
    CHECK(p.world.changes().put_meanwhile(p.up(30), kRock));
    CHECK(p.world.changes().put_meanwhile(p.up(30), kAir));
    CHECK(p.world.changes().put_meanwhile(p.up(30), kRock));
    CHECK(p.world.changes().put_meanwhile(p.up(30), kAir));
    CHECK(p.world.changes().fill_meanwhile(place, 1.0, kRock));
    CHECK(p.world.changes().exploding() && !p.world.changes().settled());
    bool put = false;
    for (int i = 0; i < 10'000 && !put; ++i) {
        const DeepChanges::Fallen fallen = p.world.changes().fall_meanwhile(1.0 / 60.0);
        put = fallen.put && p.world.contents(place) == kRock;
        CHECK(!fallen.put || fallen.changed);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(put && p.at(p.up(30)) == kAir && !p.world.changes().exploding());
    // What is asked for last holds, over what fell.
    p.world.changes().settle();
    p.dig(p.up(0));
    for (int i = 0; i < 40; ++i) {
        p.world.changes().put_meanwhile(p.up(0), i % 2 == 0 ? kRock : kAir);
        p.world.changes().fall_meanwhile(1.0 / 60.0);
    }
    p.world.changes().put_meanwhile(p.up(40), kRock);
    p.world.changes().settle();
    CHECK(p.world.changes().settled() && p.at(p.up(40)) == kRock);
}

TEST_CASE(what_turns_over_waits_for_none_of_what_is_written) {
    Pillar p(12);
    p.world.changes().show_falling_on_grid(false);
    p.world.changes().settle();
    // A large ball in the air, which one cell beside it taken away lets loose.
    const DeepCamera::Frame l = p.camera.local();
    const Vec3 middle = p.camera.eye - l.ahead * 20.0 + l.up * 20.0;
    CHECK(p.world.changes().fill(middle, 7.0, kRock) > 500);
    const DeepCellId beside = *p.world.ball().locate(middle + l.up * 7.5);
    p.world.changes().put(beside, kRock);
    p.world.changes().settle();
    p.dig(p.up(0));
    const auto pillar = [&]() -> std::optional<FallingCells::Look> {
        for (const FallingCells::Look& look : p.world.changes().falling()) {
            if (look.turn && !look.stopped) return look;
        }
        return std::nullopt;
    };
    for (int i = 0; i < 2'000 && !(pillar() && pillar()->turn->angle > 0.05); ++i) p.world.changes().fall(1.0 / 60.0);
    CHECK(pillar().has_value());
    p.dig(beside);
    // It goes on all the time that the ball is taken out of the grid.
    std::size_t frames = 0, still = 0;
    double angle = pillar() ? pillar()->turn->angle : 0.0;
    bool loose = false;
    for (int i = 0; i < 60; ++i) {  // long before it meets anything
        p.world.changes().fall(1.0 / 60.0);
        const auto now = pillar();
        if (!now) break;
        ++frames;
        still += now->turn->angle == angle;
        angle = now->turn->angle;
        loose = loose || p.world.changes().falling().size() > 1;
    }
    CHECK(loose && frames == 60 && still == 0);
    p.world.changes().settle();
    CHECK(p.world.changes().settled());
}
