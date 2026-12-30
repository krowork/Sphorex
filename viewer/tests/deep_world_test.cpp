// Tests of the planet of cells of a metre (no window or GPU required).
#include "scene/deep_controls.hpp"
#include "scene/deep_world.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <unordered_set>
#include <thread>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <numbers>
#include <random>
#include <string>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(terrain::DeepMaterial::Water);

struct TemporaryDirectory {
    std::filesystem::path path;

    TemporaryDirectory() {
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               ("sphorex_deep_world_" + std::to_string(random()) + std::to_string(random()));
    }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}  // namespace

TEST_CASE(deep_camera_looks_and_moves) {
    DeepCamera camera{Vec3{0.3, -0.5, 0.8}.normalized() * 6.4e6};
    for (const double heading : {0.0, 1.0, -2.5}) {
        for (const double pitch : {0.0, 0.7, -1.2}) {
            camera.heading = heading;
            camera.pitch = pitch;
            const DeepCamera::Frame f = camera.frame();
            CHECK_NEAR(f.ahead.length(), 1.0, 1e-12);
            CHECK_NEAR(dot(f.ahead, f.right), 0.0, 1e-12);
            CHECK_NEAR(dot(f.ahead, f.up), 0.0, 1e-12);
            CHECK_NEAR(std::asin(dot(f.ahead, camera.eye.normalized())), pitch, 1e-9);
            CHECK_NEAR(dot(f.right, camera.eye.normalized()), 0.0, 1e-12);  // the horizon is level
        }
    }
    camera.heading = 0.0;
    camera.pitch = 0.0;
    const Vec3 north = camera.local().ahead;
    CHECK(north.z > 0.0);
    const DeepCamera start = camera;
    camera.move(10.0, 0.0, 0.0);
    CHECK_NEAR((camera.eye - start.eye).length(), 10.0, 1e-6);
    CHECK(dot(camera.eye - start.eye, north) > 9.99);
    camera = start;
    camera.move(0.0, 0.0, 5.0);
    CHECK_NEAR(camera.eye.length() - start.eye.length(), 5.0, 1e-6);
    camera.turn(0.0, 10.0);
    CHECK(camera.pitch < 0.5 * std::numbers::pi);
}

TEST_CASE(deep_view_holds_what_is_ahead) {
    DeepCamera camera{Vec3{1.0, 0.0, 0.0} * 6.4e6};
    camera.heading = 0.6;
    camera.pitch = -0.2;
    const View view = view_of(camera, 1.5, 1.0, 0.0);
    const DeepCamera::Frame f = camera.frame();
    const auto inside = [&](const Vec3& p) {
        for (const auto& s : view.sides) {
            if (s[0] * p.x + s[1] * p.y + s[2] * p.z + s[3] < 0.0) return false;
        }
        return true;
    };
    const double t = std::tan(0.5 * camera.fovy);
    CHECK(inside(camera.eye + f.ahead * 100.0));
    CHECK(inside(camera.eye + (f.ahead + f.right * (1.4 * t) + f.up * (0.9 * t)) * 100.0));
    CHECK(!inside(camera.eye + (f.ahead + f.right * (1.6 * t)) * 100.0));
    CHECK(!inside(camera.eye + (f.ahead - f.up * (1.1 * t)) * 100.0));
    CHECK(!inside(camera.eye - f.ahead * 100.0));
}

TEST_CASE(deep_world_stands_digs_and_keeps) {
    const TemporaryDirectory directory;
    const terrain::DeepTerrainParams params;
    DeepWorldOptions options;
    options.edits = directory.path;
    Vec3 dug;
    {
        DeepWorld world(params, options);
        const DeepCamera camera = world.stand(20.0, 10.0, 1.7);
        CHECK_NEAR(world.height_over_ground(camera.eye), 1.7, 1e-6);
        CHECK(!world.in_water(camera.eye));

        const Vec3 down = -camera.eye.normalized();
        const auto hit = world.cast(camera.eye, down, 10.0);
        CHECK(hit.has_value());
        if (!hit) return;
        CHECK((camera.eye - hit->point).length() < 3.5);
        CHECK(world.edits().contents(world.ball().cell_of(hit->cell)) != kAir);
        CHECK(!world.cast(camera.eye, camera.eye.normalized(), 10.0));  // the sky

        CHECK(world.fill(hit->point, 1.5, kAir) > 0);
        CHECK(world.fill(hit->point, 1.5, kAir) == 0);
        dug = hit->point;
        const auto deeper = world.cast(camera.eye, down, 10.0);
        CHECK(deeper && (camera.eye - deeper->point).length() > (camera.eye - hit->point).length() + 0.5);
        world.save();
    }
    DeepWorld again(params, options);
    const auto id = again.ball().locate(dug);
    CHECK(id && again.edits().contents(again.ball().cell_of(*id)) == kAir);
}

TEST_CASE(deep_world_slopes_towards_a_point) {
    // A triangle about the north pole, its corners a, b, c around it.
    std::array<Vec3, 3> corners;
    for (std::size_t k = 0; k < 3; ++k) {
        const double angle = 2.0 * std::numbers::pi * static_cast<double>(k) / 3.0;
        corners[k] = Vec3{0.01 * std::cos(angle), 0.01 * std::sin(angle), 1.0}.normalized();
    }
    const Vec3 pole{0.0, 0.0, 1.0};
    // Towards a corner, that one; away from it, the other two.
    CHECK(slope_towards(corners, corners[0] * 2.0 + pole, true) == CellShape::TopA);
    CHECK(slope_towards(corners, pole * 2.0 - (corners[1] - pole) * 100.0, true) == CellShape::TopCA);
    CHECK(slope_towards(corners, pole * 2.0 - (corners[2] - pole) * 100.0, false) == CellShape::BottomAB);
}

TEST_CASE(deep_world_slopes_a_cell) {
    const terrain::DeepTerrainParams params;
    DeepWorld world(params, DeepWorldOptions{});
    const DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    const Vec3 down = -camera.eye.normalized();
    const auto hit = world.cast(camera.eye, down, 10.0);
    CHECK(hit.has_value());
    if (!hit) return;
    // Air over the cell hit, rock in it, Normal.
    world.fill(hit->point - down * 2.0, 1.5, kAir);
    const DeepCellId cell = *world.ball().locate(hit->point + down * 0.6);
    const ChunkCell chunk_cell = world.ball().cell_of(cell);
    const auto rock = static_cast<std::uint8_t>(terrain::DeepMaterial::Rock);
    world.store().set(cell, rock);
    DeepCellId over = cell;
    ++over.shell;
    world.store().set(over, kAir);
    const SphericalTri t = world.ball().triangle(cell);
    const Vec3 towards = t.a * (camera.eye.length() + 30.0);
    CHECK(world.slope(cell, towards, true));
    CHECK(world.edits().shape(chunk_cell) == CellShape::TopA);
    // A ray down near the corner a goes through the air left over it.
    const double outer = world.ball().boundary(cell.shell + 1);
    const double inner = world.ball().boundary(cell.shell);
    const Vec3 near_a = (t.a * 0.8 + t.b * 0.1 + t.c * 0.1).normalized();
    const auto through = world.cast(near_a * (outer + 0.01), -near_a, 0.9 * (outer - inner));
    CHECK(!through || through->cell != cell || (through->point.length() < 0.5 * (outer + inner)));
    CHECK(world.contents(near_a * (inner + 0.8 * (outer - inner))) == kAir);
    // Again: whole. Air is not sloped.
    CHECK(world.slope(cell, towards, true));
    CHECK(world.edits().shape(chunk_cell) == CellShape::Normal);
    CHECK(world.slope(cell, towards, false) && world.edits().shape(chunk_cell) == CellShape::BottomA);
    world.store().set(cell, kAir);
    CHECK(!world.slope(cell, towards, true));
}

TEST_CASE(deep_world_turns_a_shape_to_the_eye) {
    // Corners a, b, c anticlockwise about the north pole, from +x.
    std::array<Vec3, 3> corners;
    for (std::size_t k = 0; k < 3; ++k) {
        const double angle = 2.0 * std::numbers::pi * static_cast<double>(k) / 3.0;
        corners[k] = Vec3{0.01 * std::cos(angle), 0.01 * std::sin(angle), 1.0}.normalized();
    }
    const Vec3 from_a{-1.0, 0.0, -0.5};  // the way the eye looks, a nearest
    const Vec3 from_b = -corners[1] + Vec3{0.0, 0.0, 1.0};
    for (int s = 0; s < kCellShapes; ++s) {
        CHECK(turned_shape(corners, static_cast<CellShape>(s), from_a) == static_cast<CellShape>(s));
    }
    CHECK(turned_shape(corners, CellShape::Normal, from_b) == CellShape::Normal);
    CHECK(turned_shape(corners, CellShape::TopA, from_b) == CellShape::TopB);
    CHECK(turned_shape(corners, CellShape::TopBC, from_b) == CellShape::TopCA);
    CHECK(turned_shape(corners, CellShape::BottomAB, from_b) == CellShape::BottomBC);
}

TEST_CASE(deep_world_puts_and_takes_a_cell) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const DeepCamera camera = world.stand(20.0, 10.0, 6.0);
    const Vec3 down = -camera.eye.normalized();
    const auto rock = static_cast<std::uint8_t>(terrain::DeepMaterial::Rock);
    const auto hit = world.cast(camera.eye, down, 12.0);
    CHECK(hit.has_value());
    if (!hit) return;
    // On the ground, sloped or not, in a cell that was air.
    const auto room = world.room_at(*hit);
    CHECK(room.has_value());
    if (!room) return;
    const ChunkCell cell = world.ball().cell_of(*room);
    CHECK(world.edits().contents(cell) == kAir);
    const Vec3 ahead = camera.frame().ahead;
    CHECK(world.put(*room, rock, CellShape::Normal, ahead));
    CHECK(!world.put(*room, rock, CellShape::Normal, ahead));
    CHECK(world.edits().contents(cell) == rock && world.edits().edit_count() == 1);
    const auto on_it = world.cast(camera.eye, down, 12.0);
    CHECK(on_it && on_it->cell == *room);

    // Against the open part of a sloped cell: in the one over it.
    CHECK(world.put(*room, rock, CellShape::TopAB, ahead));
    const double middle = 0.5 * (world.ball().boundary(room->shell) + world.ball().boundary(room->shell + 1));
    const DeepWorld::Hit in_slope{*room, -down * middle, -down * middle};
    const auto over = world.room_at(in_slope);
    CHECK(over && over->shell == room->shell + 1);
    if (!over) return;
    // Filled, that part is the cell over it: it is what a ray there takes away.
    CHECK(world.put(*over, rock, CellShape::Normal, ahead));
    const SphericalTri t = world.ball().triangle(*room);
    const unsigned low = collapsed_corners(world.edits().shape(cell));
    const Vec3 corner = (low & 1u) != 0 ? t.a : t.b;  // one of the two lowered
    const Vec3 inner = (corner * 0.9 + t.a * 0.03 + t.b * 0.03 + t.c * 0.04).normalized();
    const double thick = world.ball().shell_thickness();
    CHECK(world.part_at({*room, inner * (middle + 0.4 * thick), {}}).cell == *over);
    CHECK(world.part_at({*room, inner * (middle - 0.499 * thick), {}}).cell == *room);
    CHECK(world.put(*over, kAir, CellShape::Normal, ahead));

    // Something else on the slope, in the same cell: a ray meets it there, and
    // each is taken away on its own.
    const auto bark = static_cast<std::uint8_t>(terrain::DeepMaterial::Bark);
    const Vec3 half = (t.a * 0.33 + t.b * 0.33 + t.c * 0.34).normalized();
    const Vec3 above = half * (middle + 3.0 * thick);
    const auto on_slope = world.cast(above, -half, 5.0);
    CHECK(on_slope && on_slope->cell == *room);
    if (!on_slope) return;
    const auto slope = world.slope_at(*on_slope);
    CHECK(slope == room);
    const CellShape wedge = *rest(world.shape(*room));
    CHECK(world.put_on_slope(*room, bark, wedge));
    CHECK((world.edits().fill(cell).rest == bark && world.edits().contents(cell) == rock));
    CHECK(world.contents(half * (middle + 0.45 * thick)) == bark);
    CHECK(world.contents(half * (middle - 0.45 * thick)) == rock);
    const auto on_bark = world.cast(above, -half, 5.0);
    CHECK(on_bark && world.slope_at(*on_bark) == room);  // with both, the same
    if (!on_bark) return;
    const Vec3 beyond = (t.a + t.b - t.c).normalized();  // over a cell beside it
    CHECK(!world.slope_at({*room, on_bark->point, beyond * middle}));
    const DeepWorld::Part part = world.part_at(*on_bark);
    CHECK(part.cell == *room && part.rest && part.shape == *rest(world.shape(*room)));
    CHECK(world.dig(part));
    CHECK((world.edits().fill(cell) == CellFill{rock, dry_shape(world.shape(*room))}));
    CHECK(world.put_on_slope(*room, bark, wedge));
    CHECK(world.dig({*room, world.shape(*room)}));  // the rock: it stays, with nothing under it there
    CHECK((world.edits().fill(cell) == CellFill{bark, wedge, kAir}));

    // What is put stays as it is asked, and what it leaves of the cell holds
    // what was on that side.
    const auto sand = static_cast<std::uint8_t>(terrain::DeepMaterial::Sand);
    for (const CellShape was : {CellShape::TopAB, CellShape::BottomC}) {
        for (int s = 1; s < kCellShapes; ++s) {
            const auto shape = static_cast<CellShape>(s);
            const bool same_side = is_top_shape(shape) == is_top_shape(was);
            for (const std::uint8_t held : {kRestAsBeside, kAir, sand}) {
                world.put(*room, kAir, CellShape::Normal, ahead);
                CHECK(world.put(*room, rock, was, ahead));
                const CellShape turned = world.shape(*room);
                const std::array<terrain::CellEdit, 1> both{
                    {{.id = *room, .contents = rock, .shape = turned, .rest = held}}};
                world.store().set(both);
                const std::uint8_t kept = world.edits().fill(cell).rest;
                CHECK(kept == held);
                CHECK(world.put_on_slope(*room, bark, shape));
                CHECK((world.edits().fill(cell) ==
                       (same_side ? CellFill{bark, shape, kept} : CellFill{rock, *rest(shape), bark})));
            }
        }
    }
    // The water in a slope's rest stays with what takes its place.
    const std::array<terrain::CellEdit, 1> wet{{{.id = *room, .contents = rock, .shape = CellShape::WetTopAB}}};
    world.store().set(wet);
    CHECK(world.shape(*room) == CellShape::WetTopAB);
    CHECK(world.put_on_slope(*room, bark, CellShape::TopC));
    CHECK((world.edits().fill(cell) == CellFill{bark, CellShape::WetTopC}));

    world.put(*room, rock, CellShape::TopAB, ahead);
    CHECK(world.put_on_slope(*room, rock, CellShape::BottomA));  // of the same, a whole cell
    CHECK((world.edits().fill(cell) == CellFill{rock}));
    CHECK(!world.put_on_slope(*room, bark, CellShape::Normal));  // no slope
    world.put(*room, rock, CellShape::TopAB, ahead);
    CHECK(world.put_on_slope(*room, bark, CellShape::Normal));  // a whole one leaves nothing
    CHECK((world.edits().fill(cell) == CellFill{bark}));
    CHECK(world.put(*room, rock, CellShape::TopAB, ahead));

    // Against a wall, through the open part of the sloped cell beside it: in
    // that cell too.
    const std::vector<ChunkCell> beside = neighbour_cells(world.ball(), cell);
    CHECK(beside.size() >= 3);
    for (std::size_t e = 0; e < 3; ++e) {
        const DeepCellId wall = world.ball().first_cell(beside[e]);
        const SphericalTri w = world.ball().triangle(wall);
        const DeepWorld::Hit through{wall, (w.a + w.b + w.c).normalized() * middle, half * (middle + 0.45 * thick)};
        const CellFill was = world.edits().fill(beside[e]);
        world.put(wall, rock, CellShape::Normal, ahead);
        CHECK(world.slope_at(through) == room);
        world.put(*room, kAir, CellShape::Normal, ahead);
        CHECK(!world.slope_at(through) && world.room_at(through) == room);  // empty, as any
        CHECK(world.put(*room, rock, CellShape::TopAB, ahead));
        world.store().set(wall, was.contents, was.shape, was.rest);
    }
    // Under something, what a shape leaves of a cell stays as it was.
    CHECK(world.put(*over, sand, CellShape::Normal, ahead));
    for (const std::uint8_t was : {kAir, kWater}) {
        const std::array<terrain::CellEdit, 1> before{{{.id = *room, .contents = was}}};
        world.store().set(before);
        CHECK(world.put(*room, rock, CellShape::TopAB, ahead));
        CHECK(world.edits().fill(cell).rest == was);
    }
    CHECK(world.put(*over, kAir, CellShape::Normal, ahead));
    const std::array<terrain::CellEdit, 1> pool{{{.id = *room, .contents = kWater}}};
    world.store().set(pool);
    CHECK(world.put(*room, rock, CellShape::TopAB, ahead));
    CHECK(is_wet_shape(world.shape(*room)));
    world.put(*room, kAir, CellShape::Normal, ahead);
    CHECK(world.put(*room, rock, CellShape::TopAB, ahead));
    CHECK((world.edits().fill(cell) == CellFill{rock, dry_shape(world.shape(*room))}));

    // The body keeps its cell; another is free.
    DeepWalker walker;
    CHECK(walker.occupies(world, camera, *world.ball().locate(camera.eye)));
    CHECK(!walker.occupies(world, camera, *room));

    CHECK(world.put(*room, kAir, CellShape::Normal, ahead));
    CHECK(world.edits().edit_count() == 0);
}

TEST_CASE(deep_world_stands_anywhere_on_dry_land) {
    const terrain::DeepTerrainParams params;
    const DeepWorld world(params, DeepWorldOptions{});
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        const DeepCamera camera = world.stand_anywhere(seed, 1.7);
        CHECK_NEAR(world.height_over_ground(camera.eye), 1.7, 1e-6);
        CHECK(camera.eye.length() - world.terrain().sea_radius() > 1.7);  // over the sea
        CHECK(!world.in_water(camera.eye));
        CHECK(!world.in_water(camera.eye - camera.eye.normalized() * 1.2));  // nor at the feet
    }
    // Another seed, another place; the same, the same.
    CHECK((world.stand_anywhere(1).eye - world.stand_anywhere(2).eye).length() > 1.0);
    CHECK((world.stand_anywhere(3).eye - world.stand_anywhere(3).eye).length() == 0.0);
}

TEST_CASE(deep_world_picks_and_draws_the_nearest) {
    DeepWorldOptions options;
    options.pixels = 24.0;  // few chunks
    DeepWorld world(terrain::DeepTerrainParams{}, options);
    const DeepCamera camera = world.stand(20.0, 10.0, 50.0);
    world.update(camera, 1.5, 800.0);
    CHECK(!world.picked().empty());
    const ChunkBounds first = world.ball().bounds(world.picked().front());
    const ChunkBounds last = world.ball().bounds(world.picked().back());
    CHECK(chunk_distance(camera.eye, first) <= chunk_distance(camera.eye, last));
    world.store().wait_idle();
    world.update(camera, 1.5, 800.0);
    CHECK(world.drawn().size() == world.picked().size());

    // Turned around: new chunks are not ready, but those drawn before stand in.
    DeepCamera behind = camera;
    behind.turn(std::numbers::pi, 0.0);
    world.update(behind, 1.5, 800.0);
    CHECK(world.picked() != std::vector<ChunkKey>{});
    for (const ChunkKey& key : world.drawn()) CHECK(world.store().find_mesh(key) != nullptr);
}

TEST_CASE(deep_world_picks_again_with_other_pixels) {
    DeepWorldOptions options;
    options.pixels = 24.0;
    DeepWorld world(terrain::DeepTerrainParams{}, options);
    const DeepCamera camera = world.stand(20.0, 10.0, 50.0);
    world.update(camera, 1.5, 800.0);
    const std::size_t coarse = world.picked().size();
    // The camera stays: only the cells' size makes it pick again, finer.
    world.set_pixels(12.0);
    CHECK(world.options().pixels == 12.0);
    world.update(camera, 1.5, 800.0);
    CHECK(world.picked().size() > coarse);
}

TEST_CASE(deep_cache_folder_of_the_option) {
    CHECK(deep_cache_folder("off").empty());
    CHECK(deep_cache_folder("/tmp/here") == std::filesystem::path("/tmp/here"));
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    const std::string kept = xdg != nullptr ? xdg : "";
    setenv("XDG_CACHE_HOME", "/somewhere", 1);
    CHECK(deep_cache_folder("") == std::filesystem::path("/somewhere/sphorex"));
    unsetenv("XDG_CACHE_HOME");
    if (const char* home = std::getenv("HOME")) {
        CHECK(deep_cache_folder("") == std::filesystem::path(home) / ".cache" / "sphorex");
    }
    if (xdg != nullptr) setenv("XDG_CACHE_HOME", kept.c_str(), 1);
}

TEST_CASE(deep_world_turns_onto_its_backdrop) {
    DeepWorldOptions options;
    options.pixels = 24.0;  // few chunks
    DeepWorld world(terrain::DeepTerrainParams{}, options);
    DeepCamera camera = world.stand(20.0, 10.0, 50.0);
    world.update(camera, 1.5, 800.0);
    CHECK(!world.backdrop().empty());
    world.store().wait_idle();  // the view and the backdrop all around
    world.update(camera, 1.5, 800.0);
    // Turned around, before any new chunk is made: the backdrop stands in,
    // over every chunk picked that has one over it.
    camera.turn(std::numbers::pi, 0.0);
    world.update(camera, 1.5, 800.0, [&](const ChunkKey& key) {
        return std::ranges::find(world.backdrop(), key) != world.backdrop().end() &&
               world.store().find_mesh(key) != nullptr;
    });
    const std::unordered_set<ChunkKey> drawn(world.drawn().begin(), world.drawn().end());
    std::size_t covered = 0;
    for (ChunkKey key : world.picked()) {
        bool over = drawn.contains(key);
        while (!over && key.level < kMaxChunkLevel) {
            key = world.ball().parent_chunk(key);
            over = drawn.contains(key);
        }
        covered += over ? 1u : 0u;
    }
    CHECK(!world.drawn().empty() && covered * 10 >= world.picked().size() * 9);
}

TEST_CASE(deep_world_casts_the_same_shadows_however_the_eye_turns) {
    DeepWorldOptions options;
    options.pixels = 24.0;  // few chunks
    DeepWorld world(terrain::DeepTerrainParams{}, options);
    DeepCamera camera = world.stand(20.0, 10.0, 5.0);
    // What casts within some way of the eye, but for what is drawn finer or
    // coarser (the levels keep a little of what they were).
    const auto near_casting = [&] {
        world.update(camera, 1.5, 800.0, {}, true);
        world.store().wait_idle();
        world.update(camera, 1.5, 800.0);
        CHECK(world.casting_all());
        std::unordered_set<ChunkKey> out;
        const std::unordered_set<ChunkKey> casting(world.casting().begin(), world.casting().end());
        CHECK(casting.size() == world.casting().size());  // each once
        for (const ChunkKey& key : world.casters()) {
            if (casting.contains(key)) out.insert(key);
        }
        return out;
    };
    const auto before = near_casting();
    const std::unordered_set<ChunkKey> drawn(world.drawn().begin(), world.drawn().end());
    std::size_t beside = 0;  // not drawn
    for (const ChunkKey& key : before) beside += drawn.contains(key) ? 0u : 1u;
    CHECK(beside > 0);
    camera.turn(std::numbers::pi, 0.0);
    const auto after = near_casting();
    std::size_t same = 0;
    for (const ChunkKey& key : before) same += after.contains(key) ? 1u : 0u;
    CHECK(same * 10 >= before.size() * 9);
}

TEST_CASE(deep_world_draws_coarser_or_finer_chunks_where_some_are_not_ready) {
    const DeepBall ball({.radius = 6.371e6, .depth = 45});
    const ChunkKey parent = ball.chunk_of(*ball.locate(Vec3{0.3, 0.5, 0.8}.normalized() * 6.3e6), 4);
    const std::vector<ChunkKey> children = ball.child_chunks(parent);
    CHECK(children.size() >= 2);
    if (children.size() < 2) return;
    const ChunkKey far = ball.chunk_of(*ball.locate(Vec3{-0.6, 0.2, -0.7}.normalized() * 6.3e6), 4);
    const auto ready_but = [](std::vector<ChunkKey> not_ready) {
        return DeepWorld::Ready([not_ready](const ChunkKey& key) {
            return std::find(not_ready.begin(), not_ready.end(), key) == not_ready.end();
        });
    };
    const std::unordered_set<ChunkKey> no_backdrop;
    std::vector<ChunkKey> rest(children.begin() + 1, children.end());

    // All ready: those picked, in their order.
    CHECK(chunks_to_draw(ball, children, {}, no_backdrop, ready_but({})) == children);
    // A child not ready: its parent stands in, if drawn before or of the
    // backdrop, and ready; the chunks drawn before elsewhere go.
    std::vector<ChunkKey> with_parent = rest;
    with_parent.push_back(parent);
    const std::vector<ChunkKey> before{parent, far};
    CHECK(chunks_to_draw(ball, children, before, no_backdrop, ready_but({children[0]})) == with_parent);
    CHECK(chunks_to_draw(ball, children, {}, {parent}, ready_but({children[0]})) == with_parent);
    CHECK(chunks_to_draw(ball, children, {}, no_backdrop, ready_but({children[0]})) == rest);
    CHECK(chunks_to_draw(ball, children, before, no_backdrop, ready_but({children[0], parent})) == rest);
    // The parent picked and not ready: the children drawn before stand in
    // (in the order of their keys), but those not ready.
    std::vector<ChunkKey> sorted = rest;
    std::sort(sorted.begin(), sorted.end());
    CHECK(chunks_to_draw(ball, std::vector{parent}, children, no_backdrop, ready_but({parent, children[0]})) ==
          sorted);
    // Two levels apart: the grandchildren drawn before stand in for their
    // grandparent, and a coarser chunk drawn before elsewhere, over all that
    // is missing, goes.
    const ChunkKey grandparent = ball.parent_chunk(parent);
    std::vector<ChunkKey> grandchildren = ball.child_chunks(children[1]);
    std::sort(grandchildren.begin(), grandchildren.end());
    std::vector<ChunkKey> drawn_before = grandchildren;
    drawn_before.push_back(ball.parent_chunk(ball.parent_chunk(far)));
    CHECK(chunks_to_draw(ball, std::vector{grandparent}, drawn_before, no_backdrop, ready_but({grandparent})) ==
          grandchildren);
}

TEST_CASE(deep_world_cuts_what_stands_in_to_where_chunks_are_missing) {
    const DeepBall ball({.radius = 6.371e6, .depth = 45});
    const ChunkKey over = ball.chunk_of(*ball.locate(Vec3{0.3, 0.5, 0.8}.normalized() * 6.3e6), 6);
    // Two levels finer, one layer of them: 16 triangles.
    const auto layer_under = [&](const ChunkKey& key) {
        std::vector<ChunkKey> out;
        for (const ChunkKey& child : ball.child_chunks(key)) {
            if (child.group == 2 * key.group) out.push_back(child);
        }
        return out;
    };
    const std::vector<ChunkKey> children = layer_under(over);
    CHECK(children.size() == 4);
    if (children.size() != 4) return;
    std::vector<ChunkKey> picked;
    for (const ChunkKey& child : children) std::ranges::copy(layer_under(child), std::back_inserter(picked));
    const auto column = [](ChunkKey key) {
        key.group = 0;
        return key;
    };
    const auto drawn_but = [&](std::size_t first, std::size_t last) {
        std::vector<ChunkKey> out(picked.begin(), picked.begin() + static_cast<std::ptrdiff_t>(first));
        out.insert(out.end(), picked.begin() + static_cast<std::ptrdiff_t>(last), picked.end());
        out.push_back(over);
        return out;
    };
    using Parts = std::vector<ChunkPart>;

    // One missing: only over its triangle. The four of a child: over its.
    std::vector<ChunkKey> drawn = drawn_but(5, 6);
    std::vector<ChunkKey> kept = drawn;
    CHECK((cut_stand_ins(ball, picked, picked.size(), drawn) == Parts{{over, column(picked[5]), false}}));
    CHECK(drawn == kept);
    drawn = drawn_but(4, 8);
    CHECK((cut_stand_ins(ball, picked, picked.size(), drawn) == Parts{{over, column(children[1]), false}}));
    // All missing: whole.
    drawn = {over};
    CHECK(cut_stand_ins(ball, picked, picked.size(), drawn).empty() && drawn == std::vector{over});
    // Nothing missing: as it was.
    drawn = picked;
    CHECK(cut_stand_ins(ball, picked, picked.size(), drawn).empty() && drawn == picked);
    // Missing, but not of those seen: nothing stands in for it.
    drawn = drawn_but(15, 16);
    CHECK(cut_stand_ins(ball, picked, 15, drawn).empty());
    CHECK(drawn == std::vector<ChunkKey>(picked.begin(), picked.end() - 1));

    // One missing under another drawn: its layer.
    ChunkKey above = picked[5];
    ++above.group;
    std::vector<ChunkKey> two = picked;
    two.push_back(above);
    drawn = drawn_but(5, 6);
    drawn.push_back(above);
    CHECK((cut_stand_ins(ball, two, two.size(), drawn) == Parts{{over, picked[5], true}}));

    // A coarser one picked and missing, the finer ones drawn before in its
    // place: what is over them is not drawn...
    drawn.assign(picked.begin(), picked.begin() + 4);
    drawn.push_back(over);
    const std::vector<ChunkKey> coarser{children[0]};
    CHECK(cut_stand_ins(ball, coarser, 1, drawn).empty());
    CHECK(drawn == std::vector<ChunkKey>(picked.begin(), picked.begin() + 4));
    // ...but where they leave a gap.
    drawn.assign(picked.begin(), picked.begin() + 3);
    drawn.push_back(over);
    const Parts gap = cut_stand_ins(ball, coarser, 1, drawn);
    CHECK((gap == Parts{{over, column(picked[3]), false}}));
    CHECK(parts_of(gap, over).size() == 1 && parts_of(gap, children[0]).empty());
}

TEST_CASE(deep_world_picks_in_the_background) {
    DeepWorldOptions options;
    options.pixels = 24.0;
    options.pick_in_background = true;
    DeepWorld world(terrain::DeepTerrainParams{}, options);
    DeepCamera camera = world.stand(20.0, 10.0, 50.0);
    world.update(camera, 1.5, 800.0);  // the first picks, waited for
    CHECK(!world.picked().empty());
    const std::vector<ChunkKey> before = world.picked();
    camera.turn(std::numbers::pi, 0.0);
    // Taken once made, at a later update.
    for (int i = 0; i < 2000 && world.picked() == before; ++i) {
        world.update(camera, 1.5, 800.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(world.picked() != before);
    // Those in the window first, then the rest of those seen, then the buried.
    CHECK(world.in_window() <= world.seen() && world.seen() <= world.picked().size());
    CHECK(world.in_window() > 0);
    // Forced: waited for.
    camera.turn(-std::numbers::pi, 0.0);
    world.update(camera, 1.5, 800.0, {}, true);
    CHECK(world.picked() == before);
}

TEST_CASE(deep_world_lets_the_sea_into_what_is_dug) {
    DeepWorldOptions options;
    options.threads = 2;
    DeepWorld world(terrain::DeepTerrainParams{}, options);
    const terrain::DeepTerrain& ground = world.terrain();
    // Where the ground comes out of the sea.
    Vec3 dry = world.stand(20.0, 10.0, 2.0).eye.normalized(), wet = dry;
    std::mt19937_64 rng(3);
    std::normal_distribution<double> any;
    while (ground.elevation(wet, 0) > -20.0) wet = Vec3{any(rng), any(rng), any(rng)}.normalized();
    for (int k = 0; k < 60; ++k) {
        const Vec3 middle = (dry + wet).normalized();
        (world.in_water(middle * (ground.sea_radius() - 0.6)) ? wet : dry) = middle;
    }
    const Vec3 shore = dry * ground.sea_radius();
    CHECK(world.still() && !world.flow(1.0));
    CHECK(world.fill(shore, 2.5, kAir) > 0);
    CHECK(!world.still());
    CHECK(!world.flow(0.0));
    int steps = 0;
    while (!world.still() && steps < 10'000) {
        world.flow(1.0 / 60.0);
        ++steps;
    }
    CHECK(world.still() && steps > 3);
    const Vec3 under = shore - dry * 1.3;
    CHECK(world.in_water(under));
    // Through the sea's water a ray digs the floor; it is met by the others.
    const Vec3 eye = shore + dry * 2.0;
    const auto met = world.cast(eye, dry * -1.0, 12.0);
    const auto digs = world.cast_to_dig(eye, dry * -1.0, 12.0);
    CHECK(met && world.contents(met->point) == kWater);
    CHECK(digs && world.solid(digs->point));
}
