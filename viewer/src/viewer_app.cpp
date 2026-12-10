#include "viewer_app.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <fstream>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr std::size_t kEdgeSegmentBudget = 300'000;

Vec3 from_rl(const Vector3& v) { return {v.x, v.y, v.z}; }

}  // namespace

ViewerApp::ViewerApp(const Options& options)
    : options_(options), settings_(options.settings), display_(options.display),
      clock_(options.time_days, options.time_speed) {
    if (options.camera) camera_ = *options.camera;
}

int ViewerApp::run() {
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1360, 860, "Sphorex Viewer");
    SetTargetFPS(60);
    {
        SceneRenderer renderer;
        renderer_ = &renderer;
        if (!rebuild(settings_)) {
            settings_ = ViewSettings{};
            rebuild(settings_);
        }
        int frame = 0;
        while (!WindowShouldClose()) {
            if (!options_.screenshot.empty()) {
                if (frame == 2 && options_.ui) select_at({static_cast<float>(GetScreenWidth()) * 0.5f, static_cast<float>(GetScreenHeight()) * 0.5f});
                if (frame == 4) {
                    TakeScreenshot(options_.screenshot.c_str());
                    break;
                }
            } else {
                handle_input();
                refresh_scene();
            }
            if (options_.ui) {
                update_hover();
                panel_.fit(panel_view(), GetScreenHeight());
            }
            draw();
            ++frame;
        }
        renderer_ = nullptr;
    }
    CloseWindow();
    return EXIT_SUCCESS;
}

bool ViewerApp::rebuild(const ViewSettings& next) {
    const std::optional<CellId> keep = selected_ ? std::optional<CellId>(scene().cells[*selected_].cell.id)
                                                 : std::nullopt;
    try {
        updater_.rebuild(next, clock_);
    } catch (const std::exception& e) {
        message_.show(std::string("not applied: ") + e.what());
        return false;
    }
    settings_ = scene().settings;
    renderer_->upload(scene());
    renderer_->upload_clouds(scene().cloud_layer);
    rebuild_edges();
    hovered_.reset();
    selected_.reset();
    if (keep) {
        for (std::size_t i = 0; i < scene().cells.size(); ++i) {
            if (scene().cells[i].cell.id == *keep) selected_ = i;
        }
    }
    force_pick_ = true;
    return true;
}

void ViewerApp::rebuild_edges() {
    std::vector<Vec3> edges;
    const int k = scene().tessellation_used;
    // Counted at the tessellation asked for: fewer segments on a fine grid do
    // not make its edges readable.
    const auto per_cell = static_cast<std::size_t>(6 * scene().settings.tessellation + 3);
    edges_hidden_ = scene().cells.size() * per_cell > kEdgeSegmentBudget;
    if (!edges_hidden_) {
        edges.reserve(scene().cells.size() * per_cell * 2);
        for (const SceneCell& c : scene().cells) append_cell_edges(c, k, edges);
    }
    renderer_->upload_edges(edges);
}

void ViewerApp::apply(const SettingsChange& change) {
    if (rebuild(change.settings)) message_.show(change.message);
}

bool ViewerApp::sky_fits() const {
    return display_.faces && clouds_fit(scene().settings) && !scene().cloud_layer.empty();
}

bool ViewerApp::clouds_shown() const { return display_.clouds && sky_fits(); }

bool ViewerApp::rain_shown() const { return display_.rain && sky_fits(); }

void ViewerApp::refresh_scene() {
    if (scene().star_system) clock_.advance(static_cast<double>(GetFrameTime()));
    const SceneChanges changes = updater_.refresh(clock_, clouds_shown() || rain_shown());
    if (changes.clouds) renderer_->upload_clouds(scene().cloud_layer);
    if (changes.colors) {
        const double start = GetTime();
        renderer_->update_colors(scene());
        updater_.set_color_upload_cost(GetTime() - start);
    }
}

PanelView ViewerApp::panel_view() const {
    return {.settings = settings_,
            .scene = scene(),
            .display = display_,
            .zoom_percent = camera_.zoom_percent(),
            .edges_hidden = edges_hidden_,
            .weather_held = !clock_.storm_days(),
            .time_days = clock_.days(),
            .time_speed = clock_.speed()};
}

void ViewerApp::toggle(Toggle id, int arg) {
    if (const std::optional<std::string> message = toggle_display(display_, id)) {
        if (!message->empty()) message_.show(*message);
        return;
    }
    const std::optional<SettingsChange> change = toggle_setting(settings_, scene(), saved_grid_, id, arg);
    if (!change) return;
    if (id == Toggle::Planet && !settings_.planet) saved_grid_ = settings_;
    apply(*change);
}

void ViewerApp::apply_slider(const Slider& sl, double v) {
    switch (sl.target) {
        case Slider::Target::Zoom: camera_.set_zoom_percent(v); return;
        case Slider::Target::TimeSpeed: clock_.set_speed(v); return;
        case Slider::Target::Scene: break;
    }
    ViewSettings next = settings_;
    sl.set(next, v);
    apply({next, sl.label + " = " + sl.format(v)});
}

void ViewerApp::handle_input() {
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

    // The panel first: a press on it never rotates the camera.
    const Vector2 mouse = GetMousePosition();
    const PanelInput ui = panel_.handle({mouse, IsMouseButtonPressed(MOUSE_BUTTON_LEFT),
                                         IsMouseButtonDown(MOUSE_BUTTON_LEFT), GetMouseWheelMove()});
    if (ui.flip) toggle(ui.flip->id, ui.flip->arg);
    for (const PanelInput::Slide& slide : ui.slides) apply_slider(slide.slider, slide.value);
    if (panel_.captures_mouse()) return;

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
        if (dragging_) camera_.rotate(-delta.x * 0.006f, delta.y * 0.006f);
    }
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        if (press_pos_ && !dragging_) select_at(mouse);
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
    if (IsKeyPressed(KEY_T) && scene().star_system) {
        clock_.toggle_pause();
        message_.show("time " + TimeSpeed::format(clock_.speed()));
    }

    // Settings. Each key starts from what the panel and the others have changed.
    if (IsKeyPressed(KEY_C)) apply(step_color(settings_, shift));
    if (IsKeyPressed(KEY_K)) apply(switch_color(settings_, ColorMode::Kite));
    if (IsKeyPressed(KEY_P)) apply(switch_color(settings_, ColorMode::Pair));
    if (IsKeyPressed(KEY_H)) apply(step_cut(settings_));
    if (IsKeyPressed(KEY_F5) && settings_.planet) {
        std::ofstream file("planet.params");
        procgen::save_parameters(planet_config(settings_), file);
        message_.show(file ? "parameters saved: planet.params" : "could not write planet.params");
    }
    // On/off settings are switches in the panel (see toggle_setting()).
    if (IsKeyPressed(KEY_BACKSPACE)) selected_.reset();
    if (IsKeyPressed(KEY_F12)) {
        TakeScreenshot("sphorex_viewer.png");
        message_.show("screenshot saved: sphorex_viewer.png");
    }
}

void ViewerApp::select_at(Vector2 screen_pos) {
    const auto hit = pick_at(screen_pos);
    if (hit) {
        selected_ = hit->cell_index;
        selected_ok_ = verify_pick(scene(), *hit);
    } else {
        selected_.reset();
    }
}

std::optional<PickResult> ViewerApp::pick_at(Vector2 screen_pos) const {
    const Ray ray = GetScreenToWorldRay(screen_pos, camera_.camera());
    return pick(scene(), from_rl(ray.position), from_rl(ray.direction));
}

void ViewerApp::update_hover() {
    const Vector2 mouse = GetMousePosition();
    const Camera3D cam = camera_.camera();
    const bool moved = mouse.x != last_mouse_.x || mouse.y != last_mouse_.y ||
                       cam.position.x != last_cam_.x || cam.position.y != last_cam_.y ||
                       cam.position.z != last_cam_.z;
    if (!moved && !force_pick_) return;
    last_mouse_ = mouse;
    last_cam_ = cam.position;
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

void ViewerApp::draw() {
    const Camera3D cam = camera_.camera();
    BeginDrawing();
    ClearBackground({32, 36, 46, 255});
    BeginMode3D(cam);
    Lighting lighting;
    if (starlit()) {
        const star::StarSystem& star = *scene().star_system;
        lighting.mode = display_.daily_mean ? Lighting::Mode::DailyMean : Lighting::Mode::Star;
        lighting.star_direction = star.star_direction(clock_.days());
        const double a_over_r = star.params().semi_major_axis_au / star.star_distance_au(clock_.days());
        lighting.flux_scale = a_over_r * a_over_r;
    }
    if (display_.faces) renderer_->draw_faces(cam, lighting);
    // With the daily mean the star's position within the day is not
    // shown (it would flicker): only its daily path, which gives the season.
    if (starlit()) draw_star(lighting.star_direction, settings_.radius, !display_.daily_mean);
    if (display_.edges) renderer_->draw_edges(display_.faces ? kEdge : Color{200, 205, 220, 200});
    if (display_.axes) draw_axes_3d(settings_);
    renderer_->draw_clouds(cam, lighting, clouds_shown(), rain_shown());
    // Highlights are drawn on top of everything.
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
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
    rlEnableDepthTest();
    EndMode3D();

    if (display_.axes) draw_axis_labels(settings_, cam);
    if (options_.ui) {
        panel_.draw(GetMousePosition());
        if (const std::optional<std::size_t> shown = hovered_ ? hovered_ : selected_) {
            const bool is_selected = shown == selected_;
            draw_cell_panel(scene(), scene().cells[*shown], is_selected, is_selected ? selected_ok_ : hover_ok_);
        }
        draw_rain_legend(scene());
    }
    message_.draw();
    EndDrawing();
}

}  // namespace sphorex::viewer
