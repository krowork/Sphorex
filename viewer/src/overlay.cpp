#include "overlay.hpp"

#include "raylib_convert.hpp"
#include "renderer.hpp"
#include "scene_colors.hpp"
#include "scene_pick.hpp"
#include "ui.hpp"

#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

namespace sphorex::viewer {

void draw_star(const Vec3& dir, const Vec3& eye, double distance, double angle, bool show_star,
               double planet_radius, double subsolar) {
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    const Vector3 p = to_rl(eye + dir * distance);
    // Daily path: the star's declination barely changes within one day.
    const double z = dir.z * distance;
    const double rho = std::sqrt(std::max(0.0, 1.0 - dir.z * dir.z)) * distance;
    std::vector<Vec3> path;
    constexpr int kSegments = 96;
    for (int i = 0; i < kSegments; i += 2) {  // dashed
        const double a0 = 2.0 * kPi * i / kSegments;
        const double a1 = 2.0 * kPi * (i + 1) / kSegments;
        path.push_back(eye + Vec3{rho * std::cos(a0), rho * std::sin(a0), z});
        path.push_back(eye + Vec3{rho * std::cos(a1), rho * std::sin(a1), z});
    }
    draw_segments(path, show_star ? Color{255, 210, 90, 110} : Color{255, 210, 90, 200});
    if (show_star) {
        const auto radius = static_cast<float>(distance * std::tan(angle));
        DrawSphere(p, radius, {255, 236, 160, 255});
        // Its glare, as the eye sees around a bright light: not its size.
        DrawSphereWires(p, 3.0f * radius, 8, 12, {255, 210, 90, 70});
        if (subsolar > 0.0) {
            const float opacity = static_cast<float>(subsolar);
            const Vector3 sub = to_rl(dir * (planet_radius * 1.01));
            DrawLine3D(sub, p, Fade({255, 210, 90, 255}, opacity * 70.0f / 255.0f));
            DrawSphere(sub, 0.012f * static_cast<float>(planet_radius), Fade({255, 236, 160, 255}, opacity));
        }
    }
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

void draw_moon_orbit(const std::vector<Vec3>& orbit_km, double km, double opacity) {
    if (opacity <= 0.0) return;
    std::vector<Vec3> path;
    for (std::size_t i = 0; i + 1 < orbit_km.size(); i += 2) {  // dashed
        path.push_back(orbit_km[i] * km);
        path.push_back(orbit_km[i + 1] * km);
    }
    draw_segments(path, Fade({200, 210, 225, 255}, static_cast<float>(opacity) * 90.0f / 255.0f));
}

void draw_moon_label(const Vec3& centre, double radius, double planet_radius, const Camera3D& cam,
                     const std::string& text) {
    const Vec3 eye = from_rl(cam.position);
    const Vec3 way = centre - eye;
    const double far = way.length();
    if (dot(way, from_rl(cam.target) - eye) <= 0.0) return;  // behind the camera
    // Hidden behind the planet: the line of sight meets it before the moon.
    const Vec3 dir = way / far;
    const double along = -dot(eye, dir);
    const double miss = (eye + dir * along).length();
    if (miss < planet_radius && along > 0.0 && along < far) return;
    const Vector2 at = GetWorldToScreen(to_rl(centre), cam);
    const double pixels = std::tan(std::asin(std::min(radius / far, 1.0))) /
                          std::tan(0.5 * static_cast<double>(cam.fovy) * kPi / 180.0) * 0.5 * GetScreenHeight();
    const float ring = static_cast<float>(pixels) + 7.0f;
    const Color c{200, 210, 225, 150};
    DrawCircleLinesV(at, ring, c);
    // Its lines centred under the ring, clear of the panels on both sides.
    int y = static_cast<int>(at.y + ring) + 4;
    std::size_t from = 0;
    while (from <= text.size()) {
        const std::size_t end = std::min(text.find('\n', from), text.size());
        const std::string line = text.substr(from, end - from);
        DrawText(line.c_str(), static_cast<int>(at.x) - MeasureText(line.c_str(), 18) / 2, y, 18, c);
        y += 20;
        from = end + 1;
    }
}

namespace {

constexpr Color kNorth{230, 90, 80, 255};
constexpr Color kSouth{90, 150, 255, 255};

}  // namespace

void draw_poles_3d(const ViewSettings& settings) {
    // The spin axis is +z: out of the north pole and the south pole.
    const float l = static_cast<float>(settings.radius * 1.45 + settings.explode * settings.radius);
    DrawLine3D({0, 0, 0}, {0, 0, l}, kNorth);
    DrawLine3D({0, 0, 0}, {0, 0, -l}, kSouth);
}

void draw_pole_labels(const ViewSettings& settings, const Camera3D& cam) {
    const double l = settings.radius * 1.5 + settings.explode * settings.radius;
    const Vec3 eye = from_rl(cam.position);
    const Vec3 ahead = from_rl(cam.target) - eye;
    const struct { Vec3 p; const char* name; Color c; } poles[] = {
        {{0.0, 0.0, l}, "N", kNorth},
        {{0.0, 0.0, -l}, "S", kSouth},
    };
    for (const auto& pole : poles) {
        const Vec3 way = pole.p - eye;
        if (dot(way, ahead) <= 0.0) continue;  // behind the camera
        // Hidden behind the planet: the line of sight meets it before the label.
        const double far = way.length();
        const Vec3 dir = way / far;
        const double along = -dot(eye, dir);
        if ((eye + dir * along).length() < settings.radius && along > 0.0 && along < far) continue;
        const Vector2 s = GetWorldToScreen(to_rl(pole.p), cam);
        DrawText(pole.name, static_cast<int>(s.x) - 6, static_cast<int>(s.y) - 9, 20, pole.c);
    }
}

void draw_cell_panel(const Scene& scene, const SceneCell& cell, bool is_selected, bool ok) {
    const std::vector<std::string> lines = describe_cell(cell, scene);
    const int w = 560;
    const int h = static_cast<int>(lines.size() + 2) * kLineHeight + 16;
    const int x = GetScreenWidth() - w - 10;
    draw_panel_box(x, 10, w, h);
    int y = 18;
    draw_text_line(is_selected ? "SELECTED CELL" : "HOVERED CELL  (click to select)", x + 10, y,
              is_selected ? kSelected : kHover);
    for (const std::string& line : lines) {
        if (line.starts_with("biome")) {  // with its colour after the name
            const Rgba c = biome_color(scene.models.biomes->kind(cell.column));
            DrawRectangle(x + 10 + MeasureText(line.c_str(), kFontSize) + 10, y, 42, kLineHeight - 5, {c.r, c.g, c.b, 255});
        }
        draw_text_line(line, x + 10, y);
    }
    draw_text_line(ok ? "core check   point_to_cell(hit) == id  OK" : "core check   point_to_cell(hit) MISMATCH",
              x + 10, y, ok ? Color{120, 220, 130, 255} : Color{255, 90, 90, 255});
}

void draw_rain_legend(const Scene& scene, int bottom) {
    const ColorMode mode = scene.settings.color_mode;
    if ((mode != ColorMode::Rain && mode != ColorMode::RainYear) || !scene.models.climate) return;
    const bool now = mode == ColorMode::Rain;
    static constexpr double kStops[] = {0.0, 0.4, 1.0, 2.0, 4.0, 8.0};  // mm per day
    constexpr int kSwatch = 46;
    const int w = 150 + 6 * kSwatch;
    const int h = (now ? 5 : 4) * kLineHeight + 16;
    const int x = GetScreenWidth() - w - 10;
    const int y0 = bottom - h - 10;
    draw_panel_box(x, y0, w, h);
    int y = y0 + 8;
    draw_text_line(now ? "PRECIPITATION NOW  (mm/day)" : "PRECIPITATION PER YEAR  (m)", x + 10, y, kAccent);
    auto swatches = [&](const char* label, bool water, bool numbers) {
        DrawText(label, x + 10, y, kFontSize, kText);
        for (int s = 0; s < 6; ++s) {
            const Rgba c = rain_color(kStops[s], water);
            const int sx = x + 140 + s * kSwatch;
            DrawRectangle(sx, y, kSwatch - 4, kLineHeight - 5, {c.r, c.g, c.b, 255});
            if (numbers) {
                const double v = now ? kStops[s] : kStops[s] * scene.models.climate.map().year_days() / 1000.0;
                char buf[16];
                std::snprintf(buf, sizeof buf, now ? "%.1f" : "%.2f", v);
                DrawText(buf, sx, y + kLineHeight, kFontSize - 2, kDim);
            }
        }
        y += kLineHeight;
    };
    swatches("land", false, false);
    swatches("sea", true, true);
    y += kLineHeight;
    if (now) {
        DrawText("snow", x + 10, y, kFontSize, kText);
        DrawRectangle(x + 140, y, kSwatch - 4, kLineHeight - 5, {kSnowColor.r, kSnowColor.g, kSnowColor.b, 255});
        DrawText("falling below 0 C", x + 140 + kSwatch + 6, y, kFontSize, kDim);
    }
}

void draw_hint(const char* text) {
    const int w = MeasureText(text, kFontSize) + 24;
    const int x = (GetScreenWidth() - w) / 2;
    const int y = GetScreenHeight() - kLineHeight - 22;
    draw_panel_box(x, y, w, kLineHeight + 12);
    DrawText(text, x + 12, y + 8, kFontSize, kText);
}

void draw_calendar(const std::string& text, int bottom) {
    const int w = MeasureText(text.c_str(), kFontSize) + 24;
    const int h = kLineHeight + 12;
    const int x = (GetScreenWidth() - w) / 2;
    draw_panel_box(x, bottom - h, w, h);
    DrawText(text.c_str(), x + 12, bottom - h + 8, kFontSize, kAccent);
}

void draw_progress(const char* task, const char* stage, double fraction, int y) {
    constexpr int kWidth = 420;
    constexpr int kBar = 10;
    const double f = std::clamp(fraction, 0.0, 1.0);
    const int x = (GetScreenWidth() - kWidth) / 2;
    draw_panel_box(x, y, kWidth, kLineHeight + kBar + 28);
    char text[128];
    std::snprintf(text, sizeof text, "%s%s%s", task, *stage ? ": " : "", stage);
    DrawText(text, x + 12, y + 8, kFontSize, kText);
    char percent[8];
    std::snprintf(percent, sizeof percent, "%.0f%%", 100.0 * f);
    DrawText(percent, x + kWidth - 12 - MeasureText(percent, kFontSize), y + 8, kFontSize, kAccent);
    const int bar_y = y + kLineHeight + 14;
    const int bar_w = kWidth - 24;
    DrawRectangle(x + 12, bar_y, bar_w, kBar, {40, 46, 62, 255});
    DrawRectangle(x + 12, bar_y, static_cast<int>(f * bar_w), kBar, kAccent);
}

void Notice::show(std::string text) {
    text_ = std::move(text);
    time_ = GetTime();
}

void Notice::draw(int bottom) const {
    if (text_.empty() || GetTime() - time_ > 2.5) return;
    const int w = MeasureText(text_.c_str(), 20) + 24;
    const int x = (GetScreenWidth() - w) / 2;
    const int y = bottom - 50;
    draw_panel_box(x, y, w, 34);
    DrawText(text_.c_str(), x + 12, y + 7, 20, kAccent);
}

}  // namespace sphorex::viewer
