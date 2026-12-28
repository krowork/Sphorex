// Tests of how the eye moves over a deep planet (no window or GPU required).
#include "scene/calendar.hpp"
#include "scene/deep_controls.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kFrame = 1.0 / 60.0;

DeepInput walk_switch() {
    DeepInput input;
    input.switch_walking = true;
    return input;
}

/// Steps for some seconds with the same input.
void hold(DeepWalker& walker, const DeepWorld& world, DeepCamera& camera, const DeepInput& input, double seconds) {
    for (double t = 0.0; t < seconds; t += kFrame) walker.step(world, camera, input, kFrame);
}

/// A terrain of hills only: where the walker's tests stand are mountains,
/// steeper than it climbs.
terrain::DeepTerrainParams hills() {
    terrain::DeepTerrainParams params;
    params.mountains.amplitude = 1.0;
    params.mountains.ridges = 0.0;
    params.mountains.gain = params.detail_gain;
    params.mountains.fine_gain = params.detail_gain;
    return params;
}

}  // namespace

TEST_CASE(deep_walker_flies_without_gravity) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 10.0);
    DeepWalker walker;
    CHECK(!walker.walking());
    const Vec3 start = camera.eye;
    hold(walker, world, camera, DeepInput{}, 1.0);
    CHECK(camera.eye == start);
    DeepInput up;
    up.up = 1.0;
    hold(walker, world, camera, up, 1.0);
    CHECK_NEAR(camera.eye.length() - start.length(), walker.speed(), 0.2);
    // The wheel: faster by a notch, within its bounds.
    DeepInput wheel;
    wheel.wheel = 1.0;
    walker.step(world, camera, wheel, kFrame);
    CHECK_NEAR(walker.speed(), 6.0 * 1.25, 1e-12);
    wheel.wheel = -100.0;
    walker.step(world, camera, wheel, kFrame);
    CHECK(walker.speed() == 0.5);
}

TEST_CASE(deep_world_stands_over_a_lake_not_on_its_bed) {
    // A deep lake where the eye is put on dry land without it.
    const DeepWorld dry(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const Vec3 place = dry.stand(20.0, 10.0, 10.0).eye.normalized();
    CHECK(!dry.covered_by_water(place));
    CHECK(dry.surface_elevation(place) == dry.terrain().elevation(place, 0));
    const double level = dry.terrain().elevation(place, 0) + 300.0;
    const CellId cell = locate_surface(place, 9);
    terrain::LakeArea lake{9, {surface_index(cell)}, level};
    for (const CellId n : edge_neighbors(cell)) lake.cells.push_back(surface_index(n));
    std::ranges::sort(lake.cells);
    const DeepWorld wet(terrain::DeepTerrainParams{}, DeepWorldOptions{},
                        std::make_shared<const terrain::DeepWaters>(std::vector<terrain::RiverStretch>{},
                                                                    std::vector{lake}, dry.terrain().sea_radius()));
    CHECK(wet.covered_by_water(place));
    CHECK_NEAR(wet.surface_elevation(place), level, 1e-9);
    const DeepCamera camera = wet.stand(20.0, 10.0, 10.0);
    CHECK_NEAR(camera.eye.length(), wet.terrain().sea_radius() + level + 10.0, 1e-3);
    CHECK(!wet.in_water(camera.eye));
}

TEST_CASE(deep_walker_falls_to_the_ground_and_stands) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 6.0);
    DeepWalker walker;
    walker.step(world, camera, walk_switch(), kFrame);
    CHECK(walker.walking());
    hold(walker, world, camera, DeepInput{}, 0.3);
    CHECK(walker.fall() < 0.0);  // falling
    hold(walker, world, camera, DeepInput{}, 3.0);
    const double height = world.height_over_ground(camera.eye);
    CHECK(height > DeepWalker::kEyeHeight - 1.0 && height < DeepWalker::kEyeHeight + 1.0);
    CHECK(walker.fall() == 0.0);
    const Vec3 stood = camera.eye;
    hold(walker, world, camera, DeepInput{}, 1.0);
    CHECK(camera.eye == stood);
    // Flying again, it does not fall.
    walker.step(world, camera, walk_switch(), kFrame);
    DeepInput up;
    up.up = 1.0;
    hold(walker, world, camera, up, 1.0);
    CHECK(!walker.walking() && world.height_over_ground(camera.eye) > height + 4.0);
}

TEST_CASE(deep_walker_jumps_only_from_the_ground) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    // Wherever the feet stand in their cell: near its top, or deep in it,
    // where they are still in it some frames after the jump.
    for (const double latitude : {20.0, 21.0, 35.0, -10.0}) {
        DeepCamera camera = world.stand(latitude, 10.0, 6.0);
        DeepWalker walker;
        walker.step(world, camera, walk_switch(), kFrame);
        DeepInput jump;
        jump.jump = true;
        // In the air, a jump does nothing: it falls on.
        walker.step(world, camera, jump, kFrame);
        walker.step(world, camera, jump, kFrame);
        CHECK(walker.fall() < 0.0);
        hold(walker, world, camera, DeepInput{}, 3.0);
        const double stood = world.height_over_ground(camera.eye);
        walker.step(world, camera, jump, kFrame);
        CHECK(walker.fall() > 0.0);
        hold(walker, world, camera, DeepInput{}, 0.3);
        CHECK(walker.fall() > 0.0);
        // Some 1.3 m at the top, at 5 m/s.
        CHECK(world.height_over_ground(camera.eye) > stood + 0.9);
        hold(walker, world, camera, DeepInput{}, 3.0);
        CHECK_NEAR(world.height_over_ground(camera.eye), stood, 1.0);
        CHECK(walker.fall() == 0.0);
    }
}

TEST_CASE(deep_walker_never_goes_into_rock) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 6.0);
    DeepWalker walker;
    // Flying straight down, fast, into the ground: it stops short of it.
    DeepInput down;
    down.up = -1.0;
    down.fast = true;
    for (int f = 0; f < 300; ++f) {
        walker.step(world, camera, down, kFrame);
        CHECK(!world.solid(camera.eye));
    }
    CHECK(world.height_over_ground(camera.eye) < 1.0);
    // A wall of rock ahead stops it, walking: wide enough that, sliding
    // along it (the slopes of the ground may turn it aside), it does not get
    // round it.
    hold(walker, world, camera, DeepInput{.up = 1.0}, 0.5);
    walker.step(world, camera, walk_switch(), kFrame);
    hold(walker, world, camera, DeepInput{}, 3.0);
    const Vec3 ahead = camera.frame().ahead;
    const Vec3 right = camera.frame().right;
    for (const double across : {-6.0, -3.0, 0.0, 3.0, 6.0}) {
        const Vec3 at = camera.eye + ahead * 3.0 + right * across;
        world.fill(at, 1.6, static_cast<std::uint8_t>(terrain::DeepMaterial::Rock));
        world.fill(at - camera.eye.normalized() * 1.2, 1.6, static_cast<std::uint8_t>(terrain::DeepMaterial::Rock));
    }
    const Vec3 start = camera.eye;
    DeepInput forward;
    forward.forward = 1.0;
    for (int f = 0; f < 120; ++f) {
        walker.step(world, camera, forward, kFrame);
        CHECK(!world.solid(camera.eye));
    }
    // It may slide along the wall, down the slope of a mountain, but neither
    // through it nor past its ends.
    const Vec3 moved = camera.eye - start;
    CHECK(dot(moved, ahead) < 2.0);
    CHECK(std::abs(dot(moved, right)) < 6.0);
}

TEST_CASE(deep_world_tells_solid_from_air_and_water) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    const Vec3 down = -camera.eye.normalized();
    CHECK(!world.solid(camera.eye));
    CHECK(world.solid(camera.eye + down * 4.0));
    world.fill(camera.eye + down * 4.0, 1.0, static_cast<std::uint8_t>(terrain::DeepMaterial::Water));
    CHECK(!world.solid(camera.eye + down * 4.0) && world.in_water(camera.eye + down * 4.0));
    CHECK(!world.solid(camera.eye * 2.0));  // out of the ball
}

TEST_CASE(deep_world_is_solid_under_a_cells_slope_only) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const DeepBall& ball = world.ball();
    const DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    // The chunk under the eye, and in it cells with a corner of their top
    // lowered: over the slope, at the middle of the triangle (two thirds of
    // the way up), what is over the cell; under it, what the cell holds.
    const ChunkKey key = ball.chunk_of(*ball.locate(camera.eye - camera.eye.normalized() * 4.0));
    const ChunkGeometry g = ball.geometry(key);
    const ChunkCells cells = world.terrain().generate(g);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    std::size_t tried = 0;
    for (std::uint32_t i = 0; i < g.cell_count() && tried < 20; ++i) {
        const CellShape shape = cells.shape_at(i);
        if (shape != CellShape::TopA && shape != CellShape::TopB && shape != CellShape::TopC) continue;
        const std::uint32_t l = i / columns;
        if (l + 1 >= g.layers()) continue;
        ++tried;
        const SphericalTri& t = g.columns[i % columns];
        const Vec3 middle = (t.a + t.b + t.c).normalized();
        const auto at = [&](double h) { return middle * (g.radii[l] + h * (g.radii[l + 1] - g.radii[l])); };
        CHECK(world.contents(at(0.55)) == cells.at(i));
        CHECK(world.contents(at(0.78)) == cells.at(i + columns));
    }
    CHECK(tried > 0);
}

TEST_CASE(deep_time_at_an_hour_is_the_next_with_it) {
    const star::StarSystem star{star::StarSystemParams{}};
    const Vec3 place{0.3, -0.8, 0.5};
    for (const double from : {0.0, 12.37, 200.9}) {
        for (const double hour : {0.5, 10.0, 23.75}) {
            const double t = time_at_hour(star, from, place, hour);
            CHECK(t >= from - 1e-9 && t < from + star.solar_day_hours() / 24.0 + 1e-3);
            const std::optional<double> at = calendar_date(star, t, place).hour;
            CHECK(at.has_value());
            const double off = std::abs(*at - hour);
            CHECK(std::min(off, 24.0 - off) < 1e-3);  // hours
        }
    }
    // Where the star stands still, the time stays.
    star::StarSystemParams locked;
    locked.random = false;
    locked.sidereal_day_hours = star::StarSystem(locked).year_days() * 24.0;
    CHECK(time_at_hour(star::StarSystem(locked), 3.5, place, 10.0) == 3.5);
}

TEST_CASE(deep_walker_walks_up_and_down_hills) {
    DeepWorld world(hills(), DeepWorldOptions{});
    // Some 12 m up, and as much down, over 120 m of hills.
    for (const double heading_deg : {45.0, 90.0, 225.0, 270.0}) {
        DeepCamera camera = world.stand(45.0, 10.0, 1.7);
        camera.heading = heading_deg * std::numbers::pi / 180.0;
        DeepWalker walker;
        walker.step(world, camera, walk_switch(), kFrame);
        hold(walker, world, camera, DeepInput{}, 2.0);
        const Vec3 start = camera.eye;
        DeepInput ahead;
        ahead.forward = 1.0;
        int stopped = 0;
        for (int f = 0; f < 20 * 60; ++f) {
            const Vec3 before = camera.eye;
            walker.step(world, camera, ahead, kFrame);
            if (camera.eye == before) ++stopped;
            const double height = world.height_over_ground(camera.eye);
            CHECK(height > 0.5 && height < 3.5);
        }
        CHECK((camera.eye - start).length() > 100.0);
        CHECK(stopped < 30);
        CHECK(std::abs(camera.eye.length() - start.length()) > 8.0);
    }
}

TEST_CASE(deep_walker_keeps_its_height_on_level_ground) {
    // A level floor of rock ahead: the eye neither rises nor sinks over it,
    // or what is on the ground would tremble as it walks.
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const DeepBall& ball = world.ball();
    DeepCamera camera = world.stand(20.0, 10.0, 30.0);
    const Vec3 up = camera.eye.normalized();
    const Vec3 looks = camera.frame().ahead;
    const Vec3 level = (looks - up * dot(looks, up)).normalized();
    const Vec3 side = cross(level, up).normalized();
    const double floor = ball.boundary(ball.locate(camera.eye - up * 5.0)->shell);
    const Vec3 middle = up * floor;
    for (double d = -2.0; d <= 11.0; d += 0.2) {
        for (double s = -1.5; s <= 1.5; s += 0.2) {
            const auto id = ball.locate(middle + level * d + side * s - up * 0.4);
            if (id) world.store().set(*id, static_cast<std::uint8_t>(terrain::DeepMaterial::Rock), CellShape::Normal);
        }
    }
    camera.eye = up * (floor + DeepWalker::kEyeHeight + 0.2);
    DeepWalker walker;
    walker.step(world, camera, walk_switch(), kFrame);
    hold(walker, world, camera, DeepInput{}, 1.0);
    DeepInput ahead;
    ahead.forward = 1.0;
    walker.step(world, camera, ahead, kFrame);
    const Vec3 start = camera.eye;
    double lowest = start.length(), highest = lowest;
    for (int f = 0; f < 80; ++f) {
        walker.step(world, camera, ahead, kFrame);
        CHECK(walker.fall() == 0.0);
        lowest = std::min(lowest, camera.eye.length());
        highest = std::max(highest, camera.eye.length());
    }
    CHECK((camera.eye - start).length() > 7.0);
    std::printf("    the eye rises and sinks %.3f mm\n", 1000.0 * (highest - lowest));
    CHECK(highest - lowest < 1e-4);
    CHECK_NEAR(lowest, floor + DeepWalker::kEyeHeight, 0.01);
}

TEST_CASE(deep_walker_follows_a_ramp_up_and_down) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const DeepBall& ball = world.ball();
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    DeepWalker walker;
    walker.step(world, camera, walk_switch(), kFrame);
    hold(walker, world, camera, DeepInput{}, 2.0);
    const Vec3 up = camera.eye.normalized();
    const DeepCamera::Frame f = camera.frame();
    const Vec3 level = (f.ahead - up * dot(f.ahead, up)).normalized();
    const Vec3 side = cross(level, up).normalized();
    const Vec3 start = camera.eye;
    const Vec3 feet = start - up * DeepWalker::kEyeHeight;
    // A ramp 4.6 m wide ahead, of rock: from 2 m on, up 0.6 m a metre for
    // 14 m, then level for 2 m. Its cells are shaped as the terrain's,
    // from its height at their corners.
    constexpr double kSlope = 0.6;
    const auto height = [&](const Vec3& corner) {
        const Vec3 at = corner * feet.length() - feet;
        if (std::abs(dot(at, side)) > 2.3) return -10.0;
        return std::clamp(dot(at, level) - 2.0, 0.0, 14.0) * kSlope;
    };
    std::set<DeepCellId> cells;
    for (double d = -1.0; d <= 18.5; d += 0.2) {
        for (double s = -2.5; s <= 2.5; s += 0.2) {
            for (double z = -1.5; z <= 10.0; z += 0.2) {
                if (const auto id = ball.locate(feet + level * d + side * s + up * z)) cells.insert(*id);
            }
        }
    }
    constexpr auto kRock = static_cast<std::uint8_t>(terrain::DeepMaterial::Rock);
    constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
    std::size_t sloped = 0;
    for (const DeepCellId& id : cells) {
        const SphericalTri t = ball.triangle(id);
        const double middle = 0.5 * (ball.boundary(id.shell) + ball.boundary(id.shell + 1)) - feet.length();
        unsigned low = 0;
        for (unsigned k = 0; k < 3; ++k) {
            if (height(std::array<Vec3, 3>{t.a, t.b, t.c}[k]) <= middle) low |= 1u << k;
        }
        const std::optional<CellShape> shape = top_shape(low);
        world.store().set(id, shape ? kRock : kAir, shape.value_or(CellShape::Normal));
        if (shape && shape != CellShape::Normal) ++sloped;
    }
    CHECK(sloped > 100);
    // Up it and down again, on the ground all the way: never falling, nor
    // lifted a step at once.
    for (const double way : {1.0, -1.0}) {
        DeepCamera c{way > 0.0 ? start : start + level * 17.0 + up * 14.0 * kSlope};
        c.heading = camera.heading;
        DeepWalker w;
        w.step(world, c, walk_switch(), kFrame);
        hold(w, world, c, DeepInput{}, 1.0);
        DeepInput walk;
        walk.forward = way;
        double before = dot(c.eye - start, up);
        double highest = before;
        std::size_t on_it = 0;
        for (int i = 0; i < 6 * 60; ++i) {
            w.step(world, c, walk, kFrame);
            const double along = dot(c.eye - start, level);
            const double h = dot(c.eye - start, up);
            if (along > 2.5 && along < 15.5) {
                ++on_it;
                CHECK(w.fall() == 0.0);
                CHECK(std::abs(h - before) < 0.2);
            }
            highest = std::max(highest, h);
            before = h;
        }
        CHECK(on_it > 50);
        CHECK(highest > 14.0 * kSlope - 0.5);
        CHECK(way > 0.0 ? dot(c.eye - start, level) > 18.0 : dot(c.eye - start, level) < 0.0);
    }
}

TEST_CASE(deep_walker_slides_along_a_wall) {
    DeepWorld world(hills(), DeepWorldOptions{});
    for (const bool walking : {false, true}) {
        DeepCamera camera = world.stand(20.0, 10.0, 1.7);
        DeepWalker walker;
        if (walking) walker.step(world, camera, walk_switch(), kFrame);
        hold(walker, world, camera, DeepInput{}, 2.0);
        // A wall too high to climb, 4 m ahead, at 45° to the way the eye goes.
        const DeepCamera::Frame f = camera.frame();
        const Vec3 up = camera.eye.normalized();
        const Vec3 level = (f.ahead - up * dot(f.ahead, up)).normalized();
        const Vec3 side = cross(level, up).normalized();
        const Vec3 along = (level + side).normalized();
        constexpr auto kRock = static_cast<std::uint8_t>(terrain::DeepMaterial::Rock);
        for (double t = -20.0; t <= 20.0; t += 1.0) {
            for (const double over : {-1.5, 0.0, 1.5}) {
                world.fill(camera.eye + level * 4.0 + along * t + up * over, 1.2, kRock);
            }
        }
        const Vec3 start = camera.eye;
        DeepInput ahead;
        ahead.forward = 1.0;
        for (int i = 0; i < 4 * 60; ++i) {
            walker.step(world, camera, ahead, kFrame);
            CHECK(!world.solid(camera.eye));
        }
        // Blocked straight on, it went along the wall: away from it, not
        // through it.
        const Vec3 moved = camera.eye - start;
        CHECK(dot(moved, along) > 10.0);
        CHECK(dot(moved, (level - side).normalized()) < 3.5);
    }
}

TEST_CASE(deep_walker_falls_onto_a_thin_floor) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    const Vec3 up = camera.eye.normalized();
    // A floor of rock a cell or two thick, 150 m over the ground, and the
    // eye 200 m over it, falling in slow frames (0.1 s): some 4 m each by
    // the end, more than the floor's thickness.
    const Vec3 floor = camera.eye + up * 150.0;
    world.fill(floor, 1.0, static_cast<std::uint8_t>(terrain::DeepMaterial::Rock));
    camera.eye = floor + up * 200.0;
    DeepWalker walker;
    walker.step(world, camera, walk_switch(), 0.1);
    for (int i = 0; i < 100; ++i) walker.step(world, camera, DeepInput{}, 0.1);
    const double over_floor = dot(camera.eye - floor, up);
    CHECK(over_floor > 1.0 && over_floor < 3.5);
    CHECK(walker.fall() == 0.0);
}

TEST_CASE(deep_orbit_looks_at_the_centre_from_afar) {
    constexpr double kSea = 6.371e6;
    constexpr double kLeast = 40'000.0;
    DeepCamera camera;
    camera.eye = Vec3{0.3, -0.5, 0.8}.normalized() * (kSea + 2.0);
    camera.heading = 2.0;
    camera.pitch = -0.1;
    DeepOrbit orbit;
    orbit.start(camera, kSea, kLeast);
    // It starts where the eye was, looking as it did, and flies up slowly,
    // turning to look straight down.
    CHECK(orbit.flying());
    CHECK_NEAR(orbit.height(), 2.0, 1e-6);
    CHECK_NEAR(orbit.height_asked(), DeepOrbit::kStartRadii * kSea, 1e-6);
    const Vec3 under = camera.eye.normalized();
    orbit.step(camera, DeepInput{}, kFrame);
    CHECK_NEAR(camera.heading, 2.0, 1e-6);
    CHECK_NEAR(camera.pitch, -0.1, 1e-6);
    for (double t = kFrame; t < 0.25 * DeepOrbit::kRiseS; t += kFrame) orbit.step(camera, DeepInput{}, kFrame);
    CHECK(orbit.height() < 0.01 * DeepOrbit::kStartRadii * kSea);
    for (double t = 0.0; t < 0.75 * DeepOrbit::kRiseS + 0.1; t += kFrame) orbit.step(camera, DeepInput{}, kFrame);
    CHECK(!orbit.flying() && !orbit.landed());
    CHECK_NEAR(orbit.height(), DeepOrbit::kStartRadii * kSea, 1.0);
    for (int i = 0; i < 60; ++i) orbit.step(camera, DeepInput{}, kFrame);
    CHECK_NEAR(orbit.height(), DeepOrbit::kStartRadii * kSea, 1.0);
    CHECK_NEAR(camera.eye.length(), kSea + orbit.height(), 1e-3);
    CHECK_NEAR(dot(camera.eye.normalized(), under), 1.0, 1e-12);
    // Straight down, at the centre, with the north up on the screen.
    const DeepCamera::Frame f = camera.frame();
    CHECK_NEAR(dot(f.ahead, -camera.eye.normalized()), 1.0, 1e-12);
    CHECK_NEAR(dot(f.right, f.ahead), 0.0, 1e-12);
    CHECK_NEAR(f.right.length(), 1.0, 1e-12);
    CHECK(f.up.z > 0.0);
    CHECK(f.right.x * camera.eye.y - f.right.y * camera.eye.x < 0.0);  // east: round +z

    // The mouse drags the planet: to the right, the eye goes west; down, north.
    const double lon = orbit.longitude(), lat = orbit.latitude();
    DeepInput drag;
    drag.look_x = 50.0;
    drag.look_y = 20.0;
    orbit.step(camera, drag, kFrame);
    for (int i = 0; i < 120; ++i) orbit.step(camera, DeepInput{}, kFrame);
    CHECK(std::remainder(orbit.longitude() - lon, 2.0 * std::numbers::pi) < -0.05);
    CHECK(orbit.latitude() > lat + 0.03);
    // W goes north, D east.
    DeepInput keys;
    keys.forward = -1.0;
    keys.right = 1.0;
    const double lon2 = orbit.longitude(), lat2 = orbit.latitude();
    for (int i = 0; i < 60; ++i) orbit.step(camera, keys, kFrame);
    for (int i = 0; i < 120; ++i) orbit.step(camera, DeepInput{}, kFrame);
    CHECK(orbit.latitude() < lat2 - 0.3);
    CHECK(std::remainder(orbit.longitude() - lon2, 2.0 * std::numbers::pi) > 0.3);

    // The wheel brings it nearer, never under the least, nor farther than
    // the most; and it never goes over a pole.
    DeepInput wheel;
    wheel.wheel = 100.0;
    orbit.step(camera, wheel, kFrame);
    CHECK_NEAR(orbit.height_asked(), kLeast, 1e-6);
    wheel.wheel = -200.0;
    orbit.step(camera, wheel, kFrame);
    CHECK_NEAR(orbit.height_asked(), DeepOrbit::kMostRadii * kSea, 1e-3);
    DeepInput north;
    north.look_y = 1e5;
    for (int i = 0; i < 300; ++i) orbit.step(camera, north, kFrame);
    CHECK(orbit.latitude() < 0.5 * std::numbers::pi - 1e-3);
    CHECK(std::isfinite(camera.frame().right.x));

    // At once: already out there.
    DeepOrbit there;
    there.start(camera, kSea, kLeast, true);
    CHECK_NEAR(there.height(), DeepOrbit::kStartRadii * kSea, 1e-6);
}

TEST_CASE(deep_orbit_flies_to_a_place_clicked_on) {
    constexpr double kSea = 6.371e6;
    constexpr double kLeast = 40'000.0;
    constexpr double kAspect = 1.6;
    DeepCamera camera;
    camera.eye = Vec3{1.0, 0.0, 0.2}.normalized() * kSea;
    DeepOrbit orbit;
    orbit.start(camera, kSea, kLeast, true);
    orbit.step(camera, DeepInput{}, kFrame);

    // The middle of the window is the place under the eye; its corner is
    // off the planet; a point right and up of the middle, east and north.
    const auto middle = orbit.pick(camera, 0.0, 0.0, kAspect);
    CHECK(middle.has_value());
    CHECK_NEAR(middle->length(), kSea, 1.0);
    CHECK_NEAR(dot(middle->normalized(), camera.eye.normalized()), 1.0, 1e-9);
    CHECK(!orbit.pick(camera, 1.0, 1.0, kAspect).has_value());
    const auto place = orbit.pick(camera, 0.3, 0.2, kAspect);
    CHECK(place.has_value());
    const DeepCamera::Frame l = camera.local();
    CHECK(dot(*place, l.right) > 0.0);
    CHECK(dot(*place, l.ahead) > 0.0);

    // It flies down to it, and is there in time, over the ground by the
    // eye's height, looking at the horizon to the north.
    constexpr double kEye = 1.7;
    const auto fly = [&](const Vec3& to, double ground) {
        orbit.start(camera, kSea, kLeast, true);
        orbit.step(camera, DeepInput{}, kFrame);
        const double from = orbit.height();
        orbit.fly_to(to, ground, kEye);
        CHECK(orbit.flying());
        double highest = 0.0;
        double t = 0.0;
        for (; t < DeepOrbit::kFlyMostS + 1.0 && !orbit.landed(); t += kFrame) {
            orbit.step(camera, DeepInput{}, kFrame);
            highest = std::max(highest, orbit.height());
            CHECK(std::isfinite(camera.eye.x) && camera.eye.length() > ground);
        }
        CHECK(orbit.landed() && !orbit.flying());
        CHECK(t >= DeepOrbit::kFlyLeastS - kFrame);
        CHECK_NEAR(dot(camera.eye.normalized(), to.normalized()), 1.0, 1e-12);
        CHECK_NEAR(camera.eye.length(), ground + kEye, 1e-6);
        CHECK_NEAR(camera.pitch, DeepOrbit::kLandPitch, 1e-9);
        CHECK_NEAR(camera.heading, 0.0, 1e-12);
        return highest / from;
    };
    const double near_rise = fly(*place, kSea + 800.0);
    // Across the planet, to its far side, it rises on the way: the more.
    const double far_rise = fly(-camera.eye, kSea);
    CHECK(near_rise < 1.5);
    CHECK(far_rise > 1.5 && far_rise > near_rise);

    // Asked to, it lands looking another way (as --record-land does).
    orbit.start(camera, kSea, kLeast, true);
    orbit.step(camera, DeepInput{}, kFrame);
    orbit.fly_to(*place, kSea, kEye, 1.2, 0.05);
    for (double t = 0.0; t < DeepOrbit::kFlyMostS + 1.0 && !orbit.landed(); t += kFrame) {
        orbit.step(camera, DeepInput{}, kFrame);
    }
    CHECK(orbit.landed());
    CHECK_NEAR(camera.heading, 1.2, 1e-12);
    CHECK_NEAR(camera.pitch, 0.05, 1e-9);

    // A drag stops a flight where it is, and it goes back up to the orbit.
    orbit.start(camera, kSea, kLeast, true);
    orbit.step(camera, DeepInput{}, kFrame);
    orbit.fly_to(-*place, kSea, kEye);
    for (int i = 0; i < 30; ++i) orbit.step(camera, DeepInput{}, kFrame);
    const Vec3 midway = camera.eye;
    DeepInput drag;
    drag.look_x = 1.0;
    orbit.step(camera, drag, kFrame);
    CHECK(!orbit.flying());
    for (int i = 0; i < 120; ++i) orbit.step(camera, DeepInput{}, kFrame);
    CHECK(dot(camera.eye.normalized(), midway.normalized()) > 0.999);
    CHECK(!orbit.landed());
    CHECK(orbit.height() >= kLeast - 1e-6);
}

TEST_CASE(deep_orbit_goes_to_the_height_asked_within_its_limits) {
    constexpr double kSea = 6.371e6;
    constexpr double kLeast = 40'000.0;
    DeepCamera camera;
    camera.eye = Vec3{0.0, 0.0, 1.0} * (kSea + 2.0);
    DeepOrbit orbit;
    orbit.start(camera, kSea, kLeast, true);
    CHECK(orbit.least_m() == kLeast);
    CHECK_NEAR(orbit.most_m(), DeepOrbit::kMostRadii * kSea, 1e-6);
    orbit.set_height(1e6);
    CHECK(orbit.height_asked() == 1e6);
    for (int i = 0; i < 300; ++i) orbit.step(camera, DeepInput{}, kFrame);
    CHECK_NEAR(orbit.height(), 1e6, 1.0);
    orbit.set_height(1.0);
    CHECK(orbit.height_asked() == kLeast);
    orbit.set_height(1e12);
    CHECK_NEAR(orbit.height_asked(), orbit.most_m(), 1e-6);
}

TEST_CASE(deep_camera_zooms_as_binoculars) {
    DeepCamera camera;
    CHECK_NEAR(camera.zoom(), 1.0, 1e-12);
    camera.set_zoom(10.0);
    CHECK_NEAR(camera.zoom(), 10.0, 1e-9);
    CHECK_NEAR(camera.fovy, DeepCamera::kWideFovy / 10.0, 1e-12);
    // What is all around keeps the detail of the view without a zoom; what is
    // in the window gets finer as the square root of it.
    CHECK(camera.wide_fovy() == DeepCamera::kWideFovy);
    CHECK_NEAR(camera.detail_fovy(), DeepCamera::kWideFovy / std::sqrt(10.0), 1e-12);
    camera.set_zoom(1000.0);
    CHECK_NEAR(camera.zoom(), DeepCamera::kMostZoom, 1e-9);
    camera.set_zoom(0.1);
    CHECK_NEAR(camera.zoom(), 1.0, 1e-12);
    CHECK(camera.detail_fovy() == DeepCamera::kWideFovy);
}

TEST_CASE(deep_iso_looks_down_aslant_from_any_distance) {
    DeepWorld world(hills(), DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    camera.heading = 0.5;
    const Vec3 under = camera.eye.normalized();
    const double sea = world.terrain().sea_radius();
    DeepIso iso;
    const auto settle = [&](double seconds) {
        for (double t = 0.0; t < seconds; t += kFrame) iso.step(camera, world, DeepInput{}, 860.0, kFrame);
    };
    // It starts where the eye was, and flies up without going into the ground.
    const Vec3 start = camera.eye;
    iso.start(camera, world, DeepIso::kStartM);
    iso.step(camera, world, DeepInput{}, 860.0, 1e-6);
    CHECK((camera.eye - start).length() < 0.01);
    for (double t = 0.0; t < DeepIso::kFlyS + 0.1; t += kFrame) {
        iso.step(camera, world, DeepInput{}, 860.0, kFrame);
        CHECK(camera.eye.length() > sea + world.surface_elevation(camera.eye.normalized()));
    }
    CHECK(!iso.flying() && !iso.landed());
    CHECK(camera.fovy == DeepIso::kFovy);

    // From over the clouds down to the trees it looks at the same place.
    for (const double distance : {DeepIso::kMostM, 3'000.0, DeepIso::kLeastM}) {
        iso.set_distance(distance);
        settle(4.0);
        CHECK_NEAR(iso.distance(), distance, 1e-3 * distance);
        CHECK_NEAR(dot(iso.focus(), under), 1.0, 1e-12);
        const Vec3 place = under * (sea + world.surface_elevation(under));
        CHECK((camera.watched() - place).length() < 1e-3 * distance);
        // Aslant at the place, or more steeply over a hill.
        CHECK(dot(camera.frame().ahead, under) < std::sin(DeepIso::kPitch) + 1e-6);
    }
    CHECK(camera.eye.length() - sea < 30'000.0);
    // Its detail is that of its narrow window, in full.
    CHECK(camera.detail_fovy() == DeepIso::kFovy);
    // The wheel keeps within its bounds.
    DeepInput wheel;
    wheel.wheel = 1000.0;
    iso.step(camera, world, wheel, 860.0, kFrame);
    CHECK(iso.distance_asked() == DeepIso::kLeastM);
    wheel.wheel = -1000.0;
    iso.step(camera, world, wheel, 860.0, kFrame);
    CHECK(iso.distance_asked() == DeepIso::kMostM);
}

TEST_CASE(deep_iso_drags_the_ground_with_the_mouse_and_turns_round_it) {
    DeepWorld world(hills(), DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    camera.heading = 0.0;
    constexpr double kHigh = 860.0;
    DeepIso iso;
    iso.start(camera, world, 100'000.0, true);
    iso.step(camera, world, DeepInput{}, kHigh, 0.0);
    const auto settle = [&] {
        for (int i = 0; i < 240; ++i) iso.step(camera, world, DeepInput{}, kHigh, kFrame);
    };
    // Where the place looked at was is now under the mouse.
    const Vec3 before = iso.focus();
    DeepInput drag;
    drag.look_x = 43.0;
    drag.look_y = 43.0;
    iso.step(camera, world, drag, kHigh, kFrame);
    settle();
    const auto moved = DeepIso::pick(camera, world, 2.0 * 43.0 / kHigh, -2.0 * 43.0 / kHigh, 1.0);
    CHECK(moved.has_value());
    CHECK((*moved - before).length() * world.terrain().sea_radius() < 1'000.0);  // the window is 35 km high

    // Turned a quarter it looks at the same place, from another side.
    const Vec3 place = iso.focus();
    const Vec3 right = camera.frame().right;
    DeepInput turn;
    turn.turn = 0.5 * std::numbers::pi;
    iso.step(camera, world, turn, kHigh, kFrame);
    settle();
    CHECK((iso.focus() - place).length() < 1e-12);
    CHECK_NEAR(dot(camera.frame().right, right), 0.0, 1e-3);
}

TEST_CASE(deep_iso_crosses_a_pole_without_spinning) {
    DeepWorld world(hills(), DeepWorldOptions{});
    DeepCamera camera;
    camera.eye = Vec3{0.002, 0.00001, 1.0}.normalized() * (world.terrain().sea_radius() + 10.0);
    DeepIso iso;
    iso.start(camera, world, 100'000.0, true);
    iso.step(camera, world, DeepInput{}, 860.0, 0.0);
    DeepInput ahead;
    ahead.forward = 1.0;
    Vec3 right = camera.frame().right;
    for (int i = 0; i < 240; ++i) {
        iso.step(camera, world, ahead, 860.0, kFrame);
        CHECK(dot(camera.frame().right, right) > 0.999);
        right = camera.frame().right;
    }
    CHECK(iso.focus().x < -0.002);  // past it
}

TEST_CASE(deep_iso_lands_where_it_is_clicked) {
    DeepWorld world(hills(), DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    DeepIso iso;
    iso.start(camera, world, 2'000.0, true);
    iso.step(camera, world, DeepInput{}, 860.0, 0.0);
    // The middle of the window is the place looked at (or a hill before it).
    const auto middle = DeepIso::pick(camera, world, 0.0, 0.0, 1.5);
    CHECK(middle.has_value());
    CHECK((*middle - iso.focus()).length() * world.terrain().sea_radius() < 100.0);

    const auto place = DeepIso::pick(camera, world, 0.4, -0.3, 1.5);
    CHECK(place.has_value());
    iso.land_at(camera, world, *place, 1.7);
    for (double t = 0.0; t < DeepIso::kFlyS + 0.1; t += kFrame) iso.step(camera, world, DeepInput{}, 860.0, kFrame);
    CHECK(iso.landed() && !iso.flying());
    CHECK_NEAR(dot(camera.eye.normalized(), *place), 1.0, 1e-12);
    CHECK_NEAR(camera.eye.length() - world.terrain().sea_radius() - world.surface_elevation(*place), 1.7, 1e-6);
    CHECK_NEAR(camera.pitch, DeepOrbit::kLandPitch, 1e-12);
    CHECK(camera.fovy == DeepCamera::kWideFovy && camera.focus_m == 0.0);
}

TEST_CASE(deep_walker_stands_on_the_frozen_sea) {
    const auto ice = std::make_shared<terrain::SeaIce>();
    ice->set([](const Vec3&) { return 1.0; });
    const auto ground = std::make_shared<const terrain::DeepTerrain>(
        DeepBall({.radius = 6.371e6 + 20'000.0, .depth = 45}), terrain::DeepTerrainParams{}, nullptr, nullptr, nullptr,
        nullptr, ice);
    DeepWorld world(ground, {});
    Vec3 dir{1.0, 0.0, 0.0};
    for (int i = 0; ground->elevation(dir, 0) > -500.0; ++i) {
        dir = Vec3{std::cos(0.7 * i), std::sin(0.7 * i), 0.3}.normalized();
    }
    const auto dropped = [&] {
        DeepCamera camera;
        camera.eye = dir * (ground->sea_radius() + 4.0);
        DeepWalker walker;
        walker.set_walking(true);
        hold(walker, world, camera, {}, 3.0);
        return camera.eye.length() - ground->sea_radius();
    };
    CHECK(world.covered_by_water(dir) && world.frozen_sea(dir));
    CHECK_NEAR(dropped(), DeepWalker::kEyeHeight, 1.0);  // the cells are 0.9 m
    ice->set({});
    world.renew_ice();
    CHECK(!world.frozen_sea(dir));
    CHECK(dropped() < 0.0);
}
