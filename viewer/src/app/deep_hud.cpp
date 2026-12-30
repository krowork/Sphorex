// The lines of text over the deep planet's picture: see deep_hud.hpp.
#include "app/deep_hud.hpp"

#include "scene/calendar.hpp"
#include "scene/extension.hpp"

#include <raylib.h>

#include <cstdint>
#include <cstdio>

namespace sphorex::viewer {

namespace {

/// How far under the eye the cell under the feet is looked for (m).
constexpr double kFeetReach = 20.0;

/// The lines of text at the bottom: their spacing, and their margin (px).
constexpr int kHudLine = 23;
constexpr int kHudBottom = 8;

/// The weather over the eye, on a line.
std::string weather_text(const DeepClouds& sky, const DeepRenderer& renderer, const Vec3& eye) {
    const WeatherPoint p = sky.weather_at(eye);
    const SkyColumn column = sky.column_at(eye);
    std::string text;
    char part[160];
    if (p.genus != clouds::CloudGenus::None && p.cover > 0.0) {
        std::snprintf(part, sizeof part, "%s over %.0f%% of the sky, %.0f to %.0f m", clouds::to_string(p.genus),
                      100.0 * p.cover, p.base_m, p.top_m);
        text += part;
    } else {
        text += "clear sky";
    }
    if (p.high_genus != clouds::CloudGenus::None && p.high_cover > 0.0) {
        std::snprintf(part, sizeof part, ", %s over %.0f%%", clouds::to_string(p.high_genus), 100.0 * p.high_cover);
        text += part;
    }
    for (std::size_t i = 0; i < column.count; ++i) {
        if (is_falling(column.runs[i].contents)) {
            std::snprintf(part, sizeof part, "   %s, %.0f mm a day",
                          column.runs[i].contents == static_cast<std::uint8_t>(SkyContents::Snow) ? "snowing" : "raining",
                          p.rain_mm_day);
            text += part;
        }
    }
    std::snprintf(part, sizeof part, "   clouds %.2f M triangles%s", static_cast<double>(renderer.sky_triangles()) / 1e6,
                  sky.making() || renderer.sky_waiting() > 0 ? ", changing" : "");
    text += part;
    return text;
}

/// A number through a printf format.
std::string text_of(const char* format, double v) {
    char b[64];
    std::snprintf(b, sizeof b, format, v);
    return b;
}

}  // namespace

std::vector<std::string> hud_lines(DeepWorld& world, const DeepRenderer& renderer, const DeepCamera& camera,
                                   const DeepWalker& walker, const DeepOrbit* orbit, const DeepIso* iso,
                                   const procgen::DeepClimate& climate, const star::StarSystem& star, double t_days,
                                   const DeepClouds* sky) {
    const std::string date = format_calendar(calendar_date(star, t_days, camera.eye));
    char moving[96];
    if (orbit != nullptr) {
        std::snprintf(moving, sizeof moving, "in orbit, %.0f km over the sea", orbit->height() / 1000.0);
    } else if (iso != nullptr) {
        std::snprintf(moving, sizeof moving, "isometric, %.0f m from the ground, %.0f m over it", iso->distance(),
                      world.height_over_ground(camera.eye));
    } else {
        std::snprintf(moving, sizeof moving, "%.1f m over the ground   %s %.1f m/s%s",
                      world.height_over_ground(camera.eye), walker.walking() ? "walking" : "flying", walker.speed(),
                      camera.zoom() > 1.001 ? text_of("   zoom x%.1f", camera.zoom()).c_str() : "");
    }
    std::vector<std::string> lines;
    char text[640];
    std::snprintf(text, sizeof text, "%d fps   %s   %s", GetFPS(), moving, date.c_str());
    lines.emplace_back(text);
    std::snprintf(text, sizeof text,
                  "%zu chunks drawn of %zu picked   %zu waiting   %zu generating   "
                  "%.1f M triangles   GPU %.0f MiB   held %.0f MiB   edits %zu",
                  world.drawn().size(), world.picked().size(), renderer.waiting(), world.store().pending(),
                  static_cast<double>(renderer.triangles_drawn()) / 1e6,
                  static_cast<double>(renderer.bytes()) / 1048576.0,
                  static_cast<double>(world.store().held_bytes()) / 1048576.0, world.edits().edit_count());
    lines.emplace_back(text);
    // The climate of the ground under the eye.
    const Vec3 down = camera.eye.normalized();
    const double ground = world.terrain().elevation(down, 0);
    if (ground >= 0.0) {
        const surface::BiomeClimate here = climate.climate_at(down, ground);
        // The cell under the feet.
        const auto hit = world.cast(camera.eye, -down, kFeetReach);
        const std::string under =
            hit ? material_name(static_cast<terrain::DeepMaterial>(world.edits().contents(world.ball().cell_of(hit->cell))),
                                extension().materials)
                : "-";
        std::snprintf(text, sizeof text,
                      "%s, %s   ground %.0f m   %.1f C mean, %.1f C in summer   %.1f mm of rain a day%s",
                      surface::to_string(surface::classify_biome(here)), under.c_str(), ground, here.mean_c, here.warmest_c,
                      here.precipitation_mm_day, here.ice_sheet ? "   ice sheet" : "");
    } else {
        std::snprintf(text, sizeof text, "sea   %.0f m deep", -ground);
    }
    lines.emplace_back(text);
    if (sky != nullptr && sky->map()) lines.push_back(weather_text(*sky, renderer, camera.eye));
    return lines;
}

int draw_hud(const std::vector<std::string>& lines) {
    const int height = kHudBottom + static_cast<int>(lines.size()) * kHudLine;
    int y = GetScreenHeight() - height;
    for (const std::string& line : lines) {
        DrawText(line.c_str(), 12, y, 18, RAYWHITE);
        y += kHudLine;
    }
    return height;
}

namespace {

/// A piece of a line in the window, and how strongly it is drawn.
struct Seen {
    Vector2 from, to;
    float strength;
};

std::vector<Seen> seen_lines(const DeepCamera& camera, std::span<const FadedSegment> pieces) {
    std::vector<Seen> seen;
    for (const FadedSegment& piece : pieces) {
        const auto at = in_window(camera, piece.line, GetScreenWidth(), GetScreenHeight());
        if (!at) continue;
        const auto point = [](const std::array<double, 2>& p) {
            return Vector2{static_cast<float>(p[0]), static_cast<float>(p[1])};
        };
        seen.push_back({point((*at)[0]), point((*at)[1]), static_cast<float>(piece.strength)});
    }
    return seen;
}

}  // namespace

void draw_outline(const DeepCamera& camera, std::span<const Segment> lines, Color color) {
    constexpr float kWide = 2.0f, kEdged = 4.5f;
    const std::vector<Seen> seen = seen_lines(camera, faded_by_depth(lines, camera.eye));
    // The black of all of them under the colour of any.
    for (const Seen& s : seen) DrawLineEx(s.from, s.to, kEdged, Fade(BLACK, 0.45f * s.strength));
    const float alpha = static_cast<float>(color.a) / 255.0f;
    for (const Seen& s : seen) DrawLineEx(s.from, s.to, kWide, ColorAlpha(color, alpha * s.strength));
}

void draw_faces(const DeepCamera& camera, std::span<const std::vector<Vec3>> faces, Color color) {
    constexpr float kFilled = 0.25f;
    for (const std::vector<Vec3>& face : faces) {
        std::vector<Vector2> points;
        for (const auto& p : in_window(camera, face, GetScreenWidth(), GetScreenHeight())) {
            points.push_back({static_cast<float>(p[0]), static_cast<float>(p[1])});
        }
        if (points.size() >= 3) DrawTriangleFan(points.data(), static_cast<int>(points.size()), Fade(color, kFilled));
    }
}

void draw_grid(const DeepCamera& camera, std::span<const Segment> lines, const Vec3& centre) {
    constexpr float kWide = 1.5f, kEdged = 4.0f;
    // The outer ring is hardly seen.
    constexpr double kAtTheRim = 0.02, kFading = 2.0;
    const std::vector<Seen> seen = seen_lines(camera, faded_by_depth(lines, centre, kAtTheRim, kFading));
    for (const Seen& s : seen) DrawLineEx(s.from, s.to, kEdged, Fade(BLACK, 0.4f * s.strength));
    for (const Seen& s : seen) DrawLineEx(s.from, s.to, kWide, Fade(RAYWHITE, 0.9f * s.strength));
}

}  // namespace sphorex::viewer
