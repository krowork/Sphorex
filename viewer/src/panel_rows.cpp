// The rows of the status panel, section by section, and the bar of the view.
#include "panel_rows.hpp"

#include "camera.hpp"
#include "clock.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::viewer::rows {

void add_view_rows(PanelBuilder& b, const PanelView& view) {
    const ViewSettings& s = view.settings;
    using V = ViewSettings;
    char title[64];
    std::snprintf(title, sizeof title, "SPHOREX VIEWER                       %d fps", GetFPS());
    b.header(Section::View, title);
    b.param("depth n", 0, kMaxDepth, 1, in_view, &V::depth, fixed("%.0f"));
    b.param("shells M", 1, double(kMaxShells), 1, in_view, &V::num_shells, fixed("%.0f"));
    b.labelled("radial mode");
    b.sw(Toggle::RadialMode, s.radial_mode == RadialMode::Linear, to_string(RadialMode::ConstantVolume), 0, false,
         kSwitchX, to_string(RadialMode::Linear));
    b.param(s.planet ? "relief r_min" : "r_min", s.planet ? 0.3 : 0.0, 0.95, 0.01, in_view, &V::r_min,
            fixed("%.2f"));
    b.text(kDim, "cells          48 x 2^%d x %u = %zu", s.depth, s.num_shells, view.scene.total_cells);
    b.text(kDim, "visible        %zu cells, %zu tris", view.scene.cells.size(), view.scene.triangle_count());
    b.param("tessellation", 1, 8, 1, in_view, &V::tessellation, fixed("%.0f"));
    if (view.scene.tessellation_used < s.tessellation) {
        b.text(kAccent, "drawn at %d: more would not show or fit", view.scene.tessellation_used);
    }
    b.slider(live(field_slider(s, "explode", 0, 3, 0.05, in_view, &V::explode, fixed("%.2f"))));
    b.slider(live(field_slider(s, "shrink", 0.05, 1, 0.05, in_view, &V::shrink, fixed("%.2f"))));
    b.text(kText, "colour         %s  [C K P]", to_string(s.color_mode));
    b.labelled("octants");
    for (int o = 0; o < 8; ++o) {
        b.sw(Toggle::Octant, ((s.octant_mask >> o) & 1u) != 0, std::string(1, static_cast<char>('1' + o)), o, true,
             o == 0 ? kSwitchX : -1.0f);
    }
    b.sw(Toggle::AllOctants, s.octant_mask == 0xFF, "all", 0, false, b.next_x() + 6.0f);
    b.text(kText, "cut            %s  [H]", to_string(s.cut));
    b.slider(live(field_slider(s, "shell filter", -1, double(s.num_shells) - 1, 1, in_view, &V::shell_filter,
                               [](double v) { return v < 0 ? std::string("all") : "only " + fmt("%.0f", v); })));
    b.labelled("show");
    b.sw(Toggle::Edges, view.display.edges, "edges", 0, false, kSwitchX - 60.0f);
    b.sw(Toggle::Faces, view.display.faces, "faces");
    b.sw(Toggle::Poles, view.display.poles, "poles");
    if (view.edges_hidden && view.display.edges) b.text(kAccent, "edges hidden: too many segments");
    if (view.gpus.size() > 1) {
        b.labelled("GPU (restarts)");
        for (std::size_t i = 0; i < view.gpus.size(); ++i) {
            b.sw(Toggle::Gpu, static_cast<int>(i) == view.gpu, view.gpus[i], static_cast<int>(i), false,
                 i == 0 ? kSwitchX : -1.0f);
        }
    }
}

void add_help_rows(PanelBuilder& b, const PanelView& view) {
    b.header(Section::Help, "HELP");
    b.text(kDim, "sliders: drag, or mouse wheel for one step");
    b.text(kDim, "switches: click   colour [C K P], cut [H]");
    b.text(kDim, "F5 save planet.params, F12 screenshot");
    if (view.settings.planet) b.text(kDim, "T stop / restart the time");
    b.text(kDim, "mouse: L-drag/R-drag rotate, wheel zoom (orbit)");
    b.text(kDim, "click: select cell (empty = clear)");
    if (view.settings.planet) b.text(kDim, "click from orbit: also stand on the cell");
    b.text(kDim, "arrows rotate, PgUp/PgDn zoom");
    b.text(kDim, "Space reset camera, Backspace unselect, Esc quit");
    if (view.settings.planet) b.text(kDim, "M follow the moon (orbit: beside the planet)");
    if (view.settings.planet) b.text(kDim, "N music of the seasons (assets/music) on / off");
    if (view.settings.planet) b.text(kDim, "surface: WASD walk, Shift run, Space jump, wheel zoom, Esc orbit");
    b.text(kDim, "headers: click to fold / unfold a section");
}

}  // namespace sphorex::viewer::rows

namespace sphorex::viewer {

using namespace rows;

PanelRows build_panel_rows(const PanelView& view, const std::vector<Section>& open) {
    PanelRows out;
    PanelBuilder b(view.settings, open, out);
    const Scene& scene = view.scene;
    add_view_rows(b, view);
    if (view.settings.planet && scene.planet) {
        add_planet_rows(b, view);
        add_tectonics_rows(b, view);
        add_relief_rows(b);
        if (scene.star_system) add_star_rows(b, view, *scene.star_system);
        if (scene.star_system) add_moon_rows(b, view, scene);
        if (scene.climate) add_climate_rows(b, view, scene.climate.map());
        if (scene.climate) add_ice_age_rows(b, view);
        if (scene.climate) add_weather_rows(b, view, scene.climate.map(), scene.climate.precipitation());
        if (const surface::Rivers* rv = scene.rivers.get()) add_river_rows(b, view, *rv);
        if (scene.star_system) add_surface_rows(b, view);
    } else {
        b.header(Section::Planet, "PLANET");
        b.sw(Toggle::Planet, false, "off", 0, false, kSwitchX);
    }
    add_help_rows(b, view);
    return out;
}

int bar_height(const PanelView& view) {
    return view.settings.planet && view.scene.star_system ? kBarHeight + kLineHeight : kBarHeight;
}

void add_control_bar(PanelRows& out, const PanelView& view, int screen_width, int screen_height) {
    constexpr float kTrack = 150.0f;
    constexpr float kPadding = 12.0f;
    constexpr float kGap = 24.0f;  // between the sliders
    struct Item {
        Slider slider;
        float label_width;
        float value_width;  // room for the longest value, so that nothing moves
    };
    std::vector<Item> items;
    items.push_back({{"zoom", 0, 100, 0.5, view.zoom_percent, true,
                      [](double v) {
                          OrbitCamera c;
                          c.set_zoom_percent(v);
                          return fmt("%.0f%%", v) + fmt("  (distance %.2f)", static_cast<double>(c.distance));
                      },
                      [](ViewSettings&, double) {}, Slider::Target::Zoom},
                     60.0f, 215.0f});
    if (view.settings.planet && view.scene.star_system) {
        items.push_back({{"time speed", 0, TimeSpeed::kMaxPosition, 1, view.time_speed, true,
                          [](double v) { return TimeSpeed::format(v); }, [](ViewSettings&, double) {},
                          Slider::Target::TimeSpeed},
                         112.0f, 125.0f});
    }

    // The switch of the camera, before them: the bar is only seen from orbit.
    Switch camera{Toggle::SurfaceCamera, 0, false, "orbit", false, {}, "surface camera", true};
    const bool has_camera = view.settings.planet && view.scene.planet;
    const float camera_width = static_cast<float>(kPillWidth + 6 + MeasureText("orbit / surface camera", kFontSize) + 8);

    // And that of the constellations, over the far stars, which come with the planet.
    Switch stars{Toggle::Constellations, 0, view.display.constellations, "constellations", false, {}, {}, true};
    const float stars_width = static_cast<float>(kPillWidth + 6 + MeasureText("constellations", kFontSize) + 8);

    // Over them, the calendar and the switch of the music.
    const bool has_calendar = view.settings.planet && view.scene.star_system;
    Switch music{Toggle::Music, 0, view.display.music, "music", false, {}, {}, true};
    const float music_width = static_cast<float>(kPillWidth + 6 + MeasureText("music", kFontSize) + 8);
    if (has_calendar) out.calendar = format_calendar(calendar_date(*view.scene.star_system, view.time_days, view.place));
    // Room for the longest date, so that the bar does not change its width.
    const float calendar_width =
        has_calendar ? static_cast<float>(MeasureText("year 0000   month 12, day 30   00:00   autumn (north)   at 90.0 N, 180.0 W", kFontSize))
                     : 0.0f;

    float width = 2.0f * kPadding + kGap * static_cast<float>(items.size() - 1);
    if (has_camera) width += camera_width + stars_width + 2.0f * kGap;
    for (const Item& item : items) width += item.label_width + kTrack + item.value_width;
    if (has_calendar) width = std::max(width, 2.0f * kPadding + calendar_width + kGap + music_width);
    const int height = bar_height(view);
    out.bar = {std::max(0.0f, std::floor((static_cast<float>(screen_width) - width) * 0.5f)),
               static_cast<float>(screen_height - kMargin - height), width, static_cast<float>(height)};
    float x = out.bar.x + kPadding;
    if (has_calendar) {
        out.calendar_at = {x, out.bar.y + 8.0f};
        music.rect = {out.bar.x + width - kPadding - music_width, out.bar.y + 8.0f, music_width,
                      static_cast<float>(kLineHeight)};
        out.switches.push_back(std::move(music));
    }
    // The controls, on the last line.
    const float line = out.bar.y + static_cast<float>(height - kBarHeight) + 8.0f;
    if (has_camera) {
        camera.rect = {x, line, camera_width, static_cast<float>(kLineHeight)};
        out.switches.push_back(std::move(camera));
        x += camera_width + kGap;
        stars.rect = {x, line, stars_width, static_cast<float>(kLineHeight)};
        out.switches.push_back(std::move(stars));
        x += stars_width + kGap;
    }
    for (Item& item : items) {
        const float w = item.label_width + kTrack + item.value_width;
        const float track = x + item.label_width;
        item.slider.place = {{x, line, w, static_cast<float>(kLineHeight)}, track, track + kTrack, true};
        out.sliders.push_back(std::move(item.slider));
        x += w + kGap;
    }
}

}  // namespace sphorex::viewer
