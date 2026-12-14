// The viewer's cameras, the mouse and the keys, and what they select.
#include "viewer_app.hpp"

#include "parameter_file.hpp"
#include "raylib_convert.hpp"

#include <raymath.h>

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <optional>
#include <vector>

namespace sphorex::viewer {

namespace {

bool shift_down() { return IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT); }

CameraPose pose_of(const Camera3D& cam) {
    const Vec3 eye = from_rl(cam.position);
    const Vec3 ahead = (from_rl(cam.target) - eye).normalized();
    const Vec3 up = from_rl(cam.up);
    return {eye, ahead, (up - ahead * dot(up, ahead)).normalized(), static_cast<double>(cam.fovy)};
}

Camera3D camera_at(const CameraPose& pose) {
    return {to_rl(pose.eye), to_rl(pose.eye + pose.ahead), to_rl(pose.up), static_cast<float>(pose.fovy),
            CAMERA_PERSPECTIVE};
}

}  // namespace

void ViewerApp::use_surface(bool on) {
    if (on == on_surface_) return;
    on_surface_ = on;
    flight_.reset();
    press_pos_.reset();
    dragging_ = false;
    force_pick_ = true;
    // On the surface the mouse looks around, without a cursor, and Esc goes
    // back to orbit instead of closing the window.
    SetExitKey(on ? KEY_NULL : KEY_ESCAPE);
    if (on) DisableCursor();
    else EnableCursor();
    mouse_jumped_ = true;
}

void ViewerApp::fly(bool landing) {
    use_surface(true);
    const Walker& walker = surface_->walker;
    const FlightPath path(pose_of(camera_.camera()), pose_of(surface_->camera()), walker.eye_height(), settings_.radius);
    if (path.fits()) flight_ = Flight{path, landing, landing ? 0.0 : 1.0};
    else use_surface(landing);
}

Camera3D ViewerApp::camera() const {
    if (flight_) return camera_at(flight_->path.at(flight_->share).pose);
    return on_surface_ ? surface_->camera() : camera_.camera();
}

void ViewerApp::switch_camera() {
    if (on_surface_) {
        fly(false);
        return;
    }
    if (!surface_fits(settings_)) {
        message_.show("the surface camera needs a whole planet");
        return;
    }
    if (surface_) {  // back to where it was, looking the same way
        surface_->walker.settle(scene());  // the scene may have changed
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
    select(pick(scene(), surface_->walker.eye(), surface_->walker.up() * -1.0));
}

void ViewerApp::start_on_surface() {
    const std::vector<std::size_t> land = surface_fits(settings_) ? land_columns(scene()) : std::vector<std::size_t>{};
    if (land.empty()) {
        message_.show("the surface camera needs a whole planet with land");
        return;
    }
    surface_ = SurfaceCamera{Walker(scene(), land[land.size() / 2])};
    use_surface(true);
}

void ViewerApp::stand_on(std::size_t column) {
    surface_ = SurfaceCamera{Walker(scene(), column)};
    fly(true);
}

void ViewerApp::handle_input() {
    if (flight_) {
        handle_flight();
        return;
    }
    if (on_surface_) handle_surface_input();
    else if (!handle_orbit_input()) return;
    handle_keys();
}

void ViewerApp::handle_flight() {
    if (IsKeyPressed(KEY_ESCAPE)) flight_->landing = !flight_->landing;
    if (!flight_->advance(static_cast<double>(GetFrameTime()))) return;
    const bool landed = flight_->landing;
    flight_.reset();
    use_surface(landed);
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
    const float steady = 1.0f / surface_->magnification();
    surface_->rotate(delta.x * 0.0025f * steady, -delta.y * 0.0025f * steady);
    if (Vector2Length(delta) > 0.5f) follow_moon_ = false;
    for (int k : {KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN}) {
        if (IsKeyDown(k)) follow_moon_ = false;
    }
    const float dt = GetFrameTime();
    if (IsKeyDown(KEY_LEFT)) surface_->rotate(-1.6f * dt * steady, 0.0f);
    if (IsKeyDown(KEY_RIGHT)) surface_->rotate(1.6f * dt * steady, 0.0f);
    if (IsKeyDown(KEY_UP)) surface_->rotate(0.0f, 1.2f * dt * steady);
    if (IsKeyDown(KEY_DOWN)) surface_->rotate(0.0f, -1.2f * dt * steady);
    // The wheel and PageUp/PageDown zoom, as binoculars do.
    float zoom = std::pow(0.88f, GetMouseWheelMove());
    if (IsKeyDown(KEY_PAGE_UP)) zoom *= 1.0f - 1.5f * dt;
    if (IsKeyDown(KEY_PAGE_DOWN)) zoom *= 1.0f + 1.5f * dt;
    if (zoom != 1.0f) {
        surface_->zoom(zoom);
        char text[48];
        std::snprintf(text, sizeof text, "zoom x%.1f", static_cast<double>(surface_->magnification()));
        message_.show(text);
    }

    auto key = [](int k) { return IsKeyDown(k) ? 1.0 : 0.0; };
    surface_->walk(scene(), key(KEY_W) - key(KEY_S), key(KEY_D) - key(KEY_A), IsKeyDown(KEY_SPACE),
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
            camera_.rotate(-delta.x * 0.006f, delta.y * 0.006f);
            follow_moon_ = false;
        }
    }
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        if (press_pos_ && !dragging_) {
            select_at(mouse);
            // From orbit, a click also goes down to the cell.
            if (selected_ && surface_fits(settings_)) stand_on(scene().cells[*selected_].column);
        }
        press_pos_.reset();
    }
    const float wheel = ui.used_wheel ? 0.0f : GetMouseWheelMove();
    if (wheel != 0.0f) camera_.zoom(std::pow(0.88f, wheel));
    const float dt = GetFrameTime();
    if (IsKeyDown(KEY_LEFT)) camera_.rotate(-1.6f * dt, 0.0f);
    if (IsKeyDown(KEY_RIGHT)) camera_.rotate(1.6f * dt, 0.0f);
    if (IsKeyDown(KEY_UP)) camera_.rotate(0.0f, 1.2f * dt);
    if (IsKeyDown(KEY_DOWN)) camera_.rotate(0.0f, -1.2f * dt);
    if (IsKeyDown(KEY_PAGE_UP)) camera_.zoom(1.0f - 1.5f * dt);
    if (IsKeyDown(KEY_PAGE_DOWN)) camera_.zoom(1.0f + 1.5f * dt);
    if (IsKeyPressed(KEY_SPACE)) camera_.reset();
    if (IsKeyPressed(KEY_BACKSPACE)) selected_.reset();
    for (int k : {KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_SPACE}) {
        if (IsKeyDown(k)) follow_moon_ = false;
    }
    return true;
}

void ViewerApp::handle_keys() {
    if (IsKeyPressed(KEY_M)) {
        follow_moon_ = !follow_moon_ && moon_in_scene().has_value();
        if (follow_moon_) message_.show("the camera follows the moon (M, or turn it, to stop)");
        else if (!moon_in_scene()) message_.show(scene().moon ? "the moon needs the star's light (not its daily mean)" : "no moon");
        else message_.show("the camera is free");
    }
    if (IsKeyPressed(KEY_N)) toggle(Toggle::Music, 0);
    if (IsKeyPressed(KEY_T) && scene().star_system) {
        clock_.toggle_pause();
        message_.show("time " + TimeSpeed::format(clock_.speed()));
    }

    // Settings. Each key starts from what the panel and the others have changed.
    if (IsKeyPressed(KEY_C)) apply(step_color(settings_, shift_down()));
    if (IsKeyPressed(KEY_K)) apply(switch_color(settings_, ColorMode::Kite));
    if (IsKeyPressed(KEY_P)) apply(switch_color(settings_, ColorMode::Pair));
    if (IsKeyPressed(KEY_H)) apply(step_cut(settings_));
    if (IsKeyPressed(KEY_F5) && settings_.planet) {
        std::ofstream file("planet.params");
        save_parameters(settings_, display_, file);
        message_.show(file ? "parameters saved: planet.params" : "could not write planet.params");
    }
    // On/off settings are switches in the panel (see toggle_setting()).
    if (IsKeyPressed(KEY_F12)) {
        TakeScreenshot("sphorex_viewer.png");
        message_.show("screenshot saved: sphorex_viewer.png");
    }
}

void ViewerApp::select_at(Vector2 screen_pos) {
    select(pick_at(screen_pos));
}

void ViewerApp::select(const std::optional<PickResult>& hit) {
    if (hit) {
        selected_ = hit->cell_index;
        selected_ok_ = verify_pick(scene(), *hit);
    } else {
        selected_.reset();
    }
}

std::optional<PickResult> ViewerApp::pick_at(Vector2 screen_pos) const {
    const Ray ray = GetScreenToWorldRay(screen_pos, camera());
    return pick(scene(), from_rl(ray.position), from_rl(ray.direction));
}

void ViewerApp::update_hover() {
    const Vector2 mouse = GetMousePosition();
    const Camera3D cam = camera();
    const bool moved = !Vector2Equals(mouse, last_mouse_) || !Vector3Equals(cam.position, last_cam_.position) ||
                       !Vector3Equals(cam.target, last_cam_.target);
    if (!moved && !force_pick_) return;
    last_mouse_ = mouse;
    last_cam_ = cam;
    force_pick_ = false;
    if (dragging_ && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;  // skip while rotating
    const auto hit = pick_at(mouse);
    if (hit) {
        hovered_ = hit->cell_index;
        hover_ok_ = verify_pick(scene(), *hit);
    } else {
        hovered_.reset();
    }
}

}  // namespace sphorex::viewer
