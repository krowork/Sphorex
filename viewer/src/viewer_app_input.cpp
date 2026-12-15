// The viewer's cameras, the mouse and the keys, and what they select.
#include "viewer_app.hpp"

#include "parameter_file.hpp"
#include "raylib_convert.hpp"

#include <raymath.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <optional>
#include <vector>

namespace sphorex::viewer {

namespace {

bool shift_down() { return IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT); }

}  // namespace

void ViewerApp::use_surface(bool on) {
    if (!cameras_.use_surface(on)) return;
    press_pos_.reset();
    dragging_ = false;
    picker_.repick();
    // On the surface the mouse looks around, without a cursor, and Esc goes
    // back to orbit instead of closing the window.
    SetExitKey(on ? KEY_NULL : KEY_ESCAPE);
    if (on) DisableCursor();
    else EnableCursor();
    mouse_jumped_ = true;
}

void ViewerApp::fly(bool landing) {
    use_surface(true);
    if (!cameras_.fly(landing, settings().radius)) use_surface(landing);
}

void ViewerApp::switch_camera() {
    if (cameras_.on_surface()) {
        fly(false);
        return;
    }
    if (!surface_fits(settings())) {
        message_.show("the surface camera needs a whole planet");
        return;
    }
    if (cameras_.surface) {  // back to where it was, looking the same way
        cameras_.surface->walker.settle(scene());  // the scene may have changed
        fly(true);
        return;
    }
    const std::vector<std::size_t> land = land_columns(scene());
    if (land.empty()) {
        message_.show("there is no land to stand on");
        return;
    }
    stand_on(land[std::uniform_int_distribution<std::size_t>(0, land.size() - 1)(random_)]);
    // The cell underfoot, as a click on it would.
    picker_.select(scene(), pick(scene(), cameras_.surface->walker.eye(), cameras_.surface->walker.up() * -1.0));
}

void ViewerApp::start_on_surface() {
    const std::vector<std::size_t> land = surface_fits(settings()) ? land_columns(scene()) : std::vector<std::size_t>{};
    if (land.empty()) {
        message_.show("the surface camera needs a whole planet with land");
        return;
    }
    std::size_t column = land[land.size() / 2];
    if (options_.stand_deg) {  // the land column nearest to that place
        const double lat = (*options_.stand_deg)[0] * (kPi / 180.0);
        const double lon = (*options_.stand_deg)[1] * (kPi / 180.0);
        const Vec3 place{std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
        const auto& columns = scene().models.planet->columns();
        const auto nearness = [&](std::size_t c) { return dot(columns[c].surface.tri.vertex_centroid().normalized(), place); };
        column = *std::max_element(land.begin(), land.end(),
                                   [&](std::size_t a, std::size_t b) { return nearness(a) < nearness(b); });
    }
    cameras_.surface = SurfaceCamera{Walker(scene(), column)};
    if (options_.look_deg) {
        cameras_.surface->heading = static_cast<float>(std::remainder((*options_.look_deg)[0] * (kPi / 180.0), 2.0 * kPi));
        cameras_.surface->pitch = static_cast<float>((*options_.look_deg)[1] * (kPi / 180.0));
    }
    use_surface(true);
}

void ViewerApp::stand_on(std::size_t column) {
    cameras_.surface = SurfaceCamera{Walker(scene(), column)};
    fly(true);
}

void ViewerApp::handle_input() {
    if (cameras_.flying()) {
        handle_flight();
        return;
    }
    if (cameras_.on_surface()) handle_surface_input();
    else if (!handle_orbit_input()) return;
    handle_keys();
}

void ViewerApp::handle_flight() {
    if (IsKeyPressed(KEY_ESCAPE)) cameras_.turn_back();
    if (const std::optional<bool> landed = cameras_.advance(static_cast<double>(GetFrameTime()))) use_surface(*landed);
}

void ViewerApp::handle_surface_input() {
    if (IsKeyPressed(KEY_ESCAPE)) {
        fly(false);
        return;
    }
    // Capturing the mouse moves it: that is not a look.
    const Vector2 delta = mouse_jumped_ ? Vector2{} : GetMouseDelta();
    mouse_jumped_ = false;
    // Zoomed in, the same move of the mouse turns less, as through binoculars.
    const float steady = 1.0f / cameras_.surface->magnification();
    cameras_.surface->rotate(delta.x * 0.0025f * steady, -delta.y * 0.0025f * steady);
    if (Vector2Length(delta) > 0.5f) follow_moon_ = false;
    for (int k : {KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN}) {
        if (IsKeyDown(k)) follow_moon_ = false;
    }
    const float dt = GetFrameTime();
    if (IsKeyDown(KEY_LEFT)) cameras_.surface->rotate(-1.6f * dt * steady, 0.0f);
    if (IsKeyDown(KEY_RIGHT)) cameras_.surface->rotate(1.6f * dt * steady, 0.0f);
    if (IsKeyDown(KEY_UP)) cameras_.surface->rotate(0.0f, 1.2f * dt * steady);
    if (IsKeyDown(KEY_DOWN)) cameras_.surface->rotate(0.0f, -1.2f * dt * steady);
    // The wheel and PageUp/PageDown zoom, as binoculars do.
    float zoom = std::pow(0.88f, GetMouseWheelMove());
    if (IsKeyDown(KEY_PAGE_UP)) zoom *= 1.0f - 1.5f * dt;
    if (IsKeyDown(KEY_PAGE_DOWN)) zoom *= 1.0f + 1.5f * dt;
    if (zoom != 1.0f) {
        cameras_.surface->zoom(zoom);
        char text[48];
        std::snprintf(text, sizeof text, "zoom x%.1f", static_cast<double>(cameras_.surface->magnification()));
        message_.show(text);
    }

    auto key = [](int k) { return IsKeyDown(k) ? 1.0 : 0.0; };
    // On the ground as it is drawn there.
    cameras_.surface->walker.set_finer(scene(), renderer().refined_under(cameras_.surface->walker.up()));
    cameras_.surface->walk(scene(), key(KEY_W) - key(KEY_S), key(KEY_D) - key(KEY_A), IsKeyDown(KEY_SPACE),
                   static_cast<double>(dt), shift_down(), IsKeyDown(KEY_Q) || IsKeyDown(KEY_LEFT_CONTROL));
}

bool ViewerApp::handle_orbit_input() {
    // The panel first: a press on it never rotates the camera.
    const Vector2 mouse = GetMousePosition();
    const PanelInput ui = panel_.handle({mouse, IsMouseButtonPressed(MOUSE_BUTTON_LEFT),
                                         IsMouseButtonDown(MOUSE_BUTTON_LEFT), GetMouseWheelMove()});
    if (ui.flip) toggle(ui.flip->id, ui.flip->arg);
    for (const PanelInput::Slide& slide : ui.slides) apply_slider(slide.slider, slide.value);
    if (panel_.captures_mouse()) return false;

    // Camera: mouse drag, arrows, wheel, PageUp/PageDown.
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        press_pos_ = mouse;
        dragging_ = false;
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        const Vector2 delta = GetMouseDelta();
        if ((press_pos_ && Vector2Distance(mouse, *press_pos_) > 4.0f) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            dragging_ = true;
        }
        if (dragging_) {
            cameras_.orbit.rotate(-delta.x * 0.006f, delta.y * 0.006f);
            follow_moon_ = false;
        }
    }
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        if (press_pos_ && !dragging_) {
            select_at(mouse);
            // From orbit, a click also goes down to the cell.
            if (const std::optional<std::size_t> selected = picker_.selected(); selected && surface_fits(settings())) {
                stand_on(scene().geometry.cells[*selected].column);
            }
        }
        press_pos_.reset();
    }
    const float wheel = ui.used_wheel ? 0.0f : GetMouseWheelMove();
    if (wheel != 0.0f) cameras_.orbit.zoom(std::pow(0.88f, wheel));
    const float dt = GetFrameTime();
    if (IsKeyDown(KEY_LEFT)) cameras_.orbit.rotate(-1.6f * dt, 0.0f);
    if (IsKeyDown(KEY_RIGHT)) cameras_.orbit.rotate(1.6f * dt, 0.0f);
    if (IsKeyDown(KEY_UP)) cameras_.orbit.rotate(0.0f, 1.2f * dt);
    if (IsKeyDown(KEY_DOWN)) cameras_.orbit.rotate(0.0f, -1.2f * dt);
    if (IsKeyDown(KEY_PAGE_UP)) cameras_.orbit.zoom(1.0f - 1.5f * dt);
    if (IsKeyDown(KEY_PAGE_DOWN)) cameras_.orbit.zoom(1.0f + 1.5f * dt);
    if (IsKeyPressed(KEY_SPACE)) cameras_.orbit.reset();
    if (IsKeyPressed(KEY_BACKSPACE)) picker_.deselect();
    for (int k : {KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_SPACE}) {
        if (IsKeyDown(k)) follow_moon_ = false;
    }
    return true;
}

void ViewerApp::handle_keys() {
    if (IsKeyPressed(KEY_M)) {
        follow_moon_ = !follow_moon_ && moon_in_scene().has_value();
        if (follow_moon_) message_.show("the camera follows the moon (M, or turn it, to stop)");
        else if (!moon_in_scene()) message_.show(scene().models.moon ? "the moon needs the star's light (not its daily mean)" : "no moon");
        else message_.show("the camera is free");
    }
    if (IsKeyPressed(KEY_N)) toggle(Toggle::Music, 0);
    if (IsKeyPressed(KEY_T) && scene().models.star_system) {
        clock_.toggle_pause();
        message_.show("time " + TimeSpeed::format(clock_.speed()));
    }

    // Settings. Each key starts from what the panel and the others have changed.
    if (IsKeyPressed(KEY_C)) apply(step_color(wanted(), shift_down()));
    if (IsKeyPressed(KEY_K)) apply(switch_color(wanted(), ColorMode::Kite));
    if (IsKeyPressed(KEY_P)) apply(switch_color(wanted(), ColorMode::Pair));
    if (IsKeyPressed(KEY_H)) apply(step_cut(wanted()));
    if (IsKeyPressed(KEY_F5) && wanted().planet) {
        std::ofstream file("planet.params");
        save_parameters(wanted(), display_, file);
        message_.show(file ? "parameters saved: planet.params" : "could not write planet.params");
    }
    // On/off settings are switches in the panel (see toggle_setting()).
    if (IsKeyPressed(KEY_F12)) {
        TakeScreenshot("sphorex_viewer.png");
        message_.show("screenshot saved: sphorex_viewer.png");
    }
}

void ViewerApp::select_at(Vector2 screen_pos) {
    picker_.select(scene(), pick_at(screen_pos));
}

std::optional<PickResult> ViewerApp::pick_at(Vector2 screen_pos) const {
    const Ray ray = GetScreenToWorldRay(screen_pos, camera());
    return pick(scene(), from_rl(ray.position), from_rl(ray.direction));
}

void ViewerApp::update_hover() {
    const Vector2 mouse = GetMousePosition();
    const bool rotating = dragging_ && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    picker_.hover(scene(), mouse, camera(), rotating, [&] { return pick_at(mouse); });
}

}  // namespace sphorex::viewer
