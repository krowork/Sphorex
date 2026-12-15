// The viewer's window: its loop, the scene it shows and the changes to it.
#include "viewer_app.hpp"

#include "constellations.hpp"
#include "gl_calls.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr std::size_t kEdgeSegmentBudget = 300'000;

/// The map of the far stars (NASA SVS, Deep Star Maps 2020).
constexpr const char* kStarMap = "starmap.jpg";
/// The streaks of the falling rain and snow (make_precipitation_gifs.py).
constexpr const char* kRainStreaks = "rain.gif";
constexpr const char* kSnowStreaks = "snow.gif";
/// Vivaldi's Four Seasons, one folder or file for each (see music.hpp).
constexpr const char* kMusic = "music";

/// Where the viewer's files are: next to it, else in its sources.
std::string asset_path(const char* name) {
    const std::string near = std::string(GetApplicationDirectory()) + "assets/" + name;
    return FileExists(near.c_str()) ? near : std::string(SPHOREX_VIEWER_ASSETS) + "/" + name;
}

/// Frames of a benchmark that are not timed: the first ones set things up.
constexpr int kWarmUpFrames = 30;
/// A screenshot waits for the finer cells near the eye no more frames than these.
constexpr int kMostScreenshotFrames = 600;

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

}  // namespace

ViewerApp::ViewerApp(const Options& options)
    : options_(options), display_(options.display),
      clock_(options.time_days, options.time_speed) {
    if (options.camera) cameras_.orbit = *options.camera;
}

int ViewerApp::run() {
    const bool benchmark = options_.benchmark_frames > 0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | (benchmark ? 0 : FLAG_VSYNC_HINT));
    InitWindow(1360, 860, "Sphorex Viewer");
    std::printf("GPU: %s\n", gpu_name());
    // The screen sets the pace (FLAG_VSYNC_HINT). Should the driver not wait for
    // it, this keeps the frames from running wild.
    if (!benchmark) SetTargetFPS(std::max(60, 2 * GetMonitorRefreshRate(GetCurrentMonitor())));
    window_.emplace();
    // No music for a screenshot or a benchmark.
    if (options_.screenshot.empty() && !benchmark) {
        std::optional<SeasonMusic>& music = window_->music;
        music.emplace(asset_path(kMusic));
        if (!music->any()) {
            std::fprintf(stderr, "no music of the seasons in %s\n", asset_path(kMusic).c_str());
            music.reset();
        }
    }
    if (!renderer().load_stars(asset_path(kStarMap).c_str())) std::fprintf(stderr, "no star map: %s\n", kStarMap);
    if (!renderer().load_streaks(asset_path(kRainStreaks).c_str(), asset_path(kSnowStreaks).c_str())) {
        std::fprintf(stderr, "no streaks of the rain or the snow: %s, %s\n", kRainStreaks, kSnowStreaks);
    }
    const bool loaded = load_first_scene();
    if (loaded && options_.surface) start_on_surface();
    if (cameras_.surface) cameras_.surface->zoom(1.0f / static_cast<float>(options_.surface_zoom));
    follow_moon_ = options_.follow_moon;
    int frame = 0;
    FrameTimes times;
    while (loaded && !WindowShouldClose() && !restart_) {
        if (!options_.screenshot.empty()) {
            if (frame == 2 && options_.ui) select_at({static_cast<float>(GetScreenWidth()) * 0.5f, static_cast<float>(GetScreenHeight()) * 0.5f});
            // Once the finer cells near the eye are built, if they are wanted.
            if (frame >= 4 && (!renderer().refining() || frame >= kMostScreenshotFrames)) {
                TakeScreenshot(options_.screenshot.c_str());
                break;
            }
        } else if (benchmark) {
            if (frame == options_.benchmark_frames + kWarmUpFrames) {
                times.print();
                break;
            }
            if (frame >= kWarmUpFrames) times.add(GetFrameTime());
            if (cameras_.on_surface()) cameras_.surface->rotate(0.005f, 0.0f);
            else cameras_.orbit.rotate(0.005f, 0.0f);
            refresh_scene();
        } else {
            handle_input();
            refresh_scene();
        }
        if (options_.ui && !cameras_.on_surface()) {
            update_hover();
            panel_.fit(panel_view(), GetScreenWidth(), GetScreenHeight());
        }
        if (follow_moon_ && !cameras_.flying()) {
            // The planet's frame turns once a day: so does the moon around the view.
            if (const std::optional<Vec3> moon = moon_in_scene()) {
                if (cameras_.on_surface()) cameras_.surface->look_at(*moon);
                else cameras_.orbit.aim_beside(*moon, scene().models.planet->sea_radius());
            } else {
                follow_moon_ = false;
            }
        }
        if (window_->music) window_->music->update(music_season(), static_cast<double>(GetFrameTime()));
        draw();
        ++frame;
    }
    window_.reset();
    CloseWindow();
    return EXIT_SUCCESS;
}

void ViewerApp::request(const ViewSettings& next) {
    if (!updater_.rebuilding()) rebuild_since_ = GetTime();
    updater_.request(next, clock_);
}

const ViewSettings& ViewerApp::wanted() const {
    const ViewSettings* asked = updater_.requested();
    return asked ? *asked : settings();
}

bool ViewerApp::load_first_scene() {
    rebuild_since_ = GetTime();
    updater_.request(options_.settings, clock_);
    while (!WindowShouldClose()) {
        if (std::optional<Rebuilt> done = updater_.poll()) {
            if (done->ok()) {
                show_rebuilt(*done, std::nullopt);
                return true;
            }
            std::fprintf(stderr, "not applied: %s\n", done->error.c_str());
            // The defaults of the grid always fit.
            updater_.request(ViewSettings{}, clock_);
        }
        BeginDrawing();
        ClearBackground({0, 0, 0, 255});
        draw_rebuilding();
        EndDrawing();
    }
    return false;
}

void ViewerApp::draw_rebuilding() const {
    const std::optional<RebuildProgress> progress = updater_.rebuilding();
    // A quick one would only flash.
    if (!progress || GetTime() - rebuild_since_ < 0.25) return;
    const bool first = scene().geometry.cells.empty();
    if (!first && !options_.ui) return;  // a clean render
    draw_progress(wanted().planet ? "building the planet" : "building the grid", progress->stage, progress->fraction,
                  first ? GetScreenHeight() / 2 - 30 : 16);
}

void ViewerApp::show_rebuilt(Rebuilt& done, std::optional<CellId> keep) {
    if (!done.ok()) {
        // The panel shows the settings of the scene again.
        message_.show("not applied: " + done.error);
        return;
    }
    if (auto* prepared = std::any_cast<SceneRenderer::Prepared>(&done.prepared)) {
        renderer().upload(scene(), std::move(*prepared));
    } else {
        renderer().upload(scene());
    }
    renderer().upload_clouds(scene().cloud_layer);
    renderer().finish_clouds();  // not drawn a frame later: a screenshot may be taken at once
    rebuild_edges();
    picker_.adopt(scene(), keep);
    if (!surface_fits(settings())) use_surface(false);
    // The ground may have moved, and its columns be others.
    if (cameras_.on_surface()) cameras_.surface->walker.settle(scene());
    // Another planet has nowhere to go back to.
    else if (!settings().planet || done.other_planet) cameras_.surface.reset();
}

void ViewerApp::rebuild_edges() {
    // Counted at the tessellation asked for: fewer segments on a fine grid do
    // not make its edges readable.
    const auto per_cell = static_cast<std::size_t>(6 * scene().settings.tessellation + 3);
    edges_hidden_ = scene().geometry.cells.size() * per_cell > kEdgeSegmentBudget;
    renderer().upload_edges(edges_hidden_ ? SceneEdges{} : scene_edges(scene()));
}

void ViewerApp::apply(const SettingsChange& change) {
    request(change.settings);
    message_.show(change.message);
}

bool ViewerApp::sky_fits() const {
    return display_.faces && clouds_fit(scene().settings) && !scene().cloud_layer.empty();
}

bool ViewerApp::clouds_shown() const { return display_.clouds && sky_fits(); }

bool ViewerApp::rain_shown() const { return display_.rain && sky_fits(); }

void ViewerApp::refresh_scene() {
    // The clouds copied to the GPU since the last frame, before those of the
    // scene, from which they are copied, can change.
    renderer().finish_clouds();
    // A scene asked for, once it is done (it reads none of the clouds being copied).
    const std::optional<CellId> keep = picker_.selected_id(scene());
    if (std::optional<Rebuilt> done = updater_.poll()) show_rebuilt(*done, keep);
    if (cameras_.flying()) return;  // the time is stopped: all the frame is for the drawing
    const auto seconds = static_cast<double>(GetFrameTime());
    if (scene().models.star_system) clock_.advance(seconds);
    // In real time, whatever the speed of the simulated one: it would be a blur.
    if (clock_.speed() > 0.0) {
        streak_seconds_ += seconds;
    }
    const SceneChanges changes = updater_.refresh(clock_, clouds_shown() || rain_shown());
    if (changes.clouds) renderer().upload_clouds(scene().cloud_layer);
    if (changes.colors) renderer().update_colors(scene());
}

RestartState ViewerApp::restart_state() const {
    const OrbitCamera& orbit = cameras_.orbit;
    return {wanted(), display_, {orbit.yaw, orbit.pitch, orbit.distance}, clock_.days(), clock_.speed(), follow_moon_};
}

PanelView ViewerApp::panel_view() const {
    return {.settings = wanted(),
            .scene = scene(),
            .display = display_,
            .zoom_percent = cameras_.orbit.zoom_percent(),
            .edges_hidden = edges_hidden_,
            .weather_held = !clock_.storm_days(),
            .time_days = clock_.days(),
            .time_speed = clock_.speed(),
            .place = calendar_place(),
            .gpus = gpu_labels(options_.gpus),
            .gpu = options_.gpu};
}

Vec3 ViewerApp::calendar_place() const {
    return cameras_.on_surface() && cameras_.surface ? cameras_.surface->walker.up() : kReferencePlace;
}

std::optional<Season> ViewerApp::music_season() const {
    if (!display_.music || !settings().planet || !scene().models.star_system) return std::nullopt;
    return calendar_date(*scene().models.star_system, clock_.days(), calendar_place()).season;
}

void ViewerApp::toggle(Toggle id, int arg) {
    if (id == Toggle::SurfaceCamera) {
        switch_camera();
        return;
    }
    if (id == Toggle::Gpu) {
        if (arg != options_.gpu && arg >= 0 && arg < static_cast<int>(options_.gpus.size())) {
            restart_ = Restart{arg, restart_state()};
        }
        return;
    }
    if (const std::optional<std::string> message = toggle_display(display_, id)) {
        if (!message->empty()) message_.show(*message);
        return;
    }
    const ViewSettings asked = wanted();  // a copy: a request replaces it
    const std::optional<SettingsChange> change = toggle_setting(asked, scene(), saved_grid_, id, arg);
    if (!change) return;
    if (id == Toggle::Planet && !asked.planet) saved_grid_ = asked;
    apply(*change);
}

void ViewerApp::apply_slider(const Slider& sl, double v) {
    switch (sl.target) {
        case Slider::Target::Zoom: cameras_.orbit.set_zoom_percent(v); return;
        case Slider::Target::TimeSpeed: clock_.set_speed(v); return;
        case Slider::Target::Display: sl.set_display(display_, v); return;
        case Slider::Target::Scene: break;
    }
    ViewSettings next = wanted();
    sl.set(next, v);
    apply({next, sl.label + " = " + sl.format(v)});
}

}  // namespace sphorex::viewer
