#include "viewer_app.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <fstream>
#include <limits>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr std::size_t kEdgeSegmentBudget = 300'000;

Vec3 from_rl(const Vector3& v) { return {v.x, v.y, v.z}; }
Vector3 to_rl(const Vec3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

}  // namespace

ViewerApp::ViewerApp(const Options& options) : options_(options), settings_(options.settings) {
    if (options.camera) camera_ = *options.camera;
    show_edges_ = options.edges;
    show_axes_ = options.axes;
    time_days_ = options.time_days;
    time_speed_ = options.time_speed;
    daily_mean_ = options.daily_mean;
    star_light_ = !options.camera_light;
    show_clouds_ = options.clouds;
    show_rain_ = options.rain;
    weather_days_ = options.time_days;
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
                advance_time(GetFrameTime());
                refresh_climate_colors();
                refresh_clouds();
                refresh_water();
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
    const std::optional<CellId> keep = selected_ ? std::optional<CellId>(scene_.cells[*selected_].cell.id)
                                                 : std::nullopt;
    drop_cloud_job();
    try {
        Scene scene = build_scene(next, &scene_);
        scene_ = std::move(scene);
    } catch (const std::exception& e) {
        notify(std::string("not applied: ") + e.what());
        return false;
    }
    settings_ = scene_.settings;
    recolor_climate(scene_, time_days_, storm_days());
    climate_key_ = climate_color_key();
    weather_key_ = weather_key();
    update_water(scene_, time_days_);
    water_update_time_ = GetTime();
    renderer_->upload(scene_);
    update_clouds(scene_, time_days_, weather_days_);
    renderer_->upload_clouds(scene_.cloud_layer);
    cloud_update_time_ = GetTime();
    rebuild_edges();
    hovered_.reset();
    selected_.reset();
    if (keep) {
        for (std::size_t i = 0; i < scene_.cells.size(); ++i) {
            if (scene_.cells[i].cell.id == *keep) selected_ = i;
        }
    }
    force_pick_ = true;
    return true;
}

void ViewerApp::rebuild_edges() {
    std::vector<Vec3> edges;
    const int k = scene_.tessellation_used;
    // Counted at the tessellation asked for: fewer segments on a fine grid do
    // not make its edges readable.
    const auto per_cell = static_cast<std::size_t>(6 * scene_.settings.tessellation + 3);
    edges_hidden_ = scene_.cells.size() * per_cell > kEdgeSegmentBudget;
    if (!edges_hidden_) {
        edges.reserve(scene_.cells.size() * per_cell * 2);
        for (const SceneCell& c : scene_.cells) append_cell_edges(c, k, edges);
    }
    renderer_->upload_edges(edges);
}

void ViewerApp::apply(const ViewSettings& next, const std::string& message) {
    if (rebuild(next)) notify(message);
}

void ViewerApp::notify(std::string message) {
    message_ = std::move(message);
    message_time_ = GetTime();
}

void ViewerApp::advance_time(float dt) {
    if (!scene_.star_system) return;
    const double days = TimeSpeed::days_per_second(time_speed_) * static_cast<double>(dt);
    time_days_ += days;
    // Single clouds cannot be followed when the days fly by: their
    // pattern is then held still and only the cover follows the seasons.
    if (TimeSpeed::days_per_second(time_speed_) <= kWeatherDaysPerSecond) weather_days_ += days;
}

bool ViewerApp::sky_fits() const {
    return show_faces_ && clouds_fit(scene_.settings) && !scene_.cloud_layer.empty();
}

bool ViewerApp::clouds_shown() const { return show_clouds_ && sky_fits(); }

bool ViewerApp::rain_shown() const { return show_rain_ && sky_fits(); }

void ViewerApp::drop_cloud_job() {
    if (cloud_job_.valid()) cloud_job_.wait();
    cloud_job_ = {};
}

void ViewerApp::refresh_clouds() {
    if (cloud_job_.valid()) {
        if (cloud_job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        if (std::optional<CloudUpdate> update = cloud_job_.get()) {
            apply_clouds(scene_, std::move(*update));
            renderer_->upload_clouds(scene_.cloud_layer);
        }
    }
    const CloudLayer& layer = scene_.cloud_layer;
    if (!clouds_shown() && !rain_shown()) {
        // They are not kept up to date: leave none of another time.
        if (!std::isnan(layer.t_days)) clear_clouds(scene_);
        return;
    }
    if (layer.t_days == time_days_ && layer.weather_days == weather_days_) return;
    if (GetTime() - cloud_update_time_ < 1.0 / 15.0) return;
    cloud_update_time_ = GetTime();
    cloud_job_ = std::async(std::launch::async, [&scene = std::as_const(scene_), t = time_days_, w = weather_days_] {
        return compute_clouds(scene, t, w);
    });
}

void ViewerApp::refresh_water() {
    if (!scene_.planet_cells) return;
    if (std::abs(scene_.water_time_days - time_days_) < 1.0) return;
    if (GetTime() - water_update_time_ < 0.25) return;
    water_update_time_ = GetTime();
    if (update_water(scene_, time_days_)) renderer_->update_colors(scene_);
}

long long ViewerApp::climate_color_key() const {
    if (!scene_.climate) return -1;
    const procgen::ClimateMap& z = *scene_.climate;
    return static_cast<long long>(std::floor(time_days_ / z.year_days() * 2.0 * z.samples_per_year()));
}

void ViewerApp::refresh_climate_colors() {
    const long long key = climate_color_key();
    const long long weather = weather_key();
    if (key < 0 || (key == climate_key_ && weather == weather_key_)) return;
    // At most a quarter of the time goes into it, however many the cells.
    const double start = GetTime();
    if (start - climate_recolor_time_ < std::max(0.1, 4.0 * climate_recolor_cost_)) return;
    if (key == climate_key_ && !is_weather_color(scene_.settings.color_mode)) {
        set_moment(scene_, time_days_, storm_days());  // only the cell panel shows the storms
    } else if (recolor_climate(scene_, time_days_, storm_days())) {
        renderer_->update_colors(scene_);
    }
    climate_key_ = key;
    weather_key_ = weather;
    climate_recolor_time_ = start;
    climate_recolor_cost_ = GetTime() - start;
}

std::optional<double> ViewerApp::storm_days() const {
    if (TimeSpeed::days_per_second(time_speed_) > kWeatherDaysPerSecond) return std::nullopt;
    return weather_days_;
}

long long ViewerApp::weather_key() const {
    const std::optional<double> days = storm_days();
    return days ? static_cast<long long>(std::floor(*days * 24.0)) : std::numeric_limits<long long>::min();
}

void ViewerApp::toggle_pause() {
    if (time_speed_ > 0.0) {
        resume_speed_ = time_speed_;
        time_speed_ = 0.0;
    } else {
        time_speed_ = resume_speed_ > 0.0 ? resume_speed_ : TimeSpeed::kDefaultPosition;
    }
    notify("time " + TimeSpeed::format(time_speed_));
}

PanelView ViewerApp::panel_view() const {
    return {.settings = settings_,
            .scene = scene_,
            .zoom_percent = camera_.zoom_percent(),
            .show_edges = show_edges_,
            .show_faces = show_faces_,
            .show_axes = show_axes_,
            .show_clouds = show_clouds_,
            .show_rain = show_rain_,
            .edges_hidden = edges_hidden_,
            .star_light = star_light_,
            .daily_mean = daily_mean_,
            .weather_held = !storm_days(),
            .time_days = time_days_,
            .time_speed = time_speed_};
}

void ViewerApp::toggle(Toggle id, int arg) {
    ViewSettings next = settings_;
    switch (id) {
        case Toggle::RadialMode:
            next.radial_mode = next.radial_mode == RadialMode::Linear ? RadialMode::ConstantVolume : RadialMode::Linear;
            apply(next, std::string("radial mode: ") + to_string(next.radial_mode));
            break;
        case Toggle::Edges: show_edges_ = !show_edges_; break;
        case Toggle::Faces: show_faces_ = !show_faces_; break;
        case Toggle::Axes: show_axes_ = !show_axes_; break;
        case Toggle::Octant: {
            next.octant_mask = static_cast<std::uint8_t>(next.octant_mask ^ (1u << arg));
            char text[64];
            std::snprintf(text, sizeof text, "octant %d %s", arg + 1, ((next.octant_mask >> arg) & 1u) ? "shown" : "hidden");
            apply(next, text);
            break;
        }
        case Toggle::AllOctants:
            next.octant_mask = next.octant_mask == 0xFF ? 0x00 : 0xFF;
            apply(next, next.octant_mask ? "all octants shown" : "all octants hidden");
            break;
        case Toggle::Planet:
            if (next.planet) {
                next = saved_grid_;
                next.planet = false;
                apply(next, "planet off");
            } else {
                saved_grid_ = next;
                next.planet = true;
                apply_planet_grid_defaults(next);
                apply(next, "planet on");
            }
            break;
        case Toggle::SeaMode:
            if (!scene_.planet) break;
            // Switch mode keeping the sea of the settings where it is (not
            // the lower one of an ice age).
            if (const procgen::VoxelPlanet& sea = scene_.glaciation ? *scene_.glaciation->planet() : *scene_.planet;
                next.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction) {
                next.config.voxels.sea = procgen::SeaLevel::at_elevation(sea.sea_level_km());
                apply(next, "sea level by elevation (km)");
            } else {
                next.config.voxels.sea = procgen::SeaLevel::ocean_fraction(sea.ocean_fraction());
                apply(next, "sea level by ocean fraction");
            }
            break;
        case Toggle::Water:
            next.show_water = !next.show_water;
            apply(next, next.show_water ? "water shown" : "water hidden");
            break;
        case Toggle::Clouds:
            show_clouds_ = !show_clouds_;
            notify(show_clouds_ ? "clouds shown" : "clouds hidden");
            break;
        case Toggle::Rain:
            show_rain_ = !show_rain_;
            notify(show_rain_ ? "rain and snow shown" : "rain and snow hidden");
            break;
        case Toggle::Rivers:
            next.show_rivers = !next.show_rivers;
            apply(next, next.show_rivers ? "rivers shown" : "rivers hidden");
            break;
        case Toggle::IceSnow:
            next.config.glacial.snowfall_from_precipitation = !next.config.glacial.snowfall_from_precipitation;
            apply(next, next.config.glacial.snowfall_from_precipitation ? "ice age snow from the rain model"
                                                                        : "ice age snow from the formula");
            break;
        case Toggle::StarRandom: {
            procgen::StarSystemParams& star = next.config.star_system;
            if (star.random) {
                // Keep the orbit and spin the seed gave, now as set values.
                const procgen::StarSystemParams drawn =
                    procgen::resolve_star_system(star, next.config.tectonics.seed);
                star = drawn;
                star.max_eccentricity = next.config.star_system.max_eccentricity;
                star.max_obliquity_deg = next.config.star_system.max_obliquity_deg;
                star.random = false;
                apply(next, "orbit and spin set by hand (kept as the seed drew them)");
            } else {
                star.random = true;
                apply(next, "orbit and spin drawn from the seed");
            }
            break;
        }
        case Toggle::StarLight:
            star_light_ = !star_light_;
            notify(star_light_ ? "lit by the star" : "lit from the camera");
            break;
        case Toggle::DailyMean:
            daily_mean_ = !daily_mean_;
            notify(daily_mean_ ? "starlight averaged over each day" : "instantaneous starlight");
            break;
    }
}

void ViewerApp::apply_slider(const Slider& sl, double v) {
    switch (sl.target) {
        case Slider::Target::Zoom: camera_.set_zoom_percent(v); return;
        case Slider::Target::TimeSpeed: time_speed_ = v; return;
        case Slider::Target::Scene: break;
    }
    ViewSettings next = settings_;
    sl.set(next, v);
    apply(next, sl.label + " = " + sl.format(v));
}

void ViewerApp::handle_input() {
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    ViewSettings next = settings_;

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
        if (Vector2Distance(mouse, press_pos_) > 4.0f || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            dragging_ = true;
        }
        if (dragging_) camera_.rotate(-delta.x * 0.006f, delta.y * 0.006f);
    }
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && !dragging_) select_at(mouse);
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
    if (IsKeyPressed(KEY_T) && scene_.star_system) toggle_pause();

    // Presentation.
    if (IsKeyPressed(KEY_C)) {
        // Planet colour modes are only offered while the planet is shown.
        const int count = next.planet ? kColorModeCount : static_cast<int>(ColorMode::Terrain);
        const int step = shift ? count - 1 : 1;
        next.color_mode = static_cast<ColorMode>((static_cast<int>(next.color_mode) % count + step) % count);
        apply(next, std::string("colour: ") + to_string(next.color_mode));
    }

    // Procedural planet.
    if (next.planet) {
        if (IsKeyPressed(KEY_F5)) {
            std::ofstream file("planet.params");
            procgen::save_parameters(planet_config(next), file);
            notify(file ? "parameters saved: planet.params" : "could not write planet.params");
        }
    }
    if (IsKeyPressed(KEY_K)) {
        next.color_mode = next.color_mode == ColorMode::Kite ? ColorMode::BaseTriangle : ColorMode::Kite;
        apply(next, std::string("colour: ") + to_string(next.color_mode));
    }
    if (IsKeyPressed(KEY_P)) {
        next.color_mode = next.color_mode == ColorMode::Pair ? ColorMode::BaseTriangle : ColorMode::Pair;
        apply(next, std::string("colour: ") + to_string(next.color_mode));
    }

    if (IsKeyPressed(KEY_H)) {
        next.cut = static_cast<HemisphereCut>((static_cast<int>(next.cut) + 1) % kHemisphereCutCount);
        apply(next, std::string("cut: ") + to_string(next.cut));
    }
    // On/off settings are switches in the panel (see toggle()).
    if (IsKeyPressed(KEY_BACKSPACE)) selected_.reset();
    if (IsKeyPressed(KEY_F12)) {
        TakeScreenshot("sphorex_viewer.png");
        notify("screenshot saved: sphorex_viewer.png");
    }
}

void ViewerApp::select_at(Vector2 screen_pos) {
    const auto hit = pick_at(screen_pos);
    if (hit) {
        selected_ = hit->cell_index;
        selected_ok_ = verify_pick(scene_, *hit);
    } else {
        selected_.reset();
    }
}

std::optional<PickResult> ViewerApp::pick_at(Vector2 screen_pos) const {
    const Ray ray = GetScreenToWorldRay(screen_pos, camera_.camera());
    return pick(scene_, from_rl(ray.position), from_rl(ray.direction));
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
        hover_ok_ = verify_pick(scene_, *hit);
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
        const procgen::StarSystem& star = *scene_.star_system;
        lighting.mode = daily_mean_ ? Lighting::Mode::DailyMean : Lighting::Mode::Star;
        lighting.star_direction = star.star_direction(time_days_);
        const double a_over_r = star.params().semi_major_axis_au / star.star_distance_au(time_days_);
        lighting.flux_scale = a_over_r * a_over_r;
    }
    if (show_faces_) renderer_->draw_faces(cam, lighting);
    // With the daily mean the star's position within the day is not
    // shown (it would flicker): only its daily path, which gives the season.
    if (starlit()) draw_star(lighting.star_direction, !daily_mean_);
    if (show_edges_) renderer_->draw_edges(show_faces_ ? kEdge : Color{200, 205, 220, 200});
    if (show_axes_) draw_axes_3d();
    renderer_->draw_clouds(cam, lighting, clouds_shown(), rain_shown());
    // Highlights are drawn on top of everything.
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    std::vector<Vec3> lines;
    if (hovered_ && hovered_ != selected_) {
        append_cell_edges(scene_.cells[*hovered_], scene_.tessellation_used, lines);
        draw_segments(lines, kHover);
        lines.clear();
    }
    if (selected_) {
        append_cell_edges(scene_.cells[*selected_], scene_.tessellation_used, lines);
        draw_segments(lines, kSelected);
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
    EndMode3D();

    if (show_axes_) draw_axis_labels(cam);
    if (options_.ui) {
        panel_.draw(GetMousePosition());
        draw_cell_panel();
        draw_rain_legend();
    }
    draw_message();
    EndDrawing();
}

void ViewerApp::draw_star(const Vec3& dir, bool show_star) const {
    const double distance = 2.2 * settings_.radius;
    const Vector3 p = to_rl(dir * distance);
    // Daily path: the star's declination barely changes within one day.
    const double z = dir.z * distance;
    const double rho = std::sqrt(std::max(0.0, 1.0 - dir.z * dir.z)) * distance;
    std::vector<Vec3> path;
    constexpr int kSegments = 96;
    for (int i = 0; i < kSegments; i += 2) {  // dashed
        const double a0 = 2.0 * kPi * i / kSegments;
        const double a1 = 2.0 * kPi * (i + 1) / kSegments;
        path.push_back({rho * std::cos(a0), rho * std::sin(a0), z});
        path.push_back({rho * std::cos(a1), rho * std::sin(a1), z});
    }
    draw_segments(path, show_star ? Color{255, 210, 90, 110} : Color{255, 210, 90, 200});
    if (!show_star) return;
    DrawSphere(p, 0.06f * static_cast<float>(settings_.radius), {255, 236, 160, 255});
    DrawSphereWires(p, 0.09f * static_cast<float>(settings_.radius), 8, 12, {255, 210, 90, 90});
    const Vector3 sub = to_rl(dir * (settings_.radius * 1.01));
    DrawLine3D(sub, p, {255, 210, 90, 70});
    DrawSphere(sub, 0.012f * static_cast<float>(settings_.radius), {255, 236, 160, 255});
}

void ViewerApp::draw_axes_3d() const {
    const float l = static_cast<float>(settings_.radius * 1.45 + settings_.explode * settings_.radius);
    DrawLine3D({0, 0, 0}, {l, 0, 0}, {230, 80, 80, 255});
    DrawLine3D({0, 0, 0}, {0, l, 0}, {90, 210, 110, 255});
    DrawLine3D({0, 0, 0}, {0, 0, l}, {90, 140, 255, 255});
}

void ViewerApp::draw_axis_labels(const Camera3D& cam) const {
    const float l = static_cast<float>(settings_.radius * 1.5 + settings_.explode * settings_.radius);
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

void ViewerApp::draw_cell_panel() const {
    std::optional<std::size_t> shown = hovered_ ? hovered_ : selected_;
    if (selected_ && !hovered_) shown = selected_;
    if (!shown) return;
    const bool is_selected = shown == selected_;
    const SceneCell& c = scene_.cells[*shown];
    std::vector<std::string> lines = describe_cell(c, scene_);
    const bool ok = is_selected ? selected_ok_ : hover_ok_;
    const int w = 560;
    const int h = static_cast<int>(lines.size() + 2) * kLineHeight + 16;
    const int x = GetScreenWidth() - w - 10;
    draw_panel_box(x, 10, w, h);
    int y = 18;
    draw_text_line(is_selected ? "SELECTED CELL" : "HOVERED CELL  (click to select)", x + 10, y,
              is_selected ? kSelected : kHover);
    for (const std::string& line : lines) draw_text_line(line, x + 10, y);
    draw_text_line(ok ? "core check   point_to_cell(hit) == id  OK" : "core check   point_to_cell(hit) MISMATCH",
              x + 10, y, ok ? Color{120, 220, 130, 255} : Color{255, 90, 90, 255});
}

void ViewerApp::draw_rain_legend() const {
    const ColorMode mode = scene_.settings.color_mode;
    if ((mode != ColorMode::Rain && mode != ColorMode::RainYear) || !scene_.precipitation) return;
    const bool now = mode == ColorMode::Rain;
    static constexpr double kStops[] = {0.0, 0.4, 1.0, 2.0, 4.0, 8.0};  // mm per day
    constexpr int kSwatch = 46;
    const int w = 150 + 6 * kSwatch;
    const int h = (now ? 5 : 4) * kLineHeight + 16;
    const int x = GetScreenWidth() - w - 10;
    const int y0 = GetScreenHeight() - h - 10;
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
                const double v = now ? kStops[s] : kStops[s] * 365.0 / 1000.0;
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

void ViewerApp::draw_message() const {
    if (message_.empty() || GetTime() - message_time_ > 2.5) return;
    const int w = MeasureText(message_.c_str(), 20) + 24;
    const int x = (GetScreenWidth() - w) / 2;
    const int y = GetScreenHeight() - 50;
    draw_panel_box(x, y, w, 34);
    DrawText(message_.c_str(), x + 12, y + 7, 20, kAccent);
}

}  // namespace sphorex::viewer
