// Tests of the state the viewer leaves to start again (no window or GPU required).
#include "restart_state.hpp"
#include "test_framework.hpp"

#include <sstream>
#include <stdexcept>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

RestartState round_trip(const RestartState& state) {
    std::stringstream file;
    save_restart_state(state, file);
    return load_restart_state(file);
}

}  // namespace

TEST_CASE(restart_state_keeps_the_planet_and_the_view) {
    RestartState s;
    s.settings.planet = true;
    apply_planet_grid_defaults(s.settings);
    s.settings.depth = 9;
    s.settings.color_mode = ColorMode::Pair;
    s.settings.cut = HemisphereCut::PositiveY;
    s.settings.octant_mask = 0x5A;
    s.settings.show_water = false;
    s.settings.config.tectonics.seed = 77;
    s.settings.config.tectonics.plate_count = 17;
    s.display.edges = false;
    s.display.constellations = true;
    s.display.surface_cloud_density = 9.0;
    s.camera.yaw = 1.25f;
    s.camera.pitch = -0.5f;
    s.camera.distance = 2.75f;
    s.time_days = 123.456789;
    s.time_speed = 3.0;
    s.follow_moon = true;

    const RestartState r = round_trip(s);
    CHECK(r.settings.planet);
    CHECK(r.settings.depth == 9);
    CHECK(r.settings.num_shells == s.settings.num_shells);
    CHECK(r.settings.radial_mode == s.settings.radial_mode);
    CHECK(r.settings.r_min == s.settings.r_min);
    CHECK(r.settings.color_mode == ColorMode::Pair);
    CHECK(r.settings.cut == HemisphereCut::PositiveY);
    CHECK(r.settings.octant_mask == 0x5A);
    CHECK(!r.settings.show_water);
    CHECK(r.settings.config.tectonics.seed == 77);
    CHECK(r.settings.config.tectonics.plate_count == 17);
    CHECK(!r.display.edges);
    CHECK(r.display.constellations);
    CHECK(r.display.surface_cloud_density == 9.0);
    CHECK(r.camera.yaw == 1.25f);
    CHECK(r.camera.pitch == -0.5f);
    CHECK(r.camera.distance == 2.75f);
    CHECK(r.time_days == 123.456789);
    CHECK(r.time_speed == 3.0);
    CHECK(r.follow_moon);
}

TEST_CASE(restart_state_keeps_a_grid_without_planet) {
    RestartState s;
    s.settings.depth = 4;
    s.settings.num_shells = 6;
    s.settings.radial_mode = RadialMode::Linear;
    s.settings.r_min = 0.25;
    s.settings.explode = 1.5;
    s.settings.shell_filter = 2;
    const RestartState r = round_trip(s);
    CHECK(!r.settings.planet);
    CHECK(r.settings.depth == 4);
    CHECK(r.settings.num_shells == 6);
    CHECK(r.settings.radial_mode == RadialMode::Linear);
    CHECK(r.settings.r_min == 0.25);
    CHECK(r.settings.explode == 1.5);
    CHECK(r.settings.shell_filter == 2);
}

TEST_CASE(restart_state_rejects_what_it_does_not_know) {
    bool threw = false;
    try {
        std::istringstream file("restart.nothing = 1\n");
        (void)load_restart_state(file);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}
