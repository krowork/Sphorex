// Tests of the panel of a deep planet's window (no window or GPU required).
#include "scene/parameter_file.hpp"
#include "test_framework.hpp"
#include "ui/deep_panel.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr int kWide = 1360;

Vector2 middle(const Rectangle& r) { return {r.x + r.width * 0.5f, r.y + r.height * 0.5f}; }

PanelMouse press(Vector2 at) { return {.position = at, .pressed = true, .down = true}; }
PanelMouse hold(Vector2 at) { return {.position = at, .down = true}; }
PanelMouse release(Vector2 at) { return {.position = at}; }

/// Clicks: the press, then the release.
DeepPanelInput click(DeepPanel& panel, Vector2 at) {
    DeepPanelInput input = panel.handle(press(at), kWide);
    const DeepPanelInput up = panel.handle(release(at), kWide);
    input.changed.insert(input.changed.end(), up.changed.begin(), up.changed.end());
    return input;
}

/// Drags a slider's knob to a share of its track.
DeepPanelInput drag(DeepPanel& panel, const std::string& label, float share) {
    const auto track = panel.track_rect(label, kWide);
    CHECK(track.has_value());
    const Rectangle t = track.value_or(Rectangle{});
    const Vector2 from = middle(t);
    const Vector2 to{t.x + share * t.width, from.y};
    DeepPanelInput input = panel.handle(press(from), kWide);
    for (const auto& step : {panel.handle(hold(to), kWide), panel.handle(release(to), kWide)}) {
        input.changed.insert(input.changed.end(), step.changed.begin(), step.changed.end());
    }
    return input;
}

}  // namespace

TEST_CASE(deep_panel_opens_and_closes_at_its_icon) {
    DeepPanel panel(DeepSettings{});
    CHECK(!panel.is_open());
    const Vector2 icon = middle(DeepPanel::icon_rect(kWide));
    // Nothing happens away from the icon while it is closed, and the world keeps the mouse.
    const DeepPanelInput away = click(panel, {200.0f, 400.0f});
    CHECK(!away.toggled && !away.captures && !panel.is_open());

    const DeepPanelInput opened = click(panel, icon);
    CHECK(opened.toggled && opened.captures && panel.is_open());
    // The panel is under the icon, inside the window.
    const Rectangle rect = panel.panel_rect(kWide);
    CHECK(rect.y > DeepPanel::icon_rect(kWide).y + DeepPanel::icon_rect(kWide).height);
    CHECK(rect.x > 0.0f && rect.x + rect.width <= static_cast<float>(kWide));
    // On it, the mouse is the panel's.
    CHECK(panel.handle(release(middle(rect)), kWide).captures);

    CHECK(click(panel, icon).toggled);
    CHECK(!panel.is_open());
}

TEST_CASE(deep_panel_help_shows_the_keys_instead_of_the_panel) {
    DeepPanel panel(DeepSettings{});
    const Vector2 help = middle(DeepPanel::help_rect(kWide));
    // Left of the panel's icon, which is left of the cross.
    CHECK(DeepPanel::help_rect(kWide).x + DeepPanel::help_rect(kWide).width < DeepPanel::icon_rect(kWide).x);
    CHECK(!CheckCollisionRecs(DeepPanel::help_rect(kWide), DeepPanel::icon_rect(kWide)));
    CHECK(!deep_help_lines().empty());

    const DeepPanelInput opened = click(panel, help);
    CHECK(opened.help && opened.captures && !opened.quit && panel.is_help_open());
    // The keys are under the icons, inside the window, and keep the mouse.
    const Rectangle box = DeepPanel::help_box_rect(kWide);
    CHECK(box.y > DeepPanel::help_rect(kWide).y + DeepPanel::help_rect(kWide).height);
    CHECK(box.x > 0.0f && box.x + box.width <= static_cast<float>(kWide));
    CHECK(panel.handle(release(middle(box)), kWide).captures);

    // The panel closes the help, and the help the panel.
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    CHECK(panel.is_open() && !panel.is_help_open());
    (void)click(panel, help);
    CHECK(!panel.is_open() && panel.is_help_open());
    CHECK(click(panel, help).help);
    CHECK(!panel.is_help_open());
}

TEST_CASE(deep_panel_sliders_change_the_settings) {
    DeepSettings start;
    start.params.view.water_sigma = 0.06;
    DeepPanel panel(start);
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));

    // The water's slider is live: applied while dragging.
    const DeepPanelInput water = drag(panel, "water", 1.0f);
    CHECK(std::ranges::count(water.changed, DeepTarget::View) >= 1);
    CHECK_NEAR(panel.settings().params.view.water_sigma, 0.3, 1e-9);

    // The cells' waits for Apply: changed in the settings, not applied.
    CHECK(!panel.pending());
    const DeepPanelInput cells = drag(panel, "cells", 0.0f);
    CHECK(cells.changed.empty());
    CHECK_NEAR(panel.settings().params.pixels, 1.0, 1e-9);
    CHECK(panel.applied().params.pixels == DeepParams{}.pixels);
    CHECK(panel.pending());

    // The haze's is a log: its middle is the geometric mean of its ends.
    (void)drag(panel, "haze", 0.5f);
    CHECK_NEAR(panel.settings().params.view.air_m, std::sqrt(2'000.0 * 300'000.0), 0.03 * panel.settings().params.view.air_m);

    // So do the terrain's, and they make another ground.
    CHECK(procgen::same_ground(panel.settings().params.ground, panel.applied().params.ground));
    const DeepPanelInput relief = drag(panel, "relief's detail", 1.0f);
    CHECK(relief.changed.empty());
    CHECK_NEAR(panel.settings().params.ground.detail_amplitude_m, 2'000.0, 1e-9);
    CHECK(!procgen::same_ground(panel.settings().params.ground, panel.applied().params.ground));
}

TEST_CASE(deep_panel_apply_button_applies_what_waits) {
    DeepPanel panel(DeepSettings{});
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    // Nothing waits: the button does nothing.
    CHECK(!click(panel, middle(panel.apply_rect(kWide))).apply);
    // A live slider leaves nothing waiting either.
    (void)drag(panel, "water", 1.0f);
    CHECK(!panel.pending());
    CHECK(!click(panel, middle(panel.apply_rect(kWide))).apply);

    (void)drag(panel, "caves", 0.0f);
    CHECK(panel.pending());
    const DeepPanelInput applied = click(panel, middle(panel.apply_rect(kWide)));
    CHECK(applied.apply && applied.captures && !applied.save);
    // Until the app has made it again, it still waits.
    CHECK(panel.pending());
    // Made again as they were when Apply was clicked: what changed since
    // still waits.
    const DeepParams clicked = panel.settings().params;
    (void)drag(panel, "mountains", 0.0f);
    panel.mark_applied(clicked);
    CHECK(panel.pending());
    CHECK(panel.applied().params.ground.caves.depth_m == 0.0);
    panel.mark_applied();
    CHECK(!panel.pending());
    CHECK(panel.applied().params.ground.caves.depth_m == 0.0);
    // The two buttons side by side.
    CHECK(panel.save_rect(kWide).x > panel.apply_rect(kWide).x + panel.apply_rect(kWide).width);
    CHECK(panel.save_rect(kWide).y == panel.apply_rect(kWide).y);
}

TEST_CASE(deep_panel_stops_the_time_and_turns_rivers_off_at_the_left) {
    DeepPanel panel(DeepSettings{});
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    CHECK_NEAR(panel.settings().time_rate, 1.0, 1e-12);
    (void)drag(panel, "time", 0.0f);
    CHECK(panel.settings().time_rate == 0.0);
    (void)drag(panel, "time", 1.0f);
    CHECK_NEAR(panel.settings().time_rate, 10'000.0, 1e-6);

    (void)drag(panel, "rivers", 0.0f);
    CHECK(panel.settings().params.ground.rivers.min_discharge_m3s < 0.0);
}

TEST_CASE(deep_panel_exit_icon_asks_to_leave) {
    DeepPanel panel(DeepSettings{});
    const Rectangle exit = DeepPanel::exit_rect(kWide);
    const Rectangle icon = DeepPanel::icon_rect(kWide);
    // In the corner, right of the panel's icon, at the same height.
    CHECK(icon.x + icon.width < exit.x && exit.y == icon.y);
    CHECK(exit.x + exit.width <= static_cast<float>(kWide));
    const DeepPanelInput left = click(panel, middle(exit));
    CHECK(left.quit && left.captures && !left.toggled && !panel.is_open());
    CHECK(!click(panel, middle(icon)).quit);
}

TEST_CASE(deep_panel_music_switch_turns_over_with_a_click) {
    DeepPanel panel(DeepSettings{});
    CHECK(!panel.settings().music);  // off at the start
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    const auto row = panel.track_rect("music", kWide);
    CHECK(row.has_value());
    const DeepPanelInput on = click(panel, middle(row.value_or(Rectangle{})));
    CHECK(panel.settings().music && on.captures);
    CHECK(std::ranges::count(on.changed, DeepTarget::Music) == 1);
    // It is never waiting for Apply.
    CHECK(!panel.pending());
    (void)click(panel, middle(row.value_or(Rectangle{})));
    CHECK(!panel.settings().music);
    // N in the window.
    panel.set_music(true);
    CHECK(panel.settings().music && panel.applied().music);
}

TEST_CASE(deep_panel_sounds_switch_turns_over_with_a_click) {
    DeepPanel panel(DeepSettings{});
    CHECK(panel.settings().sounds);  // on at the start
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    const auto row = panel.track_rect("sounds", kWide);
    CHECK(row.has_value());
    const DeepPanelInput off = click(panel, middle(row.value_or(Rectangle{})));
    CHECK(!panel.settings().sounds && !panel.settings().music);
    CHECK(std::ranges::count(off.changed, DeepTarget::Sounds) == 1);
    CHECK(!panel.pending());
    // B in the window.
    panel.set_sounds(true);
    CHECK(panel.settings().sounds && panel.applied().sounds);
}

TEST_CASE(deep_panel_textures_switch_acts_at_once) {
    DeepPanel panel(DeepSettings{});
    CHECK(panel.settings().params.view.textures);  // on at the start
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    const auto row = panel.track_rect("textures", kWide);
    CHECK(row.has_value());
    const DeepPanelInput off = click(panel, middle(row.value_or(Rectangle{})));
    CHECK(!panel.settings().params.view.textures && off.captures);
    CHECK(std::ranges::count(off.changed, DeepTarget::View) == 1);
    CHECK(!panel.pending());  // never waiting for Apply, nor another ground
    CHECK(procgen::same_ground(panel.settings().params.ground, panel.applied().params.ground));
    (void)click(panel, middle(row.value_or(Rectangle{})));
    CHECK(panel.settings().params.view.textures);
}

TEST_CASE(deep_panel_fall_switch_acts_at_once) {
    DeepPanel panel(DeepSettings{});
    CHECK(panel.settings().params.view.fall_fades);  // on the grid at the start
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    const auto row = panel.track_rect("falls on the grid", kWide);
    CHECK(row.has_value());
    const DeepPanelInput off = click(panel, middle(row.value_or(Rectangle{})));
    CHECK(!panel.settings().params.view.fall_fades && off.captures);
    CHECK(std::ranges::count(off.changed, DeepTarget::View) == 1);
    CHECK(!panel.pending());
    // F in the window.
    panel.set_fall_fades(0.9, true);
    CHECK(panel.settings().params.view.fall_fades && panel.applied().params.view.fall_fades);
}

TEST_CASE(deep_panel_fall_switch_is_another_in_fine_cells) {
    DeepSettings settings;
    settings.params.ground.depth = 52;
    DeepPanel panel(settings);
    CHECK(!panel.settings().params.view.fades_in(0.08));  // smooth at the start
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    const auto row = panel.track_rect("falls on the grid", kWide);
    CHECK(row.has_value());
    (void)click(panel, middle(row.value_or(Rectangle{})));
    CHECK(panel.settings().params.view.fall_fades_fine && panel.settings().params.view.fall_fades);
    panel.set_fall_fades(0.08, false);
    CHECK(!panel.applied().params.view.fall_fades_fine && panel.applied().params.view.fall_fades);
}

TEST_CASE(deep_panel_cell_size_is_the_depth_of_the_ball) {
    DeepPanel panel(DeepSettings{});
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    // It waits for Apply, and makes another ground.
    const DeepPanelInput finest = drag(panel, "cell size", 1.0f);
    CHECK(finest.changed.empty() && panel.pending());
    CHECK(panel.settings().params.ground.depth == kMaxDeepDepth);
    CHECK(panel.applied().params.ground.depth == 45);
    CHECK(!procgen::same_ground(panel.settings().params.ground, panel.applied().params.ground));
    (void)drag(panel, "cell size", 0.0f);
    CHECK(panel.settings().params.ground.depth == 40);
    // The wheel goes a depth at a time.
    const Rectangle track = panel.track_rect("cell size", kWide).value_or(Rectangle{});
    (void)panel.handle({.position = middle(track), .wheel = 1.0f}, kWide);
    CHECK(panel.settings().params.ground.depth == 41);

    // Shown in metres, of the ball it is of.
    const auto shown = [](double ball_radius_m, double depth) {
        for (const DeepPanelSection& section : deep_panel_sections(0, ball_radius_m)) {
            for (const DeepSlider& sl : section.sliders) {
                if (sl.label == "cell size") return sl.format(depth);
            }
        }
        return std::string();
    };
    CHECK(shown(kEarthBallM, 45.0) == "0.90 m (45)");
    CHECK(shown(kEarthBallM, 47.0) == "0.45 m (47)");
    CHECK(shown(0.5 * kEarthBallM, 45.0) == "0.45 m (45)");
}

TEST_CASE(deep_panel_wheel_steps_a_slider) {
    DeepPanel panel(DeepSettings{});
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    const Rectangle track = panel.track_rect("caves", kWide).value_or(Rectangle{});
    const double before = panel.settings().params.ground.caves.depth_m;
    const DeepPanelInput up = panel.handle({.position = middle(track), .wheel = 1.0f}, kWide);
    CHECK(up.captures);
    CHECK_NEAR(panel.settings().params.ground.caves.depth_m, before + 10.0, 1e-9);
}

TEST_CASE(deep_panel_save_button_asks_to_save_what_it_has) {
    DeepPanel panel(DeepSettings{});
    // Closed, the button is not there.
    CHECK(!click(panel, middle(panel.save_rect(kWide))).save);
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    (void)drag(panel, "water", 0.0f);
    const DeepPanelInput saved = click(panel, middle(panel.save_rect(kWide)));
    CHECK(saved.save && saved.captures && panel.is_open());

    // What it has is written as the parameter file reads it back.
    procgen::PlanetConfig planet;
    std::stringstream file;
    save_parameters(planet, panel.settings().params, file);
    DeepParams read;
    load_parameters(planet, read, file);
    CHECK_NEAR(read.view.water_sigma, 0.005, 1e-9);

    // The status line makes room for itself.
    const float height = panel.panel_rect(kWide).height;
    panel.set_status("saved planet.params");
    CHECK(panel.panel_rect(kWide).height > height);
}

TEST_CASE(deep_camera_switch_goes_to_each_camera) {
    DeepCameraControls controls;
    const DeepCameraView surface{};
    const Rectangle box = DeepCameraControls::box_rect(surface);
    CHECK(box.x < 100.0f && box.y < 100.0f);  // top left
    for (const DeepCameraMode mode : {DeepCameraMode::Isometric, DeepCameraMode::Orbit}) {
        const Vector2 at = middle(DeepCameraControls::mode_rect(mode));
        CHECK(CheckCollisionPointRec(at, box));
        const DeepCameraInput down = controls.handle(press(at), surface);
        CHECK(down.mode == mode && down.captures && !down.height_m && !down.zoom);
        (void)controls.handle(release(at), surface);
    }
    // On the one in use: nothing.
    const Vector2 used = middle(DeepCameraControls::mode_rect(DeepCameraMode::Surface));
    const DeepCameraInput same = controls.handle(press(used), surface);
    CHECK(!same.mode && same.captures);
    (void)controls.handle(release(used), surface);
    // Away from it, the world keeps the mouse.
    CHECK(!controls.handle(press({600.0f, 500.0f}), surface).captures);
}

TEST_CASE(deep_camera_zoom_on_the_surface_is_the_binoculars) {
    DeepCameraControls controls;
    const DeepCameraView surface{.zoom = 1.0, .most_zoom = 60.0};
    const Rectangle t = DeepCameraControls::zoom_track();
    CHECK(CheckCollisionPointRec(middle(t), DeepCameraControls::box_rect(surface)));
    // None at the left, the most at the right, on a log scale.
    CHECK_NEAR(DeepCameraControls::position(surface), 0.0, 1e-12);
    CHECK_NEAR(DeepCameraControls::zoom_at(0.5, surface), std::sqrt(60.0), 1e-9);
    CHECK_NEAR(DeepCameraControls::zoom_at(DeepCameraControls::binoculars_of(7.0, surface), surface), 7.0, 1e-9);
    const DeepCameraInput pressed = controls.handle(press(middle(t)), surface);
    CHECK(pressed.zoom && !pressed.height_m && pressed.captures);
    CHECK_NEAR(*pressed.zoom, std::sqrt(60.0), 0.05);
    const Vector2 right{t.x + t.width, t.y + t.height * 0.5f};
    const DeepCameraInput dragged = controls.handle(hold(right), surface);
    CHECK(dragged.zoom && std::abs(*dragged.zoom - 60.0) < 1e-6);
    (void)controls.handle(release(right), surface);
    // The wheel over it: more.
    const DeepCameraInput wheel = controls.handle({.position = middle(t), .wheel = 1.0f}, surface);
    CHECK(wheel.zoom && *wheel.zoom > 1.0);
}

TEST_CASE(deep_camera_zoom_sets_the_orbits_height) {
    DeepCameraControls controls;
    const DeepCameraView orbit{.mode = DeepCameraMode::Orbit, .height_m = 1e7, .least_m = 4e4, .most_m = 1.2e8};
    // Nearer to the right, on a log scale.
    CHECK_NEAR(DeepCameraControls::zoom_of(orbit.most_m, orbit), 0.0, 1e-12);
    CHECK_NEAR(DeepCameraControls::zoom_of(orbit.least_m, orbit), 1.0, 1e-12);
    CHECK_NEAR(DeepCameraControls::height_of(0.5, orbit), std::sqrt(orbit.least_m * orbit.most_m), 1.0);
    CHECK_NEAR(DeepCameraControls::height_of(DeepCameraControls::zoom_of(3e6, orbit), orbit), 3e6, 1e-3);

    const Rectangle t = DeepCameraControls::zoom_track();
    const Vector2 right{t.x + t.width, t.y + t.height * 0.5f};
    const DeepCameraInput pressed = controls.handle(press(middle(t)), orbit);
    CHECK(pressed.height_m && pressed.captures && !pressed.mode);
    const DeepCameraInput dragged = controls.handle(hold(right), orbit);
    CHECK(dragged.height_m && std::abs(*dragged.height_m - orbit.least_m) < 1.0);
    (void)controls.handle(release(right), orbit);
    // The wheel over it: nearer.
    const DeepCameraInput wheel = controls.handle({.position = middle(t), .wheel = 1.0f}, orbit);
    CHECK(wheel.height_m && *wheel.height_m < orbit.height_m);
}

TEST_CASE(deep_panel_limits_the_frames_at_once) {
    DeepPanel panel(DeepSettings{});
    CHECK(panel.settings().params.max_fps == 60.0);  // by default
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    // The screen's own at the left end, 240 at the right.
    const DeepPanelInput left = drag(panel, "at most", 0.0f);
    CHECK(panel.settings().params.max_fps == 0.0);
    CHECK(std::ranges::count(left.changed, DeepTarget::Frames) >= 1);
    (void)drag(panel, "at most", 1.0f);
    CHECK(panel.settings().params.max_fps == 240.0);
    CHECK(!panel.pending());  // never waiting for Apply
    // The panel, with it, still fits in the window.
    const Rectangle all = panel.panel_rect(kWide);
    CHECK(all.y + all.height <= 860.0f);
}

TEST_CASE(deep_panel_shows_the_frames_as_the_screen_paces_them) {
    const auto slider = [](int screen_hz) {
        for (const DeepPanelSection& section : deep_panel_sections(screen_hz)) {
            for (const DeepSlider& sl : section.sliders) {
                if (sl.label == "at most") return sl;
            }
        }
        return DeepSlider{};
    };
    const DeepSlider on_144 = slider(144);
    CHECK(on_144.format(60.0) == "72 a second, 1 in 2");
    CHECK(on_144.format(on_144.min) == "144 a second, every refresh");  // the screen's
    CHECK(slider(0).format(60.0) == "60 a second");                       // of unknown refresh
    // Told the screen's refresh, the panel's slider says so too, and its
    // value stays as asked.
    DeepPanel panel(DeepSettings{});
    panel.set_screen_hz(144);
    CHECK(panel.settings().params.max_fps == 60.0);
}

TEST_CASE(deep_panel_chooses_among_the_themes) {
    // The one it starts with, a folder elsewhere, is one more.
    DeepSettings settings;
    settings.params.view.theme = "../far/pastel/";
    DeepPanel panel(settings, kEarthBallM, {"autumn", "winter"});
    (void)click(panel, middle(DeepPanel::icon_rect(kWide)));
    const auto step = [&](float wheel) {
        const Rectangle track = panel.track_rect("theme", kWide).value_or(Rectangle{});
        return panel.handle({.position = middle(track), .wheel = wheel}, kWide);
    };
    CHECK(step(1.0f).changed.empty());  // the last
    CHECK(panel.settings().params.view.theme == "../far/pastel/");
    CHECK(step(-1.0f).changed == std::vector<DeepTarget>{DeepTarget::Theme});
    CHECK(panel.settings().params.view.theme == "winter" && !panel.pending());
    (void)step(-1.0f);
    (void)step(-1.0f);
    CHECK(panel.settings().params.view.theme == "default");
    panel.set_theme("autumn");
    (void)step(1.0f);
    CHECK(panel.settings().params.view.theme == "winter");
    // Told the screen's refresh, it has them still.
    panel.set_screen_hz(144);
    (void)step(1.0f);
    CHECK(panel.settings().params.view.theme == "../far/pastel/");
}
