#include "overlay.hpp"

#include "renderer.hpp"
#include "scene_colors.hpp"
#include "scene_pick.hpp"
#include "ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

Vector3 to_rl(const Vec3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

}  // namespace

void draw_star(const Vec3& dir, double planet_radius, bool show_star, const Vec3& center, double subsolar) {
    const double distance = 2.2 * planet_radius;
    const Vector3 p = to_rl(center + dir * distance);
    // Daily path: the star's declination barely changes within one day.
    const double z = dir.z * distance;
    const double rho = std::sqrt(std::max(0.0, 1.0 - dir.z * dir.z)) * distance;
    std::vector<Vec3> path;
    constexpr int kSegments = 96;
    for (int i = 0; i < kSegments; i += 2) {  // dashed
        const double a0 = 2.0 * kPi * i / kSegments;
        const double a1 = 2.0 * kPi * (i + 1) / kSegments;
        path.push_back(center + Vec3{rho * std::cos(a0), rho * std::sin(a0), z});
        path.push_back(center + Vec3{rho * std::cos(a1), rho * std::sin(a1), z});
    }
    draw_segments(path, show_star ? Color{255, 210, 90, 110} : Color{255, 210, 90, 200});
    if (!show_star) return;
    DrawSphere(p, 0.06f * static_cast<float>(planet_radius), {255, 236, 160, 255});
    DrawSphereWires(p, 0.09f * static_cast<float>(planet_radius), 8, 12, {255, 210, 90, 90});
    if (subsolar <= 0.0) return;
    const float opacity = static_cast<float>(subsolar);
    const Vector3 sub = to_rl(dir * (planet_radius * 1.01));
    DrawLine3D(sub, p, Fade({255, 210, 90, 255}, opacity * 70.0f / 255.0f));
    DrawSphere(sub, 0.012f * static_cast<float>(planet_radius), Fade({255, 236, 160, 255}, opacity));
}

void draw_axes_3d(const ViewSettings& settings) {
    const float l = static_cast<float>(settings.radius * 1.45 + settings.explode * settings.radius);
    DrawLine3D({0, 0, 0}, {l, 0, 0}, {230, 80, 80, 255});
    DrawLine3D({0, 0, 0}, {0, l, 0}, {90, 210, 110, 255});
    DrawLine3D({0, 0, 0}, {0, 0, l}, {90, 140, 255, 255});
}

void draw_axis_labels(const ViewSettings& settings, const Camera3D& cam) {
    const float l = static_cast<float>(settings.radius * 1.5 + settings.explode * settings.radius);
    const struct { Vector3 p; const char* name; Color c; } axes[] = {
        {{l, 0, 0}, "X", {230, 80, 80, 255}},
        {{0, l, 0}, "Y", {90, 210, 110, 255}},
        {{0, 0, l}, "Z", {90, 140, 255, 255}},
    };
    for (const auto& a : axes) {
        const Vector2 s = GetWorldToScreen(a.p, cam);
        DrawText(a.name, static_cast<int>(s.x) - 5, static_cast<int>(s.y) - 9, 20, a.c);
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
            const Rgba c = biome_color(scene.biomes->kind(cell.column));
            DrawRectangle(x + 10 + MeasureText(line.c_str(), kFontSize) + 10, y, 42, kLineHeight - 5, {c.r, c.g, c.b, 255});
        }
        draw_text_line(line, x + 10, y);
    }
    draw_text_line(ok ? "core check   point_to_cell(hit) == id  OK" : "core check   point_to_cell(hit) MISMATCH",
              x + 10, y, ok ? Color{120, 220, 130, 255} : Color{255, 90, 90, 255});
}

void draw_rain_legend(const Scene& scene, int bottom) {
    const ColorMode mode = scene.settings.color_mode;
    if ((mode != ColorMode::Rain && mode != ColorMode::RainYear) || !scene.climate) return;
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
                const double v = now ? kStops[s] : kStops[s] * scene.climate.map().year_days() / 1000.0;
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
