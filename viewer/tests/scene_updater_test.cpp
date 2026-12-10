// Tests of how the viewer's scene follows the time (no window or GPU required).
#include "scene_updater.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <cmath>
#include <stdexcept>
#include <thread>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

ViewSettings planet_settings() {
    ViewSettings s;
    s.planet = true;
    apply_planet_grid_defaults(s);
    s.depth = 3;
    s.config.climate.grid_depth = 2;
    s.color_mode = ColorMode::Temperature;
    return s;
}

/// A clock stopped at a time.
SimClock at(double days) { return SimClock(days, 0.0); }

/// An updater of a small planet whose real time the test moves by hand.
struct Fixture {
    double now = 100.0;
    SceneUpdater updater{[this] { return now; }};

    explicit Fixture(double days) { updater.rebuild(planet_settings(), at(days)); }

    /// Refreshes, with the real time still, until the clouds being worked
    /// out are shown; false if none come.
    bool clouds_come(double days) {
        for (int i = 0; i < 5000; ++i) {
            if (updater.refresh(at(days), true).clouds) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }
};

}  // namespace

TEST_CASE(updater_rebuilds_at_the_time_of_the_clock) {
    Fixture f(40.0);
    const Scene& scene = f.updater.scene();
    CHECK(scene.color_time_days == 40.0 && scene.water_time_days == 40.0 && scene.cloud_layer.t_days == 40.0);
    // Nothing to do while the time is stopped, however long.
    f.now += 100.0;
    const SceneChanges none = f.updater.refresh(at(40.0), true);
    CHECK(!none.colors && !none.clouds);
}

TEST_CASE(updater_keeps_the_scene_when_the_settings_are_not_valid) {
    Fixture f(40.0);
    ViewSettings bad = planet_settings();
    bad.r_min = 2.0 * bad.radius;
    bool thrown = false;
    try {
        f.updater.rebuild(bad, at(50.0));
    } catch (const std::exception&) {
        thrown = true;
    }
    CHECK(thrown);
    CHECK(f.updater.scene().settings.r_min == planet_settings().r_min);
    CHECK(f.updater.scene().planet && f.updater.scene().color_time_days == 40.0);
}

TEST_CASE(updater_recolors_ten_times_a_second_at_most) {
    Fixture f(0.0);
    const Scene& scene = f.updater.scene();
    CHECK(f.updater.refresh(at(30.0), false).colors);
    CHECK(scene.color_time_days == 30.0);
    f.now += 0.05;
    f.updater.refresh(at(60.0), false);
    CHECK(scene.color_time_days == 30.0);
    f.now += 0.06;
    CHECK(f.updater.refresh(at(60.0), false).colors);
    CHECK(scene.color_time_days == 60.0);
    // A slow upload leaves more time between them.
    f.updater.set_color_upload_cost(1.0);
    f.now += 3.0;
    f.updater.refresh(at(90.0), false);
    CHECK(scene.color_time_days == 60.0);
    f.now += 1.1;
    f.updater.refresh(at(90.0), false);
    CHECK(scene.color_time_days == 90.0);
}

TEST_CASE(updater_freezes_the_water_day_by_day) {
    Fixture f(0.0);
    const Scene& scene = f.updater.scene();
    f.now += 10.0;
    f.updater.refresh(at(0.9), false);
    CHECK(scene.water_time_days == 0.0);
    f.updater.refresh(at(1.1), false);
    CHECK(scene.water_time_days == 1.1);
    f.now += 0.2;
    f.updater.refresh(at(5.0), false);
    CHECK(scene.water_time_days == 1.1);
    f.now += 0.1;
    f.updater.refresh(at(5.0), false);
    CHECK(scene.water_time_days == 5.0);
}

TEST_CASE(updater_works_out_the_clouds_in_the_background) {
    Fixture f(0.0);
    const CloudLayer& layer = f.updater.scene().cloud_layer;
    f.now += 0.05;  // too soon after the last ones
    CHECK(!f.updater.refresh(at(3.0), true).clouds);
    f.now += 0.05;
    CHECK(!f.updater.refresh(at(3.0), true).clouds);  // begun now, for a later frame
    CHECK(layer.t_days == 0.0);
    CHECK(f.clouds_come(3.0));
    CHECK(layer.t_days == 3.0);
}

TEST_CASE(updater_leaves_no_clouds_while_they_are_hidden) {
    Fixture f(0.0);
    const CloudLayer& layer = f.updater.scene().cloud_layer;
    f.now += 1.0;
    f.updater.refresh(at(0.0), false);
    CHECK(std::isnan(layer.t_days));
    f.now += 1.0;
    CHECK(f.clouds_come(0.0));  // shown again
    CHECK(layer.t_days == 0.0);
}

TEST_CASE(updater_rebuilds_while_the_clouds_are_worked_out) {
    Fixture f(0.0);
    f.now += 1.0;
    f.updater.refresh(at(3.0), true);
    f.updater.rebuild(planet_settings(), at(7.0));
    CHECK(f.updater.scene().cloud_layer.t_days == 7.0);
    CHECK(!f.updater.refresh(at(7.0), true).clouds);  // those of day 3 are dropped
}
