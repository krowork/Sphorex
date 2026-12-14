// Tests of how the viewer's scene follows the time (no window or GPU required).
#include "scene_updater.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <vector>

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
    bool clouds_come(double days) { return clouds_come(at(days)); }
    bool clouds_come(const SimClock& clock) {
        for (int i = 0; i < 5000; ++i) {
            if (updater.refresh(clock, true).clouds) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }

    /// The same for the colours being worked out.
    bool colors_come(double days) {
        for (int i = 0; i < 5000; ++i) {
            if (updater.refresh(at(days), false).colors) return true;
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

TEST_CASE(updater_recolors_in_the_background) {
    Fixture f(0.0);
    const Scene& scene = f.updater.scene();
    const std::vector<Rgba> winter = scene.colors;
    // Too soon after the last time for the water, so only the climate.
    CHECK(!f.updater.refresh(at(30.0), false).colors);  // begun now, for a later frame
    CHECK(scene.color_time_days == 0.0 && scene.colors == winter);
    CHECK(f.colors_come(30.0));
    CHECK(scene.color_time_days == 30.0 && scene.colors != winter);
    CHECK(scene.water_time_days == 0.0);
    // Ten times a second at most.
    f.now += 0.05;
    f.updater.refresh(at(60.0), false);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(!f.updater.refresh(at(60.0), false).colors);
    CHECK(scene.color_time_days == 30.0);
    f.now += 0.06;
    CHECK(f.colors_come(60.0));
    CHECK(scene.color_time_days == 60.0);
}

TEST_CASE(updater_follows_the_moment_in_the_modes_without_climate) {
    Fixture f(0.0);
    ViewSettings s = planet_settings();
    s.color_mode = ColorMode::Terrain;
    f.updater.rebuild(s, at(0.0));
    const Scene& scene = f.updater.scene();
    const std::vector<Rgba> terrain = scene.colors;
    // The cell panel shows it, but no colour changes.
    f.now += 0.2;
    bool changed = false;
    for (int i = 0; i < 5000 && scene.color_time_days != 30.0; ++i) {
        changed = changed || f.updater.refresh(at(30.0), false).colors;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(scene.color_time_days == 30.0 && scene.weather.has_value());
    CHECK(!changed && scene.colors == terrain);
}

TEST_CASE(updater_freezes_the_water_day_by_day) {
    Fixture f(0.0);
    const Scene& scene = f.updater.scene();
    f.now += 10.0;
    f.updater.refresh(at(0.9), false);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    f.updater.refresh(at(0.9), false);
    CHECK(scene.water_time_days == 0.0);
    CHECK(f.colors_come(1.1));
    CHECK(scene.water_time_days == 1.1);
    f.now += 0.2;
    f.updater.refresh(at(5.0), false);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    f.updater.refresh(at(5.0), false);
    CHECK(scene.water_time_days == 1.1);
    f.now += 0.1;
    // The climate's colours may still be on their way: the water comes next.
    for (int i = 0; i < 5 && scene.water_time_days != 5.0; ++i) f.colors_come(5.0);
    CHECK(scene.water_time_days == 5.0);
}

TEST_CASE(updater_drops_the_colors_of_the_scene_before) {
    Fixture f(0.0);
    f.updater.refresh(at(30.0), false);
    f.updater.rebuild(planet_settings(), at(7.0));
    CHECK(!f.updater.refresh(at(7.0), false).colors);
    CHECK(f.updater.scene().color_time_days == 7.0 && f.updater.scene().water_time_days == 7.0);
    // If the scene is not replaced after all, its colours still come.
    f.now += 0.2;
    f.updater.refresh(at(30.0), false);
    ViewSettings bad = planet_settings();
    bad.r_min = 2.0 * bad.radius;
    bool thrown = false;
    try {
        f.updater.rebuild(bad, at(30.0));
    } catch (const std::exception&) {
        thrown = true;
    }
    CHECK(thrown && f.updater.scene().color_time_days == 7.0);
    f.now += 0.2;
    CHECK(f.colors_come(30.0));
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

TEST_CASE(updater_fades_the_clouds_one_after_another) {
    Fixture f(0.0);
    const CloudLayer& layer = f.updater.scene().cloud_layer;
    CHECK(f.updater.cloud_fade() == 1.0);  // there from the start
    f.now += 0.1;
    const auto begun = std::chrono::steady_clock::now();
    f.updater.refresh(at(1.0), true);
    f.now += 0.1;  // what they take, and so about what the fade lasts
    CHECK(f.clouds_come(1.0));
    const auto plenty = 5 * (std::chrono::steady_clock::now() - begun) + std::chrono::milliseconds(100);
    CHECK(f.updater.cloud_fade() == 0.0);
    f.now += 0.03;
    const double part = f.updater.cloud_fade();
    CHECK(part > 0.1 && part < 0.5);
    // The next ones wait for them to fade in, however soon they are ready.
    f.updater.refresh(at(2.0), true);
    f.now += 0.005;
    std::this_thread::sleep_for(plenty);  // for the next ones
    CHECK(!f.updater.refresh(at(2.0), true).clouds);
    CHECK(layer.t_days == 1.0 && f.updater.cloud_fade() > part);
    // And go on from where those ended, between two frames.
    f.now += 0.1;
    CHECK(f.updater.cloud_fade() == 1.0);
    f.clouds_come(2.0);
    CHECK(layer.t_days == 2.0);
    CHECK(f.updater.cloud_fade() > 0.0 && f.updater.cloud_fade() < 0.5);
    // With the time stopped they end there.
    f.now += 1.0;
    CHECK(!f.updater.refresh(at(2.0), true).clouds && f.updater.cloud_fade() == 1.0);
}

TEST_CASE(updater_moves_the_clouds_less_often_when_the_time_goes_slowly) {
    Fixture f(0.0);
    const CloudLayer& layer = f.updater.scene().cloud_layer;
    // A simulated minute a second: two seconds between two states (not ten:
    // at most two), each fading into the next over all of them.
    const SimClock slow(1.0 / 1440.0, 1.0);
    f.now += 1.0;
    CHECK(!f.updater.refresh(slow, true).clouds);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(!f.updater.refresh(slow, true).clouds);  // none begun
    CHECK(layer.t_days == 0.0);
    f.now += 1.0;
    CHECK(f.clouds_come(slow));
    CHECK(layer.t_days == slow.days());
    f.now += 1.0;
    CHECK(std::abs(f.updater.cloud_fade() - 0.5) < 0.05);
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
    CHECK(f.updater.cloud_fade() == 1.0);  // at once
}

TEST_CASE(updater_rebuilds_while_the_clouds_are_worked_out) {
    Fixture f(0.0);
    f.now += 1.0;
    f.updater.refresh(at(3.0), true);
    f.updater.rebuild(planet_settings(), at(7.0));
    CHECK(f.updater.scene().cloud_layer.t_days == 7.0);
    CHECK(!f.updater.refresh(at(7.0), true).clouds);  // those of day 3 are dropped
}
