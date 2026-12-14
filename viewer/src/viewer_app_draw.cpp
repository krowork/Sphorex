// What the viewer draws each frame, over and around the scene.
#include "viewer_app.hpp"

#include "constellations.hpp"
#include "raylib_convert.hpp"

#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <vector>

namespace sphorex::viewer {

namespace {

/// How bright the far stars (assets/starmap.jpg) are drawn.
constexpr double kStarBrightness = 1.0;

}  // namespace

double ViewerApp::scene_per_km() const { return scene().planet->sea_radius() / scene().moon->planet_radius_km(); }

std::optional<Vec3> ViewerApp::moon_in_scene() const {
    if (!starlit() || display_.daily_mean || !scene().moon) return std::nullopt;
    return scene().moon->position_km(clock_.days()) * scene_per_km();
}

double ViewerApp::sky_distance() const {
    // Far past the moon: as far as the far plane allows.
    const double moon_far = scene().moon ? scene().moon->params().semi_major_axis_km *
                                               (1.0 + scene().moon->params().eccentricity) * scene_per_km()
                                         : 0.0;
    const double far = rlGetCullDistanceFar();
    return std::max(0.6 * far, std::min(2.0 * moon_far, 0.9 * far));
}

bool ViewerApp::constellations_shown() const {
    return display_.constellations && settings_.planet && scene().planet != nullptr;
}

void ViewerApp::draw_star_mark(const Lighting& lighting) const {
    // With the daily mean the star's position within the day is not
    // shown (it would flicker): only its daily path, which gives the season.
    if (!starlit()) return;
    const double descent = flight_ ? flight_->path.at(flight_->share).descent : on_surface_ ? 1.0 : 0.0;
    draw_star(lighting.star_direction, from_rl(camera().position), sky_distance(), lighting.star_angle,
              !display_.daily_mean, settings_.radius, 1.0 - descent);
}

void ViewerApp::draw_marks() const {
    if (starlit()) {
        const double descent = flight_ ? flight_->path.at(flight_->share).descent : on_surface_ ? 1.0 : 0.0;
        if (const std::optional<star::Moon>& moon = scene().moon; moon && descent < 1.0) {
            draw_moon_orbit(moon->orbit_km(clock_.days(), 192), scene_per_km(), 1.0 - descent);
        }
    }
    if (poles_shown()) draw_poles_3d(settings_);
}

void ViewerApp::draw_highlights() const {
    // Highlights are drawn on top of everything, smoothed by themselves: the
    // window has a single sample per pixel.
    rlDisableDepthTest();
    rlEnableSmoothLines();
    rlSetLineWidth(2.0f);  // some drivers do not smooth thinner lines
    std::vector<Vec3> lines;
    if (hovered_ && hovered_ != selected_) {
        append_cell_edges(scene().cells[*hovered_], scene().tessellation_used, lines);
        draw_segments(lines, kHover);
        lines.clear();
    }
    if (selected_) {
        append_cell_edges(scene().cells[*selected_], scene().tessellation_used, lines);
        draw_segments(lines, kSelected);
    }
    rlDrawRenderBatchActive();
    rlSetLineWidth(1.0f);
    rlDisableSmoothLines();
    rlEnableDepthTest();
}

void ViewerApp::set_clip_planes(const std::optional<FlightPath::Point>& flying) const {
    // On the surface the ground is too near for the planes of the orbit, and a
    // nearer far one keeps the depths precise.
    if (flying) {
        const double near = std::min(surface_->near_distance() + 0.1 * flying->clearance, RL_CULL_DISTANCE_NEAR);
        rlSetClipPlanes(near, 10.0 * settings_.radius + flying->pose.eye.length());
    } else if (on_surface_) rlSetClipPlanes(surface_->near_distance(), 10.0 * settings_.radius);
    else rlSetClipPlanes(RL_CULL_DISTANCE_NEAR, RL_CULL_DISTANCE_FAR);
}

Lighting ViewerApp::frame_lighting(const Camera3D& cam, double arrival) const {
    Lighting lighting;
    if (starlit()) {
        const star::StarSystem& star = *scene().star_system;
        lighting.mode = display_.daily_mean ? Lighting::Mode::DailyMean : Lighting::Mode::Star;
        lighting.star_direction = star.star_direction(clock_.days());
        const double a_over_r = star.params().semi_major_axis_au / star.star_distance_au(clock_.days());
        lighting.flux_scale = a_over_r * a_over_r;
        // With the daily mean the hour is not shown: the stars stay as at the
        // start of the sidereal day.
        const double day = star.sidereal_day_hours() / 24.0;
        const star::StarSystem::BodyAxes axes =
            star.body_axes(display_.daily_mean ? day * std::floor(clock_.days() / day) : clock_.days());
        lighting.axes_among_stars = {axes.x, axes.y, axes.z};
        lighting.star_angle = star.star_angular_radius(clock_.days());
        if (const std::optional<star::Moon>& moon = scene().moon; moon && !display_.daily_mean) {
            const double km = scene_per_km();
            const star::StarSystem::BodyAxes own = moon->axes(clock_.days());
            lighting.moon = {moon->position_km(clock_.days()) * km, moon->params().radius_km * km,
                             {own.x, own.y, own.z}, moon->params().albedo, scene().planet->sea_radius()};
            lighting.starlight = moon->starlight_at(clock_.days(), from_rl(cam.position) / km);
        }
    }
    if (settings_.planet) lighting.stars = kStarBrightness;
    if (on_surface_ && display_.faces && starlit()) {
        lighting.air = arrival;
        lighting.air_look = display_.air;
        if (lighting.mode == Lighting::Mode::Star) lighting.shadows = lighting.air;
    }
    // Under the water what is far fades into it, within some eye heights.
    if (on_surface_ && !flight_ && surface_->walker.under_water()) {
        lighting.underwater = 1.0 / (10.0 * surface_->walker.eye_height());
    }
    return lighting;
}

void ViewerApp::draw_world(const Camera3D& cam, const Lighting& lighting, double arrival) {
    BeginMode3D(cam);
    renderer_->draw_sky(cam, lighting);
    if (display_.faces) renderer_->draw_faces(cam, lighting);
    if (display_.edges) renderer_->draw_edges(cam, display_.faces ? kEdge : kWireframe, display_.faces, lighting);
    draw_star_mark(lighting);
    if (constellations_shown()) {
        draw_constellation_lines(lighting.axes_among_stars, from_rl(cam.position), sky_distance(),
                                 renderer_->stars_seen(cam, lighting));
    }
    renderer_->draw_moon(cam, lighting);
    draw_marks();
    smooth_->show();
    if (clouds_shown() || rain_shown()) {
        // What hides the clouds, only into the depths of the window.
        rlColorMask(false, false, false, false);
        renderer_->draw_faces(cam, {}, false);
        draw_marks();
        rlDrawRenderBatchActive();
        rlColorMask(true, true, true, true);
        renderer_->draw_clouds(cam, lighting, clouds_shown(), rain_shown(), updater_.cloud_fade(), streak_seconds_,
                               std::lerp(1.0, display_.surface_cloud_density, arrival), arrival);
    }
    if (!on_surface_) draw_highlights();
    EndMode3D();
}

void ViewerApp::draw_ui(const Camera3D& cam, const Lighting& lighting) {
    if (constellations_shown()) {
        // From outside, the whole ball hides them; from within its air, the ground.
        const double outer = settings_.radius * (1.0 + settings_.explode);
        const double hiding = from_rl(cam.position).length() > outer ? outer : scene().planet->sea_radius();
        draw_constellation_names(lighting.axes_among_stars, hiding, cam, renderer_->stars_seen(cam, lighting));
    }
    if (poles_shown()) draw_pole_labels(settings_, cam);
    if (const std::optional<Vec3> moon = moon_in_scene(); moon && options_.ui) {
        const star::Moon& m = *scene().moon;
        char text[80];
        std::snprintf(text, sizeof text, "moon\n%s, %.0f%% lit", star::phase_name(m.phase(clock_.days())),
                      100.0 * m.illuminated_fraction(clock_.days()));
        draw_moon_label(*moon, m.params().radius_km * scene_per_km(), scene().planet->sea_radius(), cam, text);
    }
    // The bar of the panel takes the bottom of the window.
    int bottom = GetScreenHeight() - (options_.ui ? kMargin + bar_height(panel_view()) : 0);
    if (options_.ui && on_surface_) {
        draw_hint(flight_ ? "Esc: turn back" : "Esc: back to the orbit camera     WASD: walk     Shift: run     Space: jump / swim up     Q or Ctrl: dive     wheel: zoom     M: moon     N: music");
        // The calendar of the place, over the hint.
        if (scene().star_system) {
            bottom = GetScreenHeight() - 2 * (kLineHeight + 22) + 10;
            draw_calendar(format_calendar(calendar_date(*scene().star_system, clock_.days(), calendar_place())), bottom);
        }
    } else if (options_.ui) {
        panel_.draw(GetMousePosition());
        if (const std::optional<std::size_t> shown = hovered_ ? hovered_ : selected_) {
            const bool is_selected = shown == selected_;
            draw_cell_panel(scene(), scene().cells[*shown], is_selected, is_selected ? selected_ok_ : hover_ok_);
        }
        draw_rain_legend(scene(), bottom);
    }
    message_.draw(bottom);
    draw_rebuilding();
}

void ViewerApp::draw() {
    const Camera3D cam = camera();
    const std::optional<FlightPath::Point> flying =
        flight_ ? std::optional(flight_->path.at(flight_->share)) : std::nullopt;
    set_clip_planes(flying);
    // From orbit the relief is too low for its shadows to be seen, and the sky is black.
    // Between both they come little by little, over the last half of the way down.
    const double arrival = flying ? std::clamp(2.0 * flying->descent - 1.0, 0.0, 1.0) : on_surface_ ? 1.0 : 0.0;
    const Lighting lighting = frame_lighting(cam, arrival);
    if (lighting.shadows > 0.0) {
        const Walker& walker = surface_->walker;
        renderer_->cast_shadows(flying ? flying->pose.eye : walker.eye(), flying ? flying->height : walker.eye_height(),
                                lighting.star_direction, clouds_shown(), updater_.cloud_fade());
    }
    BeginDrawing();
    smooth_->begin();
    ClearBackground(settings_.planet && renderer_->has_stars() ? Color{0, 0, 0, 255} : Color{32, 36, 46, 255});
    draw_world(cam, lighting, arrival);
    draw_ui(cam, lighting);
    EndDrawing();
}

}  // namespace sphorex::viewer
