#include "viewer_app.hpp"

#include "constellations.hpp"
#include "parameter_file.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr std::size_t kEdgeSegmentBudget = 300'000;

/// The map of the far stars (NASA SVS, Deep Star Maps 2020), and how bright
/// they are drawn.
constexpr const char* kStarMap = "starmap.jpg";
/// The streaks of the falling rain and snow (make_precipitation_gifs.py).
constexpr const char* kRainStreaks = "rain.gif";
constexpr const char* kSnowStreaks = "snow.gif";
/// Vivaldi's Four Seasons, one folder or file for each (see music.hpp).
constexpr const char* kMusic = "music";
constexpr double kStarBrightness = 1.0;

/// Where the viewer's files are: next to it, else in its sources.
std::string asset_path(const char* name) {
    const std::string near = std::string(GetApplicationDirectory()) + "assets/" + name;
    return FileExists(near.c_str()) ? near : std::string(SPHOREX_VIEWER_ASSETS) + "/" + name;
}


/// Frames of a benchmark that are not timed: the first ones set things up.
constexpr int kWarmUpFrames = 30;

bool shift_down() { return IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT); }

/// Times of the frames of a benchmark.
class FrameTimes {
public:
    void add(float seconds) { ms_.push_back(1000.0 * static_cast<double>(seconds)); }

    void print() {
        if (ms_.empty()) return;
        std::sort(ms_.begin(), ms_.end());
        const double mean = std::accumulate(ms_.begin(), ms_.end(), 0.0) / static_cast<double>(ms_.size());
        std::printf("%zu frames: %.1f fps, %.2f ms on average, %.2f median, %.2f p99\n", ms_.size(), 1000.0 / mean,
                    mean, ms_[ms_.size() / 2], ms_[ms_.size() * 99 / 100]);
    }

private:
    std::vector<double> ms_;
};

Vec3 from_rl(const Vector3& v) { return {v.x, v.y, v.z}; }
Vector3 to_rl(const Vec3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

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

ViewerApp::ViewerApp(const Options& options)
    : options_(options), settings_(options.settings), display_(options.display),
      clock_(options.time_days, options.time_speed) {
    if (options.camera) camera_ = *options.camera;
}

int ViewerApp::run() {
    const bool benchmark = options_.benchmark_frames > 0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | (benchmark ? 0 : FLAG_VSYNC_HINT));
    InitWindow(1360, 860, "Sphorex Viewer");
    // The screen sets the pace (FLAG_VSYNC_HINT). Should the driver not wait for
    // it, this keeps the frames from running wild.
    if (!benchmark) SetTargetFPS(std::max(60, 2 * GetMonitorRefreshRate(GetCurrentMonitor())));
    {
        SceneRenderer renderer;
        SmoothTarget smooth;
        // No music for a screenshot or a benchmark.
        std::optional<SeasonMusic> music;
        if (options_.screenshot.empty() && !benchmark) {
            music.emplace(asset_path(kMusic));
            if (!music->any()) std::fprintf(stderr, "no music of the seasons in %s\n", asset_path(kMusic).c_str());
            else music_ = &*music;
        }
        renderer_ = &renderer;
        smooth_ = &smooth;
        if (!renderer.load_stars(asset_path(kStarMap).c_str())) std::fprintf(stderr, "no star map: %s\n", kStarMap);
        if (!renderer.load_streaks(asset_path(kRainStreaks).c_str(), asset_path(kSnowStreaks).c_str())) {
            std::fprintf(stderr, "no streaks of the rain or the snow: %s, %s\n", kRainStreaks, kSnowStreaks);
        }
        if (!rebuild(settings_)) {
            settings_ = ViewSettings{};
            rebuild(settings_);
        }
        if (options_.surface) start_on_surface();
        if (surface_) surface_->zoom(1.0f / static_cast<float>(options_.surface_zoom));
        follow_moon_ = options_.follow_moon;
        int frame = 0;
        FrameTimes times;
        while (!WindowShouldClose()) {
            if (!options_.screenshot.empty()) {
                if (frame == 2 && options_.ui) select_at({static_cast<float>(GetScreenWidth()) * 0.5f, static_cast<float>(GetScreenHeight()) * 0.5f});
                if (frame == 4) {
                    TakeScreenshot(options_.screenshot.c_str());
                    break;
                }
            } else if (benchmark) {
                if (frame == options_.benchmark_frames + kWarmUpFrames) {
                    times.print();
                    break;
                }
                if (frame >= kWarmUpFrames) times.add(GetFrameTime());
                if (on_surface_) surface_->rotate(0.005f, 0.0f);
                else camera_.rotate(0.005f, 0.0f);
                refresh_scene();
            } else {
                handle_input();
                refresh_scene();
            }
            if (options_.ui && !on_surface_) {
                update_hover();
                panel_.fit(panel_view(), GetScreenWidth(), GetScreenHeight());
            }
            if (follow_moon_ && !flight_) {
                // The planet's frame turns once a day: so does the moon around the view.
                if (const std::optional<Vec3> moon = moon_in_scene()) {
                    if (on_surface_) surface_->look_at(*moon);
                    else camera_.aim_beside(*moon, scene().planet->sea_radius());
                } else {
                    follow_moon_ = false;
                }
            }
            if (music_) music_->update(music_season(), static_cast<double>(GetFrameTime()));
            draw();
            ++frame;
        }
        music_ = nullptr;
        renderer_ = nullptr;
        smooth_ = nullptr;
    }
    CloseWindow();
    return EXIT_SUCCESS;
}

bool ViewerApp::rebuild(const ViewSettings& next) {
    const std::optional<CellId> keep = selected_ ? std::optional<CellId>(scene().cells[*selected_].cell.id)
                                                 : std::nullopt;
    const std::uint64_t seed_before = settings_.config.tectonics.seed;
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
    if (!surface_fits(settings_)) use_surface(false);
    // The ground may have moved, and its columns be others.
    if (on_surface_) surface_->walker.settle(scene());
    // Another planet has nowhere to go back to.
    else if (!settings_.planet || settings_.config.tectonics.seed != seed_before) surface_.reset();
    force_pick_ = true;
    return true;
}

void ViewerApp::rebuild_edges() {
    // Counted at the tessellation asked for: fewer segments on a fine grid do
    // not make its edges readable.
    const auto per_cell = static_cast<std::size_t>(6 * scene().settings.tessellation + 3);
    edges_hidden_ = scene().cells.size() * per_cell > kEdgeSegmentBudget;
    renderer_->upload_edges(edges_hidden_ ? SceneEdges{} : scene_edges(scene()));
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
    if (flight_) return;  // the time is stopped: all the frame is for the drawing
    const auto seconds = static_cast<double>(GetFrameTime());
    if (scene().star_system) clock_.advance(seconds);
    // In real time, whatever the speed of the simulated one: it would be a blur.
    if (clock_.speed() > 0.0) {
        streak_seconds_ += seconds;
    }
    const SceneChanges changes = updater_.refresh(clock_, clouds_shown() || rain_shown());
    if (changes.clouds) renderer_->upload_clouds(scene().cloud_layer);
    if (changes.colors) renderer_->update_colors(scene());
}

PanelView ViewerApp::panel_view() const {
    return {.settings = settings_,
            .scene = scene(),
            .display = display_,
            .zoom_percent = camera_.zoom_percent(),
            .edges_hidden = edges_hidden_,
            .weather_held = !clock_.storm_days(),
            .time_days = clock_.days(),
            .time_speed = clock_.speed(),
            .place = calendar_place()};
}

Vec3 ViewerApp::calendar_place() const {
    return on_surface_ && surface_ ? surface_->walker.up() : kReferencePlace;
}

std::optional<Season> ViewerApp::music_season() const {
    if (!display_.music || !settings_.planet || !scene().star_system) return std::nullopt;
    return calendar_date(*scene().star_system, clock_.days(), calendar_place()).season;
}

void ViewerApp::toggle(Toggle id, int arg) {
    if (id == Toggle::SurfaceCamera) {
        switch_camera();
        return;
    }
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
        case Slider::Target::Display: sl.set_display(display_, v); return;
        case Slider::Target::Scene: break;
    }
    ViewSettings next = settings_;
    sl.set(next, v);
    apply({next, sl.label + " = " + sl.format(v)});
}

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
                   static_cast<double>(dt), shift_down());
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
    if (axes_shown()) draw_axes_3d(settings_);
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

void ViewerApp::draw() {
    const Camera3D cam = camera();
    // On the surface the ground is too near for the planes of the orbit, and a
    // nearer far one keeps the depths precise.
    const std::optional<FlightPath::Point> flying =
        flight_ ? std::optional(flight_->path.at(flight_->share)) : std::nullopt;
    if (flying) {
        const double near = std::min(surface_->near_distance() + 0.1 * flying->clearance, RL_CULL_DISTANCE_NEAR);
        rlSetClipPlanes(near, 10.0 * settings_.radius + flying->pose.eye.length());
    } else if (on_surface_) rlSetClipPlanes(surface_->near_distance(), 10.0 * settings_.radius);
    else rlSetClipPlanes(RL_CULL_DISTANCE_NEAR, RL_CULL_DISTANCE_FAR);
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
    // From orbit the relief is too low for its shadows to be seen, and the sky is black.
    // Between both they come little by little, over the last half of the way down.
    const double arrival = flying ? std::clamp(2.0 * flying->descent - 1.0, 0.0, 1.0) : on_surface_ ? 1.0 : 0.0;
    if (on_surface_ && display_.faces && starlit()) {
        lighting.air = arrival;
        lighting.air_look = display_.air;
        if (lighting.mode == Lighting::Mode::Star) lighting.shadows = lighting.air;
    }
    if (lighting.shadows > 0.0) {
        const Walker& walker = surface_->walker;
        renderer_->cast_shadows(flying ? flying->pose.eye : walker.eye(), flying ? flying->height : walker.eye_height(),
                                lighting.star_direction, clouds_shown(), updater_.cloud_fade());
    }
    BeginDrawing();
    smooth_->begin();
    ClearBackground(settings_.planet && renderer_->has_stars() ? Color{0, 0, 0, 255} : Color{32, 36, 46, 255});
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
        renderer_->draw_faces(cam);
        draw_marks();
        rlDrawRenderBatchActive();
        rlColorMask(true, true, true, true);
        renderer_->draw_clouds(cam, lighting, clouds_shown(), rain_shown(), updater_.cloud_fade(), streak_seconds_,
                               std::lerp(1.0, display_.surface_cloud_density, arrival), arrival);
    }
    if (!on_surface_) draw_highlights();
    EndMode3D();

    if (constellations_shown()) {
        // From outside, the whole ball hides them; from within its air, the ground.
        const double outer = settings_.radius * (1.0 + settings_.explode);
        const double hiding = from_rl(cam.position).length() > outer ? outer : scene().planet->sea_radius();
        draw_constellation_names(lighting.axes_among_stars, hiding, cam, renderer_->stars_seen(cam, lighting));
    }
    if (axes_shown()) draw_axis_labels(settings_, cam);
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
        draw_hint(flight_ ? "Esc: turn back" : "Esc: back to the orbit camera     WASD: walk     Shift: run     Space: jump     wheel: zoom     M: moon     N: music");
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
    EndDrawing();
}

}  // namespace sphorex::viewer
