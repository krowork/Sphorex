// Tests for the viewer's status panel (no window or GPU required).
#include "panel.hpp"
#include "parameter_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

int g_failures = 0;

#define EXPECT(cond)                                                                   \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::cerr << "  FAIL " << __FILE__ << ':' << __LINE__ << ": " #cond "\n"; \
        }                                                                              \
    } while (0)

constexpr int kWide = 1360;
constexpr int kTall = 100'000;  // a window where every section fits

const Scene& planet_scene() {
    static const Scene scene = [] {
        ViewSettings s;
        s.planet = true;
        apply_planet_grid_defaults(s);
        s.depth = 3;
        s.config.climate.grid_depth = 2;
        return build_scene(s);
    }();
    return scene;
}

PanelView view_of(const Scene& scene) { return {.settings = scene.settings, .scene = scene}; }

/// The middle of a slider's height, at a share of its track.
Vector2 on_slider(const StatusPanel& panel, const std::string& label, float share) {
    for (const Slider& sl : panel.contents().sliders) {
        if (sl.label != label) continue;
        return {std::lerp(sl.place.track_x0, sl.place.track_x1, share), sl.place.rect.y + 10.0f};
    }
    std::cerr << "  no slider " << label << '\n';
    ++g_failures;
    return {};
}

Vector2 on_header(const StatusPanel& panel, Section id) {
    const std::vector<PanelRow>& rows = panel.contents().rows;
    const auto row = std::ranges::find(rows, static_cast<int>(id), &PanelRow::section);
    EXPECT(row != rows.end());
    return {kPanelX + 20.0f, panel_row_rect(static_cast<std::size_t>(row - rows.begin())).y + 10.0f};
}

PanelMouse press(Vector2 at) { return {.position = at, .pressed = true, .down = true}; }
PanelMouse hold(Vector2 at) { return {.position = at, .down = true}; }
PanelMouse release(Vector2 at) { return {.position = at}; }

void test_sliders() {
    const Scene scene = build_scene(ViewSettings{});
    StatusPanel panel;
    panel.fit(view_of(scene), kWide, kTall);

    // Applied on release, snapped to the steps, and once.
    const Vector2 from = on_slider(panel, "depth n", 0.2f);
    const Vector2 to = on_slider(panel, "depth n", 0.5f);
    EXPECT(panel.handle(press(from)).slides.empty());
    EXPECT(panel.captures_mouse());
    EXPECT(panel.handle(hold(to)).slides.empty());
    const PanelInput dropped = panel.handle(release(to));
    EXPECT(dropped.slides.size() == 1u);
    EXPECT(!panel.captures_mouse());
    if (!dropped.slides.empty()) {
        ViewSettings s = scene.settings;
        dropped.slides[0].slider.set(s, dropped.slides[0].value);
        EXPECT(s.depth == kMaxDepth / 2);
    }
    EXPECT(panel.handle(release(to)).slides.empty());

    // A live one is applied while dragging, and not again on release.
    const Vector2 far = on_slider(panel, "explode", 0.5f);
    const PanelInput live = panel.handle(press(far));
    EXPECT(live.slides.size() == 1u && live.slides[0].value == 1.5);
    EXPECT(panel.handle(hold(far)).slides.empty());
    EXPECT(panel.handle(release(far)).slides.empty());

    // The wheel moves one step, and is the panel's anywhere on it.
    const PanelInput step = panel.handle({.position = from, .wheel = 1.0f});
    EXPECT(step.used_wheel);
    EXPECT(step.slides.size() == 1u && step.slides[0].value == scene.settings.depth + 1);
    EXPECT(panel.handle({.position = on_header(panel, Section::Help), .wheel = 1.0f}).used_wheel);
    EXPECT(!panel.handle({.position = {900.0f, 400.0f}, .wheel = 1.0f}).used_wheel);

    // The zoom does not touch the scene.
    const PanelInput zoom = panel.handle(press(on_slider(panel, "zoom", 0.5f)));
    EXPECT(zoom.slides.size() == 1u && zoom.slides[0].slider.target == Slider::Target::Zoom);
}

void test_bar() {
    // Without a star there is only the zoom.
    const Scene grid = build_scene(ViewSettings{});
    StatusPanel panel;
    panel.fit(view_of(grid), kWide, 860);
    const auto on_bar = [](const StatusPanel& p) {
        return std::ranges::count_if(p.contents().sliders, [](const Slider& sl) { return sl.place.on_bar; });
    };
    EXPECT(on_bar(panel) == 1);

    // Centred at the bottom of the window, under the panel.
    const PanelView view = view_of(planet_scene());
    StatusPanel planet;
    planet.fit(view, kWide, 860);
    EXPECT(on_bar(planet) == 2);
    const Rectangle bar = planet.contents().bar;
    EXPECT(std::abs(bar.x + bar.width * 0.5f - kWide * 0.5f) <= 1.0f);
    EXPECT(bar.y + bar.height == 860.0f - kMargin);
    EXPECT(panel_row_rect(planet.contents().rows.size()).y <= bar.y);

    const PanelInput speed = planet.handle(press(on_slider(planet, "time speed", 0.2f)));
    EXPECT(speed.slides.size() == 1u && speed.slides[0].slider.target == Slider::Target::TimeSpeed);
    EXPECT(speed.slides.size() == 1u && speed.slides[0].value == 20.0);
    EXPECT(planet.captures_mouse());
    (void)planet.handle(release({900.0f, 400.0f}));

    // The switch of the camera, only with a planet.
    const auto camera_switch = [](const StatusPanel& p) {
        return std::ranges::find(p.contents().switches, Toggle::SurfaceCamera, &Switch::id);
    };
    EXPECT(camera_switch(panel) == panel.contents().switches.end());
    const auto sw = camera_switch(planet);
    EXPECT(sw != planet.contents().switches.end() && !sw->on);
    const PanelInput flip = planet.handle(press({sw->rect.x + 5.0f, sw->rect.y + 10.0f}));
    EXPECT(flip.flip && flip.flip->id == Toggle::SurfaceCamera);
    (void)planet.handle(release({900.0f, 400.0f}));

    // Over a panel taller than the window, the mouse is the bar's.
    planet.fit(view, kWide, 200);
    EXPECT(planet.handle(press(on_slider(planet, "zoom", 0.5f))).slides.size() == 1u);
}

void test_switches() {
    const Scene scene = build_scene(ViewSettings{});
    StatusPanel panel;
    panel.fit(view_of(scene), kWide, kTall);
    int octants = 0;
    for (const Switch& sw : panel.contents().switches) {
        const PanelInput in = panel.handle(press({sw.rect.x + 5.0f, sw.rect.y + 10.0f}));
        EXPECT(in.flip && in.flip->id == sw.id && in.flip->arg == sw.arg);
        if (sw.id == Toggle::Octant) EXPECT(sw.arg == octants++);
    }
    EXPECT(octants == 8);

    // A press off the panel is not its own.
    StatusPanel other;
    other.fit(view_of(scene), kWide, kTall);
    EXPECT(!other.handle(press({900.0f, 400.0f})).flip);
    EXPECT(!other.captures_mouse());
}

void test_sections() {
    const PanelView view = view_of(planet_scene());
    StatusPanel panel;
    panel.fit(view, kWide, kTall);
    for (int id = 0; id <= static_cast<int>(Section::Help); ++id) {
        const auto section = static_cast<Section>(id);
        const bool open = panel.section_open(section);
        const std::size_t rows = panel.contents().rows.size();
        EXPECT(!panel.handle(press(on_header(panel, section))).flip);
        panel.fit(view, kWide, kTall);
        EXPECT(panel.section_open(section) != open);
        EXPECT(open ? panel.contents().rows.size() < rows : panel.contents().rows.size() > rows);
        if (open) {
            (void)panel.handle(press(on_header(panel, section)));
            panel.fit(view, kWide, kTall);
        }
    }
    // With all of them open, a slider is found by its label: no two alike.
    std::set<std::string> labels;
    for (const Slider& sl : panel.contents().sliders) {
        EXPECT(labels.insert(sl.label).second);
        EXPECT(sl.min < sl.max);
        EXPECT(!sl.format(sl.value).empty());
    }
    EXPECT(labels.size() > 100u);

    // Those of the surface camera only change the display, while dragging.
    const PanelInput haze = panel.handle(press(on_slider(panel, "haze", 0.0f)));
    EXPECT(haze.slides.size() == 1u && haze.slides[0].slider.target == Slider::Target::Display);
    if (!haze.slides.empty()) {
        DisplayOptions display;
        haze.slides[0].slider.set_display(display, haze.slides[0].value);
        EXPECT(display.air.haze == 0.0);
    }
    (void)panel.handle(release({900.0f, 400.0f}));

    // What they can be set to, a parameter file keeps.
    for (const Slider& sl : panel.contents().sliders) {
        if (sl.target != Slider::Target::Display) continue;
        for (const double v : {sl.min, sl.max}) {
            DisplayOptions display;
            sl.set_display(display, v);
            std::stringstream file;
            save_parameters(view.settings, display, file);
            const std::string saved = file.str();
            ViewSettings settings;
            DisplayOptions read;
            load_parameters(settings, read, file);
            std::ostringstream again;
            save_parameters(settings, read, again);
            EXPECT(again.str() == saved);
        }
    }

    // In a lower window the sections opened longest ago fold.
    constexpr int kWindow = 860;
    panel.fit(view, kWide, kWindow);
    EXPECT(panel.section_open(Section::Help));
    EXPECT(!panel.section_open(Section::Tectonics));
    const std::size_t rows = panel.contents().rows.size();
    EXPECT(panel_row_rect(rows).y <= panel.contents().bar.y);
}

}  // namespace

int main() {
    test_sliders();
    test_bar();
    test_switches();
    test_sections();
    if (g_failures == 0) {
        std::cout << "viewer panel tests passed\n";
        return EXIT_SUCCESS;
    }
    std::cout << g_failures << " viewer panel check(s) failed\n";
    return EXIT_FAILURE;
}
