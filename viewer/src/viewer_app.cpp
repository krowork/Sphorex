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
    : options_(options), settings_(options.settings), display_(options.display),
      clock_(options.time_days, options.time_speed) {
    if (options.camera) camera_ = *options.camera;
}

int ViewerApp::run() {
    const bool benchmark = options_.benchmark_frames > 0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | (benchmark ? 0 : FLAG_VSYNC_HINT));
    InitWindow(1360, 860, "Sphorex Viewer");
    std::printf("GPU: %s\n", gpu_name());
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
        const bool loaded = load_first_scene();
        if (loaded && options_.surface) start_on_surface();
        if (surface_) surface_->zoom(1.0f / static_cast<float>(options_.surface_zoom));
        follow_moon_ = options_.follow_moon;
        int frame = 0;
        FrameTimes times;
        while (loaded && !WindowShouldClose() && !restart_) {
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

void ViewerApp::request(const ViewSettings& next) {
    if (!updater_.rebuilding()) rebuild_since_ = GetTime();
    updater_.request(next, clock_);
}

const ViewSettings& ViewerApp::wanted() const {
    const ViewSettings* asked = updater_.requested();
    return asked ? *asked : settings_;
}

bool ViewerApp::load_first_scene() {
    rebuild_since_ = GetTime();
    updater_.request(settings_, clock_);
    while (!WindowShouldClose()) {
        if (std::optional<Rebuilt> done = updater_.poll()) {
            if (done->ok()) {
                show_rebuilt(*done, std::nullopt);
                return true;
            }
            std::fprintf(stderr, "not applied: %s\n", done->error.c_str());
            // The defaults of the grid always fit.
            settings_ = ViewSettings{};
            updater_.request(settings_, clock_);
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
    const bool first = scene().cells.empty();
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
    const std::uint64_t seed_before = settings_.config.tectonics.seed;
    settings_ = scene().settings;
    if (auto* prepared = std::any_cast<SceneRenderer::Prepared>(&done.prepared)) {
        renderer_->upload(scene(), std::move(*prepared));
    } else {
        renderer_->upload(scene());
    }
    renderer_->upload_clouds(scene().cloud_layer);
    renderer_->finish_clouds();  // not drawn a frame later: a screenshot may be taken at once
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
}

void ViewerApp::rebuild_edges() {
    // Counted at the tessellation asked for: fewer segments on a fine grid do
    // not make its edges readable.
    const auto per_cell = static_cast<std::size_t>(6 * scene().settings.tessellation + 3);
    edges_hidden_ = scene().cells.size() * per_cell > kEdgeSegmentBudget;
    renderer_->upload_edges(edges_hidden_ ? SceneEdges{} : scene_edges(scene()));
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
    renderer_->finish_clouds();
    // A scene asked for, once it is done (it reads none of the clouds being copied).
    const std::optional<CellId> keep = selected_ ? std::optional(scene().cells[*selected_].cell.id) : std::nullopt;
    if (std::optional<Rebuilt> done = updater_.poll()) show_rebuilt(*done, keep);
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
    return {.settings = wanted(),
            .scene = scene(),
            .display = display_,
            .zoom_percent = camera_.zoom_percent(),
            .edges_hidden = edges_hidden_,
            .weather_held = !clock_.storm_days(),
            .time_days = clock_.days(),
            .time_speed = clock_.speed(),
            .place = calendar_place(),
            .gpus = gpu_labels(options_.gpus),
            .gpu = options_.gpu};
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
    if (id == Toggle::Gpu) {
        if (arg != options_.gpu && arg >= 0 && arg < static_cast<int>(options_.gpus.size()))
            restart_ = Restart{arg, {wanted(), display_, {camera_.yaw, camera_.pitch, camera_.distance}, clock_.days(), clock_.speed(), follow_moon_}};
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
        case Slider::Target::Zoom: camera_.set_zoom_percent(v); return;
        case Slider::Target::TimeSpeed: clock_.set_speed(v); return;
        case Slider::Target::Display: sl.set_display(display_, v); return;
        case Slider::Target::Scene: break;
    }
    ViewSettings next = wanted();
    sl.set(next, v);
    apply({next, sl.label + " = " + sl.format(v)});
}

}  // namespace sphorex::viewer
