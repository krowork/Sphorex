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

std::optional<Vec3> ViewerApp::moon_in_scene() const {
    if (!starlit() || display_.daily_mean || !scene().models.moon) return std::nullopt;
    return scene().models.moon->position_km(clock_.days()) * scene_per_km();
}

double ViewerApp::sky_distance() const {
    // Far past the moon: as far as the far plane allows.
    const double moon_far = scene().models.moon ? scene().models.moon->params().semi_major_axis_km *
                                               (1.0 + scene().models.moon->params().eccentricity) * scene_per_km()
                                         : 0.0;
    const double far = rlGetCullDistanceFar();
    return std::max(0.6 * far, std::min(2.0 * moon_far, 0.9 * far));
}

bool ViewerApp::constellations_shown() const {
    return display_.constellations && settings().planet && scene().models.planet != nullptr;
}

void ViewerApp::draw_star_mark(const Lighting& lighting) const {
    // With the daily mean the star's position within the day is not
    // shown (it would flicker): only its daily path, which gives the season.
    if (!starlit()) return;
    draw_star(lighting.star_direction, from_rl(camera().position), sky_distance(), lighting.star_angle,
              !display_.daily_mean, settings().radius, 1.0 - cameras_.descent());
}

void ViewerApp::draw_marks() const {
    if (starlit()) {
        const double descent = cameras_.descent();
        if (const std::shared_ptr<const star::Moon>& moon = scene().models.moon; moon && descent < 1.0) {
            draw_moon_orbit(moon->orbit_km(clock_.days(), 192), scene_per_km(), 1.0 - descent);
        }
    }
    if (poles_shown()) draw_poles_3d(settings());
}

void ViewerApp::draw_highlights() const {
    // Highlights are drawn on top of everything, smoothed by themselves: the
    // window has a single sample per pixel.
    rlDisableDepthTest();
    rlEnableSmoothLines();
    rlSetLineWidth(2.0f);  // some drivers do not smooth thinner lines
    std::vector<Vec3> lines;
    const std::optional<std::size_t> hovered = picker_.hovered(), selected = picker_.selected();
    if (hovered && hovered != selected) {
        append_cell_edges(scene().geometry.cells[*hovered], scene().geometry.tessellation_used, lines);
        draw_segments(lines, kHover);
        lines.clear();
    }
    if (selected) {
        append_cell_edges(scene().geometry.cells[*selected], scene().geometry.tessellation_used, lines);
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
        const double near = std::min(cameras_.surface->near_distance() + 0.1 * flying->clearance, RL_CULL_DISTANCE_NEAR);
        rlSetClipPlanes(near, 10.0 * settings().radius + flying->pose.eye.length());
    } else if (cameras_.on_surface()) rlSetClipPlanes(cameras_.surface->near_distance(), 10.0 * settings().radius);
    else rlSetClipPlanes(RL_CULL_DISTANCE_NEAR, RL_CULL_DISTANCE_FAR);
}

Lighting ViewerApp::frame_lighting(const Camera3D& cam, double arrival) const {
    LightingView view{.eye = from_rl(cam.position), .on_surface = cameras_.on_surface(), .arrival = arrival};
    if (cameras_.on_surface() && !cameras_.flying() && cameras_.surface->walker.under_water()) {
        view.under_water_eye_height = cameras_.surface->walker.eye_height();
    }
    return viewer::frame_lighting(scene(), display_, clock_.days(), view);
}

void ViewerApp::draw_world(const Camera3D& cam, const Lighting& lighting, double arrival) {
    BeginMode3D(cam);
    renderer().draw_sky(cam, lighting);
    if (display_.faces) renderer().draw_faces(cam, lighting);
    if (display_.edges) renderer().draw_edges(cam, display_.faces ? kEdge : kWireframe, display_.faces, lighting);
    draw_star_mark(lighting);
    if (constellations_shown()) {
        draw_constellation_lines(lighting.axes_among_stars, from_rl(cam.position), sky_distance(),
                                 renderer().stars_seen(cam, lighting));
    }
    renderer().draw_moon(cam, lighting);
    draw_marks();
    window_->smooth.show();
    if (clouds_shown() || rain_shown()) {
        // What hides the clouds, only into the depths of the window.
        rlColorMask(false, false, false, false);
        renderer().draw_faces(cam, {}, false);
        draw_marks();
        rlDrawRenderBatchActive();
        rlColorMask(true, true, true, true);
        renderer().draw_clouds(cam, lighting, clouds_shown(), rain_shown(), updater_.cloud_fade(), streak_seconds_,
                               std::lerp(1.0, display_.surface_cloud_density, arrival), arrival);
    }
    if (!cameras_.on_surface()) draw_highlights();
    EndMode3D();
}

void ViewerApp::draw_ui(const Camera3D& cam, const Lighting& lighting) {
    if (constellations_shown()) {
        // From outside, the whole ball hides them; from within its air, the ground.
        const double outer = settings().radius * (1.0 + settings().explode);
        const double hiding = from_rl(cam.position).length() > outer ? outer : scene().models.planet->sea_radius();
        draw_constellation_names(lighting.axes_among_stars, hiding, cam, renderer().stars_seen(cam, lighting));
    }
    if (poles_shown()) draw_pole_labels(settings(), cam);
    if (const std::optional<Vec3> moon = moon_in_scene(); moon && options_.ui) {
        const star::Moon& m = *scene().models.moon;
        char text[80];
        std::snprintf(text, sizeof text, "moon\n%s, %.0f%% lit", star::phase_name(m.phase(clock_.days())),
                      100.0 * m.illuminated_fraction(clock_.days()));
        draw_moon_label(*moon, m.params().radius_km * scene_per_km(), scene().models.planet->sea_radius(), cam, text);
    }
    // The bar of the panel takes the bottom of the window.
    int bottom = GetScreenHeight() - (options_.ui ? kMargin + bar_height(panel_view()) : 0);
    if (options_.ui && cameras_.on_surface()) {
        draw_hint(cameras_.flying() ? "Esc: turn back" : "Esc: back to the orbit camera     WASD: walk     Shift: run     Space: jump / swim up     Q or Ctrl: dive     wheel: zoom     M: moon     N: music");
        // The calendar of the place, over the hint.
        if (scene().models.star_system) {
            bottom = GetScreenHeight() - 2 * (kLineHeight + 22) + 10;
            draw_calendar(format_calendar(calendar_date(*scene().models.star_system, clock_.days(), calendar_place())), bottom);
        }
    } else if (options_.ui) {
        panel_.draw(GetMousePosition());
        if (const std::optional<CellPicker::Shown> shown = picker_.shown()) {
            draw_cell_panel(scene(), scene().geometry.cells[shown->index], shown->selected, shown->verified);
        }
        draw_rain_legend(scene(), bottom);
    }
    message_.draw(bottom);
    draw_rebuilding();
}

void ViewerApp::draw() {
    const Camera3D cam = camera();
    const std::optional<FlightPath::Point> flying = cameras_.flight_point();
    set_clip_planes(flying);
    // From orbit the relief is too low for its shadows to be seen, and the sky is black.
    const double arrival = cameras_.arrival();
    const Lighting lighting = frame_lighting(cam, arrival);
    if (lighting.shadows > 0.0) {
        const Walker& walker = cameras_.surface->walker;
        renderer().cast_shadows(flying ? flying->pose.eye : walker.eye(), flying ? flying->height : walker.eye_height(),
                                lighting.star_direction, clouds_shown(), updater_.cloud_fade());
    }
    BeginDrawing();
    window_->smooth.begin();
    ClearBackground(settings().planet && renderer().has_stars() ? Color{0, 0, 0, 255} : Color{32, 36, 46, 255});
    draw_world(cam, lighting, arrival);
    draw_ui(cam, lighting);
    EndDrawing();
}

}  // namespace sphorex::viewer
