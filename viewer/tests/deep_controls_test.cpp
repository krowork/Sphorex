// Tests of how the eye moves over a deep planet (no window or GPU required).
#include "deep_controls.hpp"
#include "test_framework.hpp"

#include <cmath>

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
    // A wall of rock ahead stops it, walking.
    hold(walker, world, camera, DeepInput{.up = 1.0}, 0.5);
    walker.step(world, camera, walk_switch(), kFrame);
    hold(walker, world, camera, DeepInput{}, 3.0);
    const Vec3 ahead = camera.frame().ahead;
    world.fill(camera.eye + ahead * 3.0, 1.6, static_cast<std::uint8_t>(terrain::DeepMaterial::Rock));
    world.fill(camera.eye + ahead * 3.0 - camera.eye.normalized() * 1.2, 1.6,
               static_cast<std::uint8_t>(terrain::DeepMaterial::Rock));
    const Vec3 start = camera.eye;
    DeepInput forward;
    forward.forward = 1.0;
    for (int f = 0; f < 120; ++f) {
        walker.step(world, camera, forward, kFrame);
        CHECK(!world.solid(camera.eye));
    }
    CHECK((camera.eye - start).length() < 3.0);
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

TEST_CASE(deep_hours_stay_within_a_day) {
    CHECK_NEAR(hour_after(10.0, 1.5), 11.5, 1e-12);
    CHECK_NEAR(hour_after(23.5, 1.0), 0.5, 1e-12);
    CHECK_NEAR(hour_after(0.25, -0.5), 23.75, 1e-12);
    CHECK_NEAR(hour_after(1.0, -49.0), 0.0, 1e-12);
    CHECK(hour_after(0.0, -1e-17) == 0.0);  // not 24
    // Held back for long, as with Y: never under 0.
    double hour = 10.0;
    for (int f = 0; f < 60 * 60; ++f) {
        hour = hour_after(hour, -kFrame);
        CHECK(hour >= 0.0 && hour < 24.0);
    }
    CHECK_NEAR(hour, 22.0, 1e-6);
}
