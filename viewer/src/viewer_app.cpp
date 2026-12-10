#include "viewer_app.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <chrono>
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
                if (scene_.star_system) clock_.advance(static_cast<double>(GetFrameTime()));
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
        message_.show(std::string("not applied: ") + e.what());
        return false;
    }
    settings_ = scene_.settings;
    recolor_climate(scene_, clock_.days(), clock_.storm_days());
    climate_key_ = climate_color_key();
    storm_hour_ = clock_.storm_hour();
    update_water(scene_, clock_.days());
    water_update_time_ = GetTime();
    renderer_->upload(scene_);
    update_clouds(scene_, clock_.days(), clock_.weather_days());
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
    if (rebuild(next)) message_.show(message);
}

bool ViewerApp::sky_fits() const {
    return display_.faces && clouds_fit(scene_.settings) && !scene_.cloud_layer.empty();
}

bool ViewerApp::clouds_shown() const { return display_.clouds && sky_fits(); }

bool ViewerApp::rain_shown() const { return display_.rain && sky_fits(); }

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
    if (layer.t_days == clock_.days() && layer.weather_days == clock_.weather_days()) return;
    if (GetTime() - cloud_update_time_ < 1.0 / 15.0) return;
    cloud_update_time_ = GetTime();
    cloud_job_ = std::async(std::launch::async, [&scene = std::as_const(scene_), clock = clock_] {
        return compute_clouds(scene, clock.days(), clock.weather_days());
    });
}

void ViewerApp::refresh_water() {
    if (!scene_.planet_cells) return;
    if (std::abs(scene_.water_time_days - clock_.days()) < 1.0) return;
    if (GetTime() - water_update_time_ < 0.25) return;
    water_update_time_ = GetTime();
    if (update_water(scene_, clock_.days())) renderer_->update_colors(scene_);
}

long long ViewerApp::climate_color_key() const {
    if (!scene_.climate) return -1;
    const climate::ClimateMap& z = *scene_.climate;
    return static_cast<long long>(std::floor(clock_.days() / z.year_days() * 2.0 * z.samples_per_year()));
}

void ViewerApp::refresh_climate_colors() {
    const long long key = climate_color_key();
    const long long hour = clock_.storm_hour();
    if (key < 0 || (key == climate_key_ && hour == storm_hour_)) return;
    // At most a quarter of the time goes into it, however many the cells.
    const double start = GetTime();
    if (start - climate_recolor_time_ < std::max(0.1, 4.0 * climate_recolor_cost_)) return;
    if (key == climate_key_ && !is_weather_color(scene_.settings.color_mode)) {
        set_moment(scene_, clock_.days(), clock_.storm_days());  // only the cell panel shows the storms
    } else if (recolor_climate(scene_, clock_.days(), clock_.storm_days())) {
        renderer_->update_colors(scene_);
    }
    climate_key_ = key;
    storm_hour_ = hour;
    climate_recolor_time_ = start;
    climate_recolor_cost_ = GetTime() - start;
}

PanelView ViewerApp::panel_view() const {
    return {.settings = settings_,
            .scene = scene_,
            .display = display_,
            .zoom_percent = camera_.zoom_percent(),
            .edges_hidden = edges_hidden_,
            .weather_held = !clock_.storm_days(),
            .time_days = clock_.days(),
            .time_speed = clock_.speed()};
}

void ViewerApp::toggle(Toggle id, int arg) {
    ViewSettings next = settings_;
    switch (id) {
        case Toggle::RadialMode:
            next.radial_mode = next.radial_mode == RadialMode::Linear ? RadialMode::ConstantVolume : RadialMode::Linear;
            apply(next, std::string("radial mode: ") + to_string(next.radial_mode));
            break;
        case Toggle::Edges: display_.edges = !display_.edges; break;
        case Toggle::Faces: display_.faces = !display_.faces; break;
        case Toggle::Axes: display_.axes = !display_.axes; break;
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
            if (const terrain::VoxelPlanet& sea = scene_.glaciation ? *scene_.glaciation->planet() : *scene_.planet;
                next.config.voxels.sea.mode == terrain::SeaLevel::Mode::OceanFraction) {
                next.config.voxels.sea = terrain::SeaLevel::at_elevation(sea.sea_level_km());
                apply(next, "sea level by elevation (km)");
            } else {
                next.config.voxels.sea = terrain::SeaLevel::ocean_fraction(sea.ocean_fraction());
                apply(next, "sea level by ocean fraction");
            }
            break;
        case Toggle::Water:
            next.show_water = !next.show_water;
            apply(next, next.show_water ? "water shown" : "water hidden");
            break;
        case Toggle::Clouds:
            display_.clouds = !display_.clouds;
            message_.show(display_.clouds ? "clouds shown" : "clouds hidden");
            break;
        case Toggle::Rain:
            display_.rain = !display_.rain;
            message_.show(display_.rain ? "rain and snow shown" : "rain and snow hidden");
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
            star::StarSystemParams& star = next.config.star_system;
            if (star.random) {
                // Keep the orbit and spin the seed gave, now as set values.
                const star::StarSystemParams drawn =
                    star::resolve_star_system(star, next.config.tectonics.seed);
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
            display_.star_light = !display_.star_light;
            message_.show(display_.star_light ? "lit by the star" : "lit from the camera");
            break;
        case Toggle::DailyMean:
            display_.daily_mean = !display_.daily_mean;
            message_.show(display_.daily_mean ? "starlight averaged over each day" : "instantaneous starlight");
            break;
    }
}

void ViewerApp::apply_slider(const Slider& sl, double v) {
    switch (sl.target) {
        case Slider::Target::Zoom: camera_.set_zoom_percent(v); return;
        case Slider::Target::TimeSpeed: clock_.set_speed(v); return;
        case Slider::Target::Scene: break;
    }
    ViewSettings next = settings_;
    sl.set(next, v);
    apply(next, sl.label + " = " + sl.format(v));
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
    ViewSettings next = settings_;  // with what the panel has just changed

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
    if (IsKeyPressed(KEY_T) && scene_.star_system) {
        clock_.toggle_pause();
        message_.show("time " + TimeSpeed::format(clock_.speed()));
    }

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
            message_.show(file ? "parameters saved: planet.params" : "could not write planet.params");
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
        message_.show("screenshot saved: sphorex_viewer.png");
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
        const star::StarSystem& star = *scene_.star_system;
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

    if (display_.axes) draw_axis_labels(settings_, cam);
    if (options_.ui) {
        panel_.draw(GetMousePosition());
        if (const std::optional<std::size_t> shown = hovered_ ? hovered_ : selected_) {
            const bool is_selected = shown == selected_;
            draw_cell_panel(scene_, scene_.cells[*shown], is_selected, is_selected ? selected_ok_ : hover_ok_);
        }
        draw_rain_legend(scene_);
    }
    message_.draw();
    EndDrawing();
}

}  // namespace sphorex::viewer
