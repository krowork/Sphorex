// Tests of the viewer's cameras: in orbit, on the surface and flying between
// them (no window or GPU required).
#include "camera_rig.hpp"
#include "planet_scene_fixtures.hpp"
#include "raylib_convert.hpp"
#include "surface.hpp"
#include "test_framework.hpp"

#include <optional>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;
using sphorex::viewer::test::base_scene;

namespace {

/// In orbit, with a surface camera on land to go down to.
CameraRig rig_over_land() {
    const Scene& scene = base_scene();
    const std::vector<std::size_t> land = land_columns(scene);
    CHECK(!land.empty());
    CameraRig rig;
    rig.surface = SurfaceCamera{Walker(scene, land[land.size() / 2])};
    return rig;
}

/// Where it is and which way it looks (not how far its target is).
bool same_place(const Camera3D& a, const Camera3D& b) {
    const Vec3 a_ahead = (from_rl(a.target) - from_rl(a.position)).normalized();
    const Vec3 b_ahead = (from_rl(b.target) - from_rl(b.position)).normalized();
    return (from_rl(a.position) - from_rl(b.position)).length() < 1e-5 && (a_ahead - b_ahead).length() < 1e-5;
}

/// Lets a flight under way pass in steps; returns where it ended, and checks
/// that the descent and the arrival only go one way.
std::optional<bool> fly_through(CameraRig& rig, bool landing) {
    double descent = rig.descent();
    for (int step = 0; step < 1000; ++step) {
        if (const std::optional<bool> arrived = rig.advance(0.05)) return arrived;
        CHECK(landing ? rig.descent() >= descent - 1e-12 : rig.descent() <= descent + 1e-12);
        CHECK(rig.arrival() <= rig.descent() + 1e-12);
        descent = rig.descent();
    }
    return std::nullopt;
}

}  // namespace

TEST_CASE(camera_rig_starts_in_orbit) {
    const CameraRig rig = rig_over_land();
    CHECK(!rig.on_surface());
    CHECK(!rig.flying());
    CHECK(!rig.flight_point());
    CHECK(rig.descent() == 0.0);
    CHECK(rig.arrival() == 0.0);
    CHECK(same_place(rig.camera(), rig.orbit.camera()));
}

TEST_CASE(camera_rig_switches_at_once) {
    CameraRig rig = rig_over_land();
    CHECK(rig.use_surface(true));
    CHECK(!rig.use_surface(true));  // already in use
    CHECK(rig.on_surface());
    CHECK(rig.descent() == 1.0);
    CHECK(rig.arrival() == 1.0);
    CHECK(same_place(rig.camera(), rig.surface->camera()));
    CHECK(rig.use_surface(false));
    CHECK(!rig.on_surface());
    CHECK(rig.surface.has_value());  // kept, to go back to it
    CHECK(same_place(rig.camera(), rig.orbit.camera()));
}

TEST_CASE(camera_rig_flies_down_and_back) {
    CameraRig rig = rig_over_land();
    rig.use_surface(true);
    const double top = base_scene().settings.radius;
    CHECK(rig.fly(true, top));
    CHECK(rig.flying());
    CHECK(rig.on_surface());
    // It leaves from the orbit camera, with none of the surface's air yet.
    CHECK(same_place(rig.camera(), rig.orbit.camera()));
    CHECK(rig.descent() == 0.0);
    CHECK(rig.flight_point().has_value());
    CHECK(fly_through(rig, true) == std::optional(true));
    CHECK(!rig.flying());
    CHECK(rig.arrival() == 1.0);
    CHECK(same_place(rig.camera(), rig.surface->camera()));

    // Back up: it leaves from the surface camera.
    CHECK(rig.fly(false, top));
    CHECK(same_place(rig.camera(), rig.surface->camera()));
    CHECK(rig.descent() == 1.0);
    CHECK(fly_through(rig, false) == std::optional(false));
    CHECK(!rig.flying());
}

TEST_CASE(camera_rig_turns_back) {
    CameraRig rig = rig_over_land();
    rig.use_surface(true);
    CHECK(rig.fly(true, base_scene().settings.radius));
    for (int i = 0; i < 10; ++i) CHECK(!rig.advance(0.05));
    rig.turn_back();
    CHECK(fly_through(rig, false) == std::optional(false));
}

TEST_CASE(camera_rig_switch_ends_flight) {
    CameraRig rig = rig_over_land();
    rig.use_surface(true);
    CHECK(rig.fly(true, base_scene().settings.radius));
    CHECK(rig.use_surface(false));
    CHECK(!rig.flying());
    CHECK(rig.descent() == 0.0);
}

TEST_CASE(camera_rig_does_not_fly_through_the_ground) {
    CameraRig rig = rig_over_land();
    rig.orbit.distance = OrbitCamera::kMinDistance;  // within the planet
    rig.use_surface(true);
    CHECK(!rig.fly(true, base_scene().settings.radius));
    CHECK(!rig.flying());
}
