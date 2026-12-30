#include "render/deep_maps_draw.hpp"

#include "scene/deep_camera.hpp"
#include "ui/ui.hpp"

#include <raylib.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace sphorex::viewer {

namespace {

/// Towards the limb the map fades out over this much of the cosine between
/// the ground's up and the way to the eye.
constexpr double kLimbFade = 0.15;
/// The tracers fade in over their first this much (s) and out over their
/// last this much.
constexpr double kTracerFadeInS = 0.3;
constexpr double kTracerFadeOutS = 0.6;
/// A tracer is drawn fully once its flow is this share of the scale's most.
constexpr double kTracerFullShare = 0.2;
constexpr Color kTracer = {245, 248, 255, 255};

double smooth(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// A point of the sphere as the camera sees it: where in the window, and how
/// much it faces the eye (≤ 0: behind the limb or the eye).
struct Seen {
    Vector2 at{};
    double facing = -1.0;
};

class Viewer {
public:
    Viewer(const DeepCamera& camera, double radius)
        : camera_(camera),
          radius_(radius),
          w_(GetScreenWidth()),
          h_(GetScreenHeight()),
          aspect_(static_cast<double>(w_) / std::max(1, h_)) {}

    [[nodiscard]] Seen see(const Vec3& dir) const {
        Seen out;
        const Vec3 p = dir * radius_;
        const Vec3 to_eye = camera_.eye - p;
        const double length = to_eye.length();
        if (length <= 0.0) return out;
        const std::optional<ScreenPoint> s = project(camera_, p, aspect_);
        if (!s) return out;
        out.facing = dot(dir, to_eye) / length;
        out.at = {static_cast<float>(0.5 * w_ * (1.0 + s->x)), static_cast<float>(0.5 * h_ * (1.0 - s->y))};
        return out;
    }
    [[nodiscard]] int height() const noexcept { return h_; }

private:
    const DeepCamera& camera_;
    double radius_;
    int w_, h_;
    double aspect_;
};

}  // namespace

void draw_climate_map(const ClimateMaps& maps, const DeepCamera& camera, double sea_radius, double opacity) {
    if (maps.layer() == ClimateLayer::None || opacity <= 0.0) return;
    const Viewer viewer(camera, sea_radius);
    const auto points = maps.points();
    const auto colours = maps.colours();
    const auto opaque = maps.opacity();
    const auto triangles = ClimateMaps::cell_triangles();
    std::vector<Seen> seen(static_cast<std::size_t>(ClimateMaps::kCellPoints));

    // raylib draws in 2D without the depth test; the triangles face either
    // way on the screen, so none is culled while they are drawn.
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    rlBegin(RL_TRIANGLES);
    for (std::size_t cell = 0; cell < maps.cell_count(); ++cell) {
        const std::size_t first = cell * ClimateMaps::kCellPoints;
        // Its corners: a cell wholly behind the limb is passed over.
        const double corner = std::max({viewer.see(points[first]).facing,
                                        viewer.see(points[first + ClimateMaps::kSplit]).facing,
                                        viewer.see(points[first + ClimateMaps::kCellPoints - 1 - ClimateMaps::kSplit]).facing,
                                        viewer.see(points[first + ClimateMaps::kCellPoints - 1]).facing});
        if (corner < -0.1) continue;
        bool any = false;
        for (std::size_t k = 0; k < seen.size(); ++k) {
            seen[k] = viewer.see(points[first + k]);
            any = any || seen[k].facing > 0.0;
        }
        if (!any) continue;
        for (const auto& tri : triangles) {
            if (seen[tri[0]].facing <= 0.0 && seen[tri[1]].facing <= 0.0 && seen[tri[2]].facing <= 0.0) continue;
            for (const std::uint8_t k : tri) {
                const std::size_t p = first + k;
                const double a = opacity * opaque[p] * smooth(0.0, kLimbFade, seen[k].facing);
                rlColor4ub(colours[p].r, colours[p].g, colours[p].b, static_cast<unsigned char>(255.0 * a));
                rlVertex2f(seen[k].at.x, seen[k].at.y);
            }
        }
    }
    rlEnd();
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();

    if (!has_flow(maps.layer())) return;
    const double full = kTracerFullShare * layer_scale(maps.layer()).most;
    const float thick = std::max(1.3f, static_cast<float>(viewer.height()) / 520.0f);
    for (const Tracer& tracer : maps.tracers()) {
        if (tracer.length < 2) continue;
        const double life = smooth(0.0, kTracerFadeInS, tracer.age) *
                            (1.0 - smooth(tracer.life - kTracerFadeOutS, tracer.life, tracer.age));
        const double strength = opacity * life * std::min(1.0, 0.25 + 0.75 * tracer.speed / full);
        if (strength <= 0.02) continue;
        Seen a = viewer.see(tracer.trail[0]);
        for (int i = 1; i < tracer.length; ++i) {
            const Seen b = viewer.see(tracer.trail[static_cast<std::size_t>(i)]);
            if (a.facing > 0.0 && b.facing > 0.0) {
                const double along = 1.0 - static_cast<double>(i - 1) / (Tracer::kTrail - 1);
                const double alpha = strength * along * smooth(0.0, kLimbFade, std::min(a.facing, b.facing));
                Color c = kTracer;
                c.a = static_cast<unsigned char>(255.0 * std::clamp(alpha, 0.0, 1.0));
                DrawLineEx(a.at, b.at, thick, c);
            }
            a = b;
        }
    }
    rlDrawRenderBatchActive();
}

void draw_map_legend(const ClimateMaps& maps, const std::string& date, bool centred) {
    const ClimateLayer layer = maps.layer();
    if (layer == ClimateLayer::None) return;
    constexpr int kPad = 12;
    constexpr int kBarW = 330;
    constexpr int kBarH = 14;
    const bool flow = has_flow(layer);
    const int lines = 2 + (flow ? 1 : 0);
    const int w = kBarW + 2 * kPad;
    const int h = 2 * kPad + lines * kLineHeight + 6 + kBarH + 4 + kLineHeight;
    const int x = centred ? (GetScreenWidth() - w) / 2 : GetScreenWidth() - w - kMargin;
    const int y = GetScreenHeight() - h - kMargin;
    draw_panel_box(x, y, w, h);
    int ty = y + kPad;
    draw_text_line(layer_title(layer), x + kPad, ty, kAccent);
    draw_text_line(date, x + kPad, ty, kDim);
    if (flow) {
        const double days = (layer == ClimateLayer::Wind ? ClimateMaps::kWindTimeScale
                                                         : ClimateMaps::kCurrentTimeScale) /
                            86400.0;
        char text[64];
        std::snprintf(text, sizeof text, "tracers: %g %s of %s a second", days < 365.0 ? days : days / 365.25,
                      days < 365.0 ? "days" : "years", layer == ClimateLayer::Wind ? "wind" : "current");
        draw_text_line(text, x + kPad, ty, kDim);
    }
    const int bar_y = ty + 6;
    const LayerScale scale = layer_scale(layer);
    constexpr int kSlices = 60;
    for (int i = 0; i < kSlices; ++i) {
        const int x0 = x + kPad + kBarW * i / kSlices;
        const int x1 = x + kPad + kBarW * (i + 1) / kSlices;
        const Rgb c = layer_colour(layer, scale.value_at((i + 0.5) / kSlices));
        DrawRectangle(x0, bar_y, x1 - x0, kBarH, {c.r, c.g, c.b, 255});
    }
    DrawRectangleLines(x + kPad, bar_y, kBarW, kBarH, {70, 78, 98, 255});
    const int label_y = bar_y + kBarH + 4;
    for (const double at : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        const double value = scale.value_at(at);
        char text[32];
        if (scale.most - scale.least < 0.1) {
            std::snprintf(text, sizeof text, "%.3f", value);
        } else if (scale.most - scale.least < 2.0) {
            std::snprintf(text, sizeof text, "%.2f", value);
        } else {
            std::snprintf(text, sizeof text, "%.0f", value);
        }
        int tx = x + kPad + static_cast<int>(kBarW * at) - MeasureText(text, kFontSize) / 2;
        tx = std::clamp(tx, x + kPad, x + kPad + kBarW - MeasureText(text, kFontSize));
        DrawText(text, tx, label_y, kFontSize, kText);
    }
    // The unit, over the bar's right end.
    DrawText(scale.unit, x + w - kPad - MeasureText(scale.unit, kFontSize), y + kPad, kFontSize, kDim);
}

}  // namespace sphorex::viewer
