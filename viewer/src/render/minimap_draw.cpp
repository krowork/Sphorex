#include "render/minimap_draw.hpp"

#include "scene/deep_camera.hpp"
#include "ui/ui.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <optional>

namespace sphorex::viewer {

namespace {

constexpr Color kRim{70, 78, 98, 255};
constexpr Color kArrowEdge{12, 14, 20, 255};
constexpr int kSides = 72;  ///< of the disc
constexpr float kMostRadius = 110.0f;
constexpr float kRadiusOfWindow = 0.14f;  ///< of its height, in a small one
constexpr float kNorthRadius = 11.0f;

struct Disc {
    Vector2 centre{};
    float radius = 0.0f;
};

Disc disc() {
    const auto w = static_cast<float>(GetScreenWidth()), h = static_cast<float>(GetScreenHeight());
    const float radius = std::min(kMostRadius, kRadiusOfWindow * std::min(w, h));
    const float edge = static_cast<float>(kMargin) + kNorthRadius;
    return {{w - edge - radius, h - edge - radius - static_cast<float>(kLineHeight)}, radius};
}

/// A triangle, its corners anticlockwise in the window.
void draw_arrow(Vector2 at, float size, Color color) {
    const Vector2 tip{at.x, at.y - size}, notch{at.x, at.y + 0.35f * size};
    DrawTriangle(tip, {at.x - 0.7f * size, at.y + 0.8f * size}, notch, color);
    DrawTriangle(tip, notch, {at.x + 0.7f * size, at.y + 0.8f * size}, color);
}

void draw_scale(const Disc& d, double radius_m) {
    const double length_m = 0.5 * radius_m;
    char text[32];
    if (length_m < 1000.0) {
        std::snprintf(text, sizeof text, "%.0f m", length_m);
    } else {
        std::snprintf(text, sizeof text, "%.0f km", length_m / 1000.0);
    }
    const float length = 0.5f * d.radius;
    const auto text_w = static_cast<float>(MeasureText(text, kFontSize));
    const float x = d.centre.x - 0.5f * (length + 8.0f + text_w);
    const float y = d.centre.y + d.radius + kNorthRadius + 4.0f;
    DrawRectangleRec({x - 6.0f, y - 2.0f, length + text_w + 20.0f, static_cast<float>(kLineHeight)}, kPanel);
    const float middle = y + 0.5f * static_cast<float>(kFontSize);
    DrawLineEx({x, middle}, {x + length, middle}, 2.0f, kText);
    for (const float end : {x, x + length}) DrawLineEx({end, middle - 5.0f}, {end, middle + 5.0f}, 2.0f, kText);
    DrawText(text, static_cast<int>(x + length + 8.0f), static_cast<int>(y), kFontSize, kText);
}

}  // namespace

MinimapDrawing::~MinimapDrawing() {
    if (texture_.id != 0) UnloadTexture(texture_);
}

bool MinimapDrawing::covers(Vector2 point) {
    const Disc d = disc();
    return CheckCollisionPointCircle(point, d.centre, d.radius + kNorthRadius);
}

void MinimapDrawing::draw(const Minimap& map, const Vec3& place, const Vec3& ahead, double planet_radius_m) {
    const Disc d = disc();
    const DeepCamera::Frame local = DeepCamera{place}.local();
    // Clockwise from the north; the disc is turned the other way.
    const double heading = std::atan2(dot(ahead, local.right), dot(ahead, local.ahead));
    const Vec3 up = local.ahead * std::cos(heading) + local.right * std::sin(heading);
    const Vec3 right = local.right * std::cos(heading) - local.ahead * std::sin(heading);

    DrawCircleV(d.centre, d.radius, kPanel);
    if (const MinimapImage* image = map.image()) {
        if (drawn_ != map.made()) {
            if (texture_.id == 0) {
                texture_ = LoadTextureFromImage({.data = const_cast<std::uint8_t*>(image->texels.data()),
                                                 .width = MinimapImage::kSide,
                                                 .height = MinimapImage::kSide,
                                                 .mipmaps = 1,
                                                 .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
                SetTextureFilter(texture_, TEXTURE_FILTER_BILINEAR);
                SetTextureWrap(texture_, TEXTURE_WRAP_CLAMP);
            } else {
                UpdateTexture(texture_, image->texels.data());
            }
            drawn_ = map.made();
        }
        const double shown = map.radius_m() / planet_radius_m;  // in radii of the planet
        std::array<Vector2, kSides + 1> at{};
        std::array<std::optional<std::array<double, 2>>, kSides + 1> on;
        bool all = true;
        for (std::size_t i = 0; i <= kSides; ++i) {
            const double angle = 2.0 * std::numbers::pi * static_cast<double>(i % kSides) / kSides;
            const double x = std::sin(angle), y = std::cos(angle);
            at[i] = {d.centre.x + d.radius * static_cast<float>(x), d.centre.y - d.radius * static_cast<float>(y)};
            on[i] = image->at(place + (right * x + up * y) * shown);
            all = all && on[i].has_value();
        }
        const auto middle = image->at(place);
        if (all && middle) {
            const auto vertex = [](Vector2 p, const std::array<double, 2>& uv) {
                rlTexCoord2f(static_cast<float>(uv[0]), static_cast<float>(uv[1]));
                rlVertex2f(p.x, p.y);
            };
            rlSetTexture(texture_.id);
            rlBegin(RL_QUADS);
            rlColor4ub(255, 255, 255, 255);
            for (std::size_t i = 0; i < kSides; ++i) {
                vertex(d.centre, *middle);
                vertex(at[i + 1], *on[i + 1]);
                vertex(at[i], *on[i]);
                vertex(at[i], *on[i]);
            }
            rlEnd();
            rlSetTexture(0);
        }
    }
    DrawRing(d.centre, d.radius - 1.0f, d.radius + 2.0f, 0.0f, 360.0f, kSides, kRim);
    draw_arrow(d.centre, 11.0f, kArrowEdge);
    draw_arrow(d.centre, 8.0f, kAccent);

    const Vector2 north{d.centre.x - d.radius * static_cast<float>(std::sin(heading)),
                        d.centre.y - d.radius * static_cast<float>(std::cos(heading))};
    DrawCircleV(north, kNorthRadius, kArrowEdge);
    DrawText("N", static_cast<int>(north.x) - MeasureText("N", kFontSize) / 2, static_cast<int>(north.y) - kFontSize / 2,
             kFontSize, kText);
    draw_scale(d, map.radius_m());
}

}  // namespace sphorex::viewer
