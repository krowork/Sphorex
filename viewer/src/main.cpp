// Sphorex Viewer — interactive raylib window to inspect and debug the Sphorex
// spherical grid: 8 octants → 48 right spherical triangles → n bisections →
// M radial shells.
//
// Usage: sphorex_viewer [--depth n] [--shells m] [--linear] [--rmin r]
//                       [--explode e] [--shrink s] [--cut x|y|z] [--color 0-15]
//                       [--planet] [--seed n] [--plates n] [--continental f]
//                       [--ocean f | --sea-level km] [--elev-min km] [--elev-max km]
//                       [--equalization 0-1] [--set name=value]... [--params file]
//                       [--print-params] [--no-water] [--no-edges] [--no-axes] [--no-ui]
//                       [--view yaw pitch distance] [--time days] [--time-speed 0-100]
//                       [--daily-mean] [--camera-light] [--no-clouds] [--no-rivers]
//                       [--ice-age kyr]
//                       [--screenshot file.png]
//
// --planet shows a procedural tectonic planet on the grid (it first switches
// the grid to planet defaults; later grid options still override them).
// The planet is lit by its star: the planet stays still and the star moves
// across its sky (orbit + spin, see sphorex/procgen/star_system.hpp). --time
// sets the simulated time in days and --time-speed the position of the time
// speed slider (0 = stopped). --daily-mean lights the planet with the star's
// irradiance averaged over one day instead of the instantaneous one, which
// shows the seasons without the flicker of fast days. --camera-light lights
// the planet from the camera instead, so the night side shows its colours.
//
// The star also drives the planet's climate (sphorex/procgen/climate_map.hpp,
// land and sea): the colour modes "climate: temperature" and "climate: ice
// and snow" follow the time, so ice caps grow in winter and shrink in summer
// and continents swing more than the sea. The luminosity, greenhouse and
// start temperature sliders rebuild the climate only (the terrain is kept).
// Sea ice grows and melts with the seasons. The "ice age" slider (or
// --ice-age kyr) runs that many thousand years of orbital cycles, growing and
// melting ice sheets on land (sphorex/procgen/glaciation.hpp), and shows the
// climate at the end. The precipitation modes show the rain and snow of the
// moment and of the year (sphorex/procgen/precipitation.hpp): wet tropics,
// subtropical and continental deserts, rainy windward coasts. The clouds of
// that model, drawn from the seed (sphorex/procgen/clouds.hpp), drift over
// the planet on a translucent deck (--no-clouds hides it). The rain and the
// mountains' snow run off into rivers and lakes (sphorex/procgen/rivers.hpp),
// drawn as ribbons over the columns that swell with the seasons' discharge,
// fall down the steps of the terrain and freeze in winter (--no-rivers hides
// them).
//
// --screenshot renders a few frames, selects the cell under the screen centre,
// saves the image and exits (useful for automated smoke tests). With --no-ui
// the panels are hidden and no cell is selected, for clean renders.
#include "renderer.hpp"
#include "scene.hpp"

#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr int kFontSize = 18;
constexpr int kLineHeight = 21;
constexpr std::size_t kEdgeSegmentBudget = 300'000;
/// Fastest time speed (days per second) at which the clouds' pattern moves.
constexpr double kWeatherDaysPerSecond = 2.0;
constexpr Color kPanel = {12, 14, 20, 200};
constexpr Color kText = {225, 230, 240, 255};
constexpr Color kDim = {150, 158, 175, 255};
constexpr Color kAccent = {255, 205, 70, 255};
constexpr Color kEdge = {20, 22, 30, 150};
constexpr Color kHover = {255, 255, 255, 255};
constexpr Color kSelected = {255, 205, 40, 255};

Vec3 from_rl(const Vector3& v) { return {v.x, v.y, v.z}; }
Vector3 to_rl(const Vec3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

/// Time speed slider: position 0 stops the time; positions 1..100 go
/// logarithmically from 1 simulated minute to 100 simulated days per second.
struct TimeSpeed {
    static constexpr double kMaxPosition = 100.0;
    static constexpr double kDefaultPosition = 35.0;  // about 1 hour per second

    [[nodiscard]] static double days_per_second(double position) {
        if (position <= 0.0) return 0.0;
        const double lo = std::log10(1.0 / 1440.0);
        const double hi = std::log10(100.0);
        const double t = (std::min(position, kMaxPosition) - 1.0) / (kMaxPosition - 1.0);
        return std::pow(10.0, lo + (hi - lo) * t);
    }

    [[nodiscard]] static std::string format(double position) {
        const double d = days_per_second(position);
        char b[48];
        if (d <= 0.0) return "stopped";
        if (d < 1.0 / 24.0) std::snprintf(b, sizeof b, "%.1f min/s", d * 1440.0);
        else if (d < 1.0) std::snprintf(b, sizeof b, "%.2f h/s", d * 24.0);
        else std::snprintf(b, sizeof b, "%.1f days/s", d);
        return b;
    }
};

/// Orbit camera around the origin with z up (Sphorex's natural frame).
struct OrbitCamera {
    float yaw = 0.85f;
    float pitch = 0.42f;
    float distance = 3.4f;

    void reset() { *this = OrbitCamera{}; }

    void rotate(float d_yaw, float d_pitch) {
        yaw += d_yaw;
        pitch = std::clamp(pitch + d_pitch, -1.55f, 1.55f);
    }

    static constexpr float kMinDistance = 0.3f;
    static constexpr float kMaxDistance = 40.0f;

    void zoom(float factor) { distance = std::clamp(distance * factor, kMinDistance, kMaxDistance); }

    /// Zoom as a percentage (0 = farthest, 100 = closest) on a logarithmic
    /// scale, so every step of the slider zooms by the same factor.
    [[nodiscard]] double zoom_percent() const {
        return 100.0 * std::log(distance / kMaxDistance) / std::log(kMinDistance / kMaxDistance);
    }
    void set_zoom_percent(double percent) {
        distance = static_cast<float>(kMaxDistance * std::pow(kMinDistance / kMaxDistance, percent / 100.0));
        distance = std::clamp(distance, kMinDistance, kMaxDistance);
    }

    [[nodiscard]] Camera3D camera() const {
        Camera3D cam{};
        cam.position = {distance * std::cos(pitch) * std::cos(yaw), distance * std::cos(pitch) * std::sin(yaw),
                        distance * std::sin(pitch)};
        cam.target = {0.0f, 0.0f, 0.0f};
        cam.up = {0.0f, 0.0f, 1.0f};
        cam.fovy = 45.0f;
        cam.projection = CAMERA_PERSPECTIVE;
        return cam;
    }
};

struct Options {
    ViewSettings settings;
    std::string screenshot;
    std::optional<OrbitCamera> camera;
    bool edges = true;
    bool axes = true;
    bool ui = true;
    bool print_params = false;
    double time_days = 0.0;
    double time_speed = TimeSpeed::kDefaultPosition;
    bool daily_mean = false;
    bool camera_light = false;
    bool clouds = true;
    bool rivers = true;
};

/// Applies `name=value` to the full planet configuration (grid included).
void set_param(ViewSettings& settings, std::string_view assignment) {
    procgen::PlanetConfig config = planet_config(settings);
    procgen::set_parameter(config, assignment);
    set_planet_config(settings, config);
}

Options parse_args(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--planet") {
            opt.settings.planet = true;
            apply_planet_grid_defaults(opt.settings);
        }
    }
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (arg == "--depth") opt.settings.depth = std::atoi(next());
        else if (arg == "--shells") opt.settings.num_shells = static_cast<std::uint32_t>(std::max(1, std::atoi(next())));
        else if (arg == "--linear") opt.settings.radial_mode = RadialMode::Linear;
        else if (arg == "--rmin") opt.settings.r_min = std::atof(next());
        else if (arg == "--explode") opt.settings.explode = std::atof(next());
        else if (arg == "--shrink") opt.settings.shrink = std::atof(next());
        else if (arg == "--color") opt.settings.color_mode = static_cast<ColorMode>(std::clamp(std::atoi(next()), 0, kColorModeCount - 1));
        else if (arg == "--cut") {
            const std::string axis = next();
            opt.settings.cut = axis == "x" ? HemisphereCut::PositiveX
                             : axis == "y" ? HemisphereCut::PositiveY
                             : axis == "z" ? HemisphereCut::PositiveZ
                                           : HemisphereCut::None;
        }
        else if (arg == "--planet") {}
        else if (arg == "--seed") opt.settings.config.tectonics.seed = std::strtoull(next(), nullptr, 10);
        else if (arg == "--plates") opt.settings.config.tectonics.plate_count = std::atoi(next());
        else if (arg == "--continental") opt.settings.config.tectonics.continental_fraction = std::atof(next());
        else if (arg == "--ocean") opt.settings.config.voxels.sea = procgen::SeaLevel::ocean_fraction(std::atof(next()));
        else if (arg == "--sea-level") opt.settings.config.voxels.sea = procgen::SeaLevel::at_elevation(std::atof(next()));
        else if (arg == "--elev-min") {
            opt.settings.config.voxels.min_elevation_km = std::atof(next());
            opt.settings.config.voxels.fit_elevation_range = false;
        }
        else if (arg == "--elev-max") {
            opt.settings.config.voxels.max_elevation_km = std::atof(next());
            opt.settings.config.voxels.fit_elevation_range = false;
        }
        else if (arg == "--set") set_param(opt.settings, next());
        else if (arg == "--params") {
            const char* path = next();
            std::ifstream file(path);
            if (!file) throw std::invalid_argument(std::string("cannot open ") + path);
            procgen::PlanetConfig config = planet_config(opt.settings);
            procgen::load_parameters(config, file);
            set_planet_config(opt.settings, config);
        }
        else if (arg == "--print-params") opt.print_params = true;
        else if (arg == "--equalization") opt.settings.config.voxels.equalization = std::atof(next());
        else if (arg == "--no-water") opt.settings.show_water = false;
        else if (arg == "--no-edges") opt.edges = false;
        else if (arg == "--no-axes") opt.axes = false;
        else if (arg == "--no-ui") opt.ui = false;
        else if (arg == "--view") {
            OrbitCamera cam;
            cam.yaw = static_cast<float>(std::atof(next()));
            cam.pitch = static_cast<float>(std::atof(next()));
            cam.distance = static_cast<float>(std::atof(next()));
            opt.camera = cam;
        }
        else if (arg == "--time") opt.time_days = std::atof(next());
        else if (arg == "--time-speed") opt.time_speed = std::clamp(std::atof(next()), 0.0, TimeSpeed::kMaxPosition);
        else if (arg == "--daily-mean") opt.daily_mean = true;
        else if (arg == "--camera-light") opt.camera_light = true;
        else if (arg == "--no-clouds") opt.clouds = false;
        else if (arg == "--no-rivers") opt.rivers = false;
        else if (arg == "--ice-age") opt.settings.glacial_kyr = std::atof(next());
        else if (arg == "--screenshot") opt.screenshot = next();
        else std::fprintf(stderr, "ignoring unknown argument: %s\n", arg.c_str());
    }
    return opt;
}

class ViewerApp {
public:
    explicit ViewerApp(const Options& options) : options_(options), settings_(options.settings) {
        if (options.camera) camera_ = *options.camera;
        show_edges_ = options.edges;
        show_axes_ = options.axes;
        time_days_ = options.time_days;
        time_speed_ = options.time_speed;
        daily_mean_ = options.daily_mean;
        star_light_ = !options.camera_light;
        show_clouds_ = options.clouds;
        show_rivers_ = options.rivers;
        weather_days_ = options.time_days;
    }

    int run() {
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
                    refresh_rivers();
                }
                if (options_.ui) {
                    update_hover();
                    fit_panel();
                }
                draw();
                ++frame;
            }
            renderer_ = nullptr;
        }
        CloseWindow();
        return EXIT_SUCCESS;
    }

private:
    // ------------------------------------------------------------------ scene
    bool rebuild(const ViewSettings& next) {
        const std::optional<CellId> keep = selected_ ? std::optional<CellId>(scene_.cells[*selected_].cell.id)
                                                     : std::nullopt;
        try {
            Scene scene = build_scene(next, &scene_);
            scene_ = std::move(scene);
        } catch (const std::exception& e) {
            notify(std::string("not applied: ") + e.what());
            return false;
        }
        settings_ = scene_.settings;
        recolor_climate(scene_, time_days_);
        climate_key_ = climate_color_key();
        renderer_->upload(scene_);
        update_clouds(scene_, time_days_, weather_days_);
        renderer_->upload_clouds(scene_.cloud_layer);
        cloud_update_time_ = GetTime();
        update_rivers(scene_, time_days_);
        renderer_->upload_rivers(scene_.river_layer);
        river_update_time_ = GetTime();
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

    void rebuild_edges() {
        edges_.clear();
        const int k = scene_.tessellation_used;
        const std::size_t per_cell = static_cast<std::size_t>(6 * k + 3);
        edges_hidden_ = scene_.cells.size() * per_cell > kEdgeSegmentBudget;
        if (edges_hidden_) return;
        edges_.reserve(scene_.cells.size() * per_cell * 2);
        for (const SceneCell& c : scene_.cells) append_cell_edges(c, k, edges_);
    }

    void apply(const ViewSettings& next, const std::string& message) {
        if (rebuild(next)) notify(message);
    }

    void notify(std::string message) {
        message_ = std::move(message);
        message_time_ = GetTime();
    }

    // ------------------------------------------------------------------- time
    /// The star lights the planet (planet shown and star light switched on).
    [[nodiscard]] bool starlit() const { return star_light_ && scene_.star_system.has_value(); }

    void advance_time(float dt) {
        if (!scene_.star_system) return;
        const double days = TimeSpeed::days_per_second(time_speed_) * static_cast<double>(dt);
        time_days_ += days;
        // Single clouds cannot be followed when the days fly by: their
        // pattern is then held still and only the cover follows the seasons.
        if (TimeSpeed::days_per_second(time_speed_) <= kWeatherDaysPerSecond) weather_days_ += days;
    }

    /// The cloud deck is drawn (switched on, faces shown and the planet whole).
    [[nodiscard]] bool clouds_shown() const {
        return show_clouds_ && show_faces_ && clouds_fit(scene_.settings) && !scene_.cloud_layer.empty();
    }

    /// Moves the clouds to the current time, at most fifteen times a second
    /// (every vertex of the deck samples the clouds).
    void refresh_clouds() {
        if (!clouds_shown()) return;
        const CloudLayer& layer = scene_.cloud_layer;
        if (layer.t_days == time_days_ && layer.weather_days == weather_days_) return;
        if (GetTime() - cloud_update_time_ < 1.0 / 15.0) return;
        cloud_update_time_ = GetTime();
        if (update_clouds(scene_, time_days_, weather_days_)) renderer_->update_cloud_colors(scene_.cloud_layer);
    }

    /// The rivers are drawn (switched on, faces shown and the planet whole).
    [[nodiscard]] bool rivers_shown() const {
        return show_rivers_ && show_faces_ && clouds_fit(scene_.settings) && scene_.rivers;
    }

    /// Swells and shrinks the rivers with the seasons, at most four times a
    /// second and when at least a day has passed.
    void refresh_rivers() {
        if (!rivers_shown()) return;
        if (std::abs(scene_.river_layer.t_days - time_days_) < 1.0) return;
        if (GetTime() - river_update_time_ < 0.25) return;
        river_update_time_ = GetTime();
        update_rivers(scene_, time_days_);
        renderer_->upload_rivers(scene_.river_layer);
    }

    /// Climate snapshot shown by the colours, in half snapshots (changes as
    /// the time runs; -1 when the colours do not follow the climate).
    [[nodiscard]] long long climate_color_key() const {
        if (!is_climate_color(scene_.settings.color_mode) || !scene_.climate) return -1;
        const procgen::ClimateMap& z = *scene_.climate;
        return static_cast<long long>(std::floor(time_days_ / z.year_days() * 2.0 * z.samples_per_year()));
    }

    /// Recolours the planet when the climate colours are out of date, at most
    /// ten times a second (a recolour rewrites every vertex colour).
    void refresh_climate_colors() {
        const long long key = climate_color_key();
        if (key < 0 || key == climate_key_ || GetTime() - climate_recolor_time_ < 0.1) return;
        climate_key_ = key;
        climate_recolor_time_ = GetTime();
        if (recolor_climate(scene_, time_days_)) renderer_->update_colors(scene_);
    }

    /// Stops the time, or restarts it at the speed it had before.
    void toggle_pause() {
        if (time_speed_ > 0.0) {
            resume_speed_ = time_speed_;
            time_speed_ = 0.0;
        } else {
            time_speed_ = resume_speed_ > 0.0 ? resume_speed_ : TimeSpeed::kDefaultPosition;
        }
        notify("time " + TimeSpeed::format(time_speed_));
    }

    // ------------------------------------------------------------------ input
    void handle_input() {
        const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        ViewSettings next = settings_;

        // Sliders first: a press on the panel never rotates the camera.
        const Vector2 mouse = GetMousePosition();
        const bool ui_wheel = handle_sliders(mouse);
        if (ui_capture_) return;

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
        const float wheel = ui_wheel ? 0.0f : GetMouseWheelMove();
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


    // ---------------------------------------------------------------- sliders
    /// A numeric setting edited with a horizontal slider in the status panel.
    struct Slider {
        std::string label;
        double min = 0.0;
        double max = 1.0;
        double step = 1.0;
        double value = 0.0;
        /// true: applied while dragging (cheap); false: applied on release
        /// (the planet or the grid is rebuilt).
        bool live = false;
        std::function<std::string(double)> format;
        std::function<void(ViewSettings&, double)> set;
        /// What the slider changes: the scene (rebuilt), or only a view state.
        enum class Target { Scene, Zoom, TimeSpeed };
        Target target = Target::Scene;

        [[nodiscard]] double snap(double v) const {
            v = std::clamp(v, min, max);
            return step > 0.0 ? std::clamp(min + std::round((v - min) / step) * step, min, max) : v;
        }
    };

    /// What a switch in the status panel turns on or off.
    enum class Toggle { RadialMode, Edges, Faces, Axes, Octant, AllOctants, Planet, SeaMode, Water, Clouds, Rivers, IceSnow, StarRandom, StarLight, DailyMean };

    /// Sections of the status panel; a click on a section's header folds or
    /// unfolds it.
    enum class Section { View, Planet, Tectonics, Relief, Star, Climate, ClimateModel, IceAge, Weather, RainModel, Rivers,
                         Help };
    static constexpr std::size_t kSectionCount = 12;

    /// An on/off control: a pill (or, compact, a small box with the label
    /// inside) followed by its label. `rect` covers the whole clickable area.
    struct Switch {
        Toggle id;
        int arg = 0;  ///< octant index for Toggle::Octant
        bool on = false;
        std::string label;
        bool box = false;
        Rectangle rect{};
        /// Two-option switch: `label` is the off option and `alt` the on
        /// option; both are shown and the active one is highlighted.
        std::string alt;
    };

    static constexpr int kPillWidth = 34;
    static constexpr int kPillHeight = 16;
    static constexpr int kBoxSize = 18;

    /// Applies a switch.
    void toggle(Toggle id, int arg) {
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
                // Switch mode keeping the current sea where it is.
                if (next.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction) {
                    next.config.voxels.sea = procgen::SeaLevel::at_elevation(scene_.planet->sea_level_km());
                    apply(next, "sea level by elevation (km)");
                } else {
                    next.config.voxels.sea = procgen::SeaLevel::ocean_fraction(scene_.planet->ocean_fraction());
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
            case Toggle::Rivers:
                show_rivers_ = !show_rivers_;
                notify(show_rivers_ ? "rivers shown" : "rivers hidden");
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

    /// Folds or unfolds a section; an unfolded one becomes the newest.
    void toggle_section(Section id) {
        const auto i = static_cast<std::size_t>(id);
        section_open_[i] = !section_open_[i];
        std::erase(opened_, id);
        if (section_open_[i]) opened_.push_back(id);
        fit_panel();
    }

    /// Folds the sections opened longest ago until the status panel fits
    /// the window (the newest one stays open even if it alone does not).
    void fit_panel() {
        const std::vector<Slider> list = sliders();
        while (opened_.size() > 1) {
            const std::size_t rows = build_panel(list).rows.size();
            const int bottom = kPanelY + static_cast<int>(rows) * kLineHeight + 16;
            if (bottom <= GetScreenHeight() - 10) return;
            section_open_[static_cast<std::size_t>(opened_.front())] = false;
            opened_.erase(opened_.begin());
        }
    }

    /// One line of the status panel: text, or a slider (index into sliders),
    /// or the header of a section.
    struct Row {
        std::string text;
        Color color = kText;
        int slider = -1;
        int section = -1;  ///< Section of a header row
    };

    /// The status panel: its rows and the switches placed on them.
    struct Panel {
        std::vector<Row> rows;
        std::vector<Switch> switches;
    };


    static constexpr int kPanelX = 10;
    static constexpr int kPanelY = 10;
    static constexpr int kPanelWidth = 510;
    static constexpr int kTrackX0 = kPanelX + 150;
    static constexpr int kTrackX1 = kPanelX + 300;

    static std::string fmt(const char* f, double v) {
        char b[64];
        std::snprintf(b, sizeof b, f, v);
        return b;
    }

    [[nodiscard]] std::vector<Slider> sliders() const {
        const ViewSettings& s = settings_;
        std::vector<Slider> out;
        auto integer = [](double v) { return fmt("%.0f", v); };
        out.push_back({"zoom", 0, 100, 0.5, camera_.zoom_percent(), true,
                       [](double v) {
                           OrbitCamera c;
                           c.set_zoom_percent(v);
                           return fmt("%.0f%%", v) + fmt("  (distance %.2f)", static_cast<double>(c.distance));
                       },
                       [](ViewSettings&, double) {}, Slider::Target::Zoom});
        out.push_back({"depth n", 0, kMaxDepth, 1, double(s.depth), false, integer,
                       [](ViewSettings& n, double v) { n.depth = int(v); }});
        out.push_back({"shells M", 1, double(kMaxShells), 1, double(s.num_shells), false, integer,
                       [](ViewSettings& n, double v) { n.num_shells = std::uint32_t(v); }});
        out.push_back({s.planet ? "relief r_min" : "r_min", s.planet ? 0.3 : 0.0, 0.95, 0.01, s.r_min, false,
                       [](double v) { return fmt("%.2f", v); },
                       [](ViewSettings& n, double v) { n.r_min = v; }});
        out.push_back({"tessellation", 1, 8, 1, double(s.tessellation), false, integer,
                       [](ViewSettings& n, double v) { n.tessellation = int(v); }});
        out.push_back({"explode", 0, 3, 0.05, s.explode, true, [](double v) { return fmt("%.2f", v); },
                       [](ViewSettings& n, double v) { n.explode = v; }});
        out.push_back({"shrink", 0.05, 1, 0.05, s.shrink, true, [](double v) { return fmt("%.2f", v); },
                       [](ViewSettings& n, double v) { n.shrink = v; }});
        out.push_back({"shell filter", -1, double(s.num_shells) - 1, 1, double(s.shell_filter), true,
                       [](double v) { return v < 0 ? std::string("all") : "only " + fmt("%.0f", v); },
                       [](ViewSettings& n, double v) { n.shell_filter = int(v); }});
        if (!s.planet || !scene_.planet) return out;

        const procgen::TectonicParams& t = s.config.tectonics;
        // Captured by value: applying a slider replaces scene_.
        const std::shared_ptr<const procgen::VoxelPlanet> pp = scene_.planet;
        const procgen::VoxelPlanet& planet = *pp;
        out.push_back({"seed", 1, std::max(1000.0, double(t.seed)), 1, double(t.seed), false, integer,
                       [](ViewSettings& n, double v) { n.config.tectonics.seed = std::uint64_t(v); }});
        out.push_back({"plates", 2, std::max(64.0, double(t.plate_count)), 1, double(t.plate_count), false, integer,
                       [](ViewSettings& n, double v) { n.config.tectonics.plate_count = int(v); }});
        out.push_back({"continental", 0, 1, 0.01, t.continental_fraction, false,
                       [pp](double v) {
                           return fmt("%.0f%%", v * 100.0) + fmt(" (got %.0f%%)", pp->continental_fraction() * 100.0);
                       },
                       [](ViewSettings& n, double v) { n.config.tectonics.continental_fraction = v; }});
        // The sea moves in whole shells and keeps the terrain (cheap: live).
        const std::uint32_t shells = planet.grid().layers().num_shells();
        const bool by_fraction = s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction;
        out.push_back({by_fraction ? "sea (ocean %)" : "sea (km)", 0, double(shells), 1, double(planet.sea_shells()),
                       true,
                       [pp](double v) {
                           const auto k = static_cast<std::uint32_t>(v);
                           return fmt("%.2f km", pp->elevation_of(pp->grid().layers().boundary(k))) +
                                  fmt("  ocean %.0f%%", pp->flooded_fraction(k) * 100.0);
                       },
                       [pp, by_fraction](ViewSettings& n, double v) {
                           const auto k = static_cast<std::uint32_t>(v);
                           n.config.voxels.sea =
                               by_fraction ? procgen::SeaLevel::ocean_fraction(pp->flooded_fraction(k))
                                           : procgen::SeaLevel::at_elevation(
                                                 pp->elevation_of(pp->grid().layers().boundary(k)));
                       }});
        out.push_back({"equalization", 0, 1, 0.05, s.config.voxels.equalization, false,
                       [](double v) { return fmt("%.2f", v); },
                       [](ViewSettings& n, double v) { n.config.voxels.equalization = v; }});
        // Tectonics: the plates, their motion and the noise on the boundaries
        // and the terrain; the terrain (and the climate) is rebuilt.
        auto tectonic = [&](const char* label, double lo, double hi, double step, double procgen::TectonicParams::*field,
                            const char* format) {
            out.push_back({label, lo, hi, step, t.*field, false, [format](double v) { return fmt(format, v); },
                           [field](ViewSettings& n, double v) { n.config.tectonics.*field = v; }});
        };
        auto tectonic_int = [&](const char* label, double lo, double hi, double step, int procgen::TectonicParams::*field) {
            out.push_back({label, lo, hi, step, double(t.*field), false, integer,
                           [field](ViewSettings& n, double v) { n.config.tectonics.*field = int(v); }});
        };
        using T = procgen::TectonicParams;
        tectonic("plate sizes", 0, 1, 0.05, &T::plate_size_variation, "%.2f (0 = alike)");
        tectonic_int("plate spread", 1, 32, 1, &T::plate_center_candidates);
        tectonic("radius", 1000, 20000, 100, &T::planet_radius_km, "%.0f km");
        tectonic_int("area samples", 1000, 100000, 1000, &T::area_samples);
        // The speeds keep min <= max: moving one past the other drags it along.
        out.push_back({"slowest plate", 0, 2, 0.05, t.min_plate_speed, false, [](double v) { return fmt("%.2f", v); },
                       [](ViewSettings& n, double v) {
                           n.config.tectonics.min_plate_speed = v;
                           n.config.tectonics.max_plate_speed = std::max(n.config.tectonics.max_plate_speed, v);
                       }});
        out.push_back({"fastest plate", 0, 2, 0.05, t.max_plate_speed, false, [](double v) { return fmt("%.2f", v); },
                       [](ViewSettings& n, double v) {
                           n.config.tectonics.max_plate_speed = v;
                           n.config.tectonics.min_plate_speed = std::min(n.config.tectonics.min_plate_speed, v);
                       }});
        tectonic("relief speed", 0.1, 3, 0.05, &T::reference_rate, "%.2f gives full relief");
        tectonic("speed effect", 0, 1, 0.05, &T::speed_influence, "%.2f (0 = none)");
        tectonic("transform at", 0, 2, 0.05, &T::transform_ratio, "%.2f normal/shear");
        tectonic("boundary warp", 0, 0.5, 0.01, &T::boundary_warp, "%.2f radius");
        tectonic("warp freq.", 0.5, 8, 0.1, &T::boundary_warp_frequency, "%.1f");
        tectonic_int("warp octaves", 1, 8, 1, &T::boundary_warp_octaves);
        tectonic("feature var.", 0, 1, 0.05, &T::feature_variability, "%.2f");
        tectonic("feature freq.", 0.5, 12, 0.5, &T::feature_frequency, "%.1f");
        tectonic_int("feature oct.", 1, 8, 1, &T::feature_octaves);
        tectonic("roughness", 0, 1, 0.05, &T::roughness_km, "%.2f km");
        tectonic("rough. freq.", 1, 32, 0.5, &T::roughness_frequency, "%.1f");
        tectonic_int("rough. oct.", 1, 8, 1, &T::roughness_octaves);
        // Relief: every feature's shape; the terrain (and the climate) is rebuilt.
        const procgen::ReliefParams& rel = t.relief;
        auto relief = [&](const char* label, double lo, double hi, double step, double procgen::ReliefParams::*field,
                          const char* format) {
            out.push_back({label, lo, hi, step, rel.*field, false, [format](double v) { return fmt(format, v); },
                           [field](ViewSettings& n, double v) { n.config.tectonics.relief.*field = v; }});
        };
        using R = procgen::ReliefParams;
        relief("continents", -1, 3, 0.1, &R::continental_elevation_km, "%+.1f km");
        relief("ocean floor", -8, -1, 0.1, &R::oceanic_elevation_km, "%+.1f km");
        relief("shelf width", 50, 1000, 25, &R::margin_width_km, "%.0f km");
        relief("land swell", 0, 4, 0.1, &R::continental_variation_km, "+-%.1f km");
        relief("floor swell", 0, 5, 0.1, &R::oceanic_variation_km, "+-%.1f km");
        relief("swell freq.", 0.5, 6, 0.1, &R::base_variation_frequency, "%.1f (higher = smaller)");
        out.push_back({"swell octaves", 1, 8, 1, double(rel.base_variation_octaves), false, integer,
                       [](ViewSettings& n, double v) { n.config.tectonics.relief.base_variation_octaves = int(v); }});
        relief("collision", 0, 10, 0.1, &R::collision_height_km, "%.1f km high");
        relief("collision w.", 50, 1000, 25, &R::collision_width_km, "%.0f km");
        relief("trench", 0, 10, 0.1, &R::trench_depth_km, "%.1f km deep");
        relief("trench offset", 0, 300, 10, &R::trench_offset_km, "%.0f km");
        relief("trench w.", 20, 400, 10, &R::trench_width_km, "%.0f km");
        relief("volcanic arc", 0, 8, 0.1, &R::volcanic_arc_height_km, "%.1f km high");
        relief("v. arc offset", 0, 600, 10, &R::volcanic_arc_offset_km, "%.0f km inland");
        relief("v. arc w.", 20, 500, 10, &R::volcanic_arc_width_km, "%.0f km");
        relief("island arc", 0, 8, 0.1, &R::island_arc_height_km, "%.1f km high");
        relief("i. arc offset", 0, 500, 10, &R::island_arc_offset_km, "%.0f km");
        relief("i. arc w.", 20, 400, 10, &R::island_arc_width_km, "%.0f km");
        relief("ridge", 0, 5, 0.1, &R::ridge_height_km, "%.1f km high");
        relief("ridge w.", 100, 3000, 50, &R::ridge_width_km, "%.0f km");
        relief("rift", 0, 5, 0.1, &R::rift_depth_km, "%.1f km deep");
        relief("rift w.", 20, 400, 10, &R::rift_width_km, "%.0f km");
        relief("rift shoulder", 0, 3, 0.1, &R::rift_shoulder_height_km, "%.1f km high");
        relief("shoulder off.", 20, 500, 10, &R::rift_shoulder_offset_km, "%.0f km");
        relief("transform", 0, 2, 0.05, &R::transform_height_km, "%.2f km high");
        relief("transform w.", 10, 300, 10, &R::transform_width_km, "%.0f km");
        // Star, orbit and spin: the climate is rebuilt, the terrain is kept.
        const procgen::StarSystemParams& st = s.config.star_system;
        auto star = [&](const char* label, double lo, double hi, double step, double procgen::StarSystemParams::*field,
                        const char* format) {
            out.push_back({label, lo, hi, step, st.*field, false, [format](double v) { return fmt(format, v); },
                           [field](ViewSettings& n, double v) { n.config.star_system.*field = v; }});
        };
        using S = procgen::StarSystemParams;
        star("star mass", 0.1, 3, 0.05, &S::star_mass_solar, "%.2f solar masses");
        star("distance", 0.3, 3, 0.01, &S::semi_major_axis_au, "%.2f AU");
        star("day length", 2, 240, 0.5, &S::sidereal_day_hours, "%.1f h sidereal");
        star("max eccentric.", 0, 0.5, 0.01, &S::max_eccentricity, "%.2f (random up to)");
        star("max obliquity", 0, 90, 1, &S::max_obliquity_deg, "%.0f deg (random up to)");
        star("eccentricity", 0, 0.6, 0.005, &S::eccentricity, "%.3f");
        star("periapsis", 0, 359, 1, &S::periapsis_longitude_deg, "%.0f deg");
        star("start anomaly", 0, 359, 1, &S::mean_anomaly_deg, "%.0f deg (0 = periapsis)");
        out.push_back({"obliquity", 0, 180, 0.5, st.obliquity_deg, false,
                       [](double v) { return fmt("%.1f deg", v) + (v > 90.0 ? " (retrograde)" : ""); },
                       [](ViewSettings& n, double v) { n.config.star_system.obliquity_deg = v; }});
        star("axis azimuth", 0, 359, 1, &S::axis_azimuth_deg, "%.0f deg from periapsis");
        star("rotation", 0, 359, 1, &S::rotation_deg, "%.0f deg at t = 0");
        // Climate: the star and the climate are rebuilt, the terrain is kept.
        out.push_back({"luminosity", 0.5, 1.6, 0.01, s.config.star_system.star_luminosity_solar, false,
                       [](double v) { return fmt("%.2f solar", v); },
                       [](ViewSettings& n, double v) { n.config.star_system.star_luminosity_solar = v; }});
        out.push_back({"greenhouse", 150, 230, 1, s.config.climate.olr_a_wm2, false,
                       [](double v) {
                           const double usual = procgen::ClimateParams{}.olr_a_wm2;
                           return fmt("A %.0f W/m2", v) + (v < usual ? " (stronger)" : v > usual ? " (weaker)" : "");
                       },
                       [](ViewSettings& n, double v) { n.config.climate.olr_a_wm2 = v; }});
        out.push_back({"start temp", -60, 40, 5, s.config.climate.initial_temperature_c, false,
                       [](double v) { return fmt("%.0f C", v) + (v < -20 ? " (snowball branch)" : ""); },
                       [](ViewSettings& n, double v) { n.config.climate.initial_temperature_c = v; }});
        // The rest of the climate: every slider rebuilds it (not the terrain).
        const procgen::ClimateParams& cp = s.config.climate;
        auto climate = [&](const char* label, double lo, double hi, double step, double procgen::ClimateParams::*field,
                           const char* format) {
            out.push_back({label, lo, hi, step, cp.*field, false, [format](double v) { return fmt(format, v); },
                           [field](ViewSettings& n, double v) { n.config.climate.*field = v; }});
        };
        auto climate_int = [&](const char* label, double lo, double hi, double step, int procgen::ClimateParams::*field,
                               const char* format) {
            out.push_back({label, lo, hi, step, double(cp.*field), false, [format](double v) { return fmt(format, v); },
                           [field](ViewSettings& n, double v) { n.config.climate.*field = int(v); }});
        };
        using C = procgen::ClimateParams;
        climate("IR per K", 1, 4, 0.05, &C::olr_b_wm2k, "B %.2f W/m2/K");
        climate("heat transport", 0, 1.5, 0.02, &C::diffusion_wm2k, "D %.2f W/m2/K");
        climate("cloud ref.", 0, 1, 0.01, &C::cloud_reference_cover, "%.2f (in albedos)");
        climate("cloud shade", 0, 0.9, 0.05, &C::cloud_albedo, "%.2f of the light");
        climate("cloud warming", 0, 100, 1, &C::cloud_greenhouse_wm2, "%.0f W/m2 full deck");
        climate("albedo sea", 0, 1, 0.01, &C::albedo_ocean, "%.2f");
        climate("albedo land", 0, 1, 0.01, &C::albedo_land, "%.2f");
        climate("albedo ice", 0, 1, 0.01, &C::albedo_ice, "%.2f");
        climate("ice below", -30, 5, 0.5, &C::ice_temperature_c, "%.1f C");
        climate("ice blend", 0.2, 10, 0.1, &C::ice_transition_k, "%.1f K wide");
        climate("lapse rate", 0, 10, 0.1, &C::lapse_rate_k_per_km, "%.1f K/km");
        climate("ocean depth", 5, 200, 5, &C::mixed_layer_depth_m, "%.0f m mixed layer");
        climate("land heat", 0.1, 10, 0.1, &C::land_heat_capacity_m, "%.1f m of water");
        climate("coast mixing", 0, 30, 0.5, &C::coast_exchange_wm2k, "%.1f W/m2/K");
        climate("sea freezing", -4, 0, 0.1, &C::sea_freezing_c, "%.1f C");
        climate("ice conduct.", 0.5, 5, 0.1, &C::sea_ice_conductivity_wmk, "%.1f W/m/K");
        climate("ice brightens", 0.05, 3, 0.05, &C::sea_ice_albedo_thickness_m, "%.2f m thick");
        // Thin ice must stay below the thickest: each drags the other along.
        out.push_back({"thin ice", 0.1, 5, 0.1, cp.thin_ice_m, false, [](double v) { return fmt("%.1f m (leads)", v); },
                       [](ViewSettings& n, double v) {
                           n.config.climate.thin_ice_m = v;
                           n.config.climate.sea_ice_max_m = std::max(n.config.climate.sea_ice_max_m, 2.0 * v);
                       }});
        out.push_back({"max sea ice", 2, 100, 1, cp.sea_ice_max_m, false, [](double v) { return fmt("%.0f m", v); },
                       [](ViewSettings& n, double v) {
                           n.config.climate.sea_ice_max_m = v;
                           n.config.climate.thin_ice_m = std::min(n.config.climate.thin_ice_m, 0.5 * v);
                       }});
        climate_int("climate mesh", 2, 8, 1, &C::grid_depth, "depth %.0f");
        climate_int("steps/year", 16, 384, 8, &C::steps_per_year, "%.0f");
        climate_int("zonal bands", 16, 360, 2, &C::bands, "%.0f (start)");
        climate_int("max spin-up", 10, 2000, 10, &C::max_spinup_years, "%.0f years");
        climate("tolerance", 0.0002, 0.02, 0.0002, &C::tolerance_k, "%.4f K");
        // Ice age: one climate per glacial step; going forward continues the
        // previous run, going back starts again.
        const double step_kyr = std::max(0.1, s.config.glacial.step_years / 1000.0);
        out.push_back({"ice age", 0, 120, step_kyr, s.glacial_kyr, false,
                       [](double v) { return v > 0.0 ? fmt("%.0f kyr of orbital cycles", v) : std::string("off"); },
                       [](ViewSettings& n, double v) { n.glacial_kyr = v; }});
        // Ice sheets and orbital cycles: the ice age runs again from the start.
        const procgen::GlacialParams& g = s.config.glacial;
        out.push_back({"glacial step", 100, 5000, 100, g.step_years, false,
                       [](double v) { return fmt("%.0f years", v) + " per climate"; },
                       [](ViewSettings& n, double v) { n.config.glacial.step_years = v; }});
        out.push_back({"snowfall", 0, 2, 0.05, g.snowfall_m_per_year, false,
                       [](double v) { return fmt("%.2f m ice/yr at 0 C", v); },
                       [](ViewSettings& n, double v) { n.config.glacial.snowfall_m_per_year = v; }});
        out.push_back({"snow per K", 0, 0.15, 0.005, g.snowfall_per_k, false,
                       [](double v) { return fmt("%.1f%% per K", 100.0 * v); },
                       [](ViewSettings& n, double v) { n.config.glacial.snowfall_per_k = v; }});
        out.push_back({"ice melt", 0, 0.02, 0.0005, g.melt_m_per_degree_day, false,
                       [](double v) { return fmt("%.1f mm/day per K", 1000.0 * v); },
                       [](ViewSettings& n, double v) { n.config.glacial.melt_m_per_degree_day = v; }});
        out.push_back({"thickest ice", 500, 5000, 100, g.max_ice_m, false, [](double v) { return fmt("%.0f m", v); },
                       [](ViewSettings& n, double v) { n.config.glacial.max_ice_m = v; }});
        out.push_back({"ice flow", 0, 1, 0.01, g.ice_flow_per_kyr, false,
                       [](double v) { return fmt("%.0f%% of a step per kyr", 100.0 * v); },
                       [](ViewSettings& n, double v) { n.config.glacial.ice_flow_per_kyr = v; }});
        const procgen::OrbitalCycleParams& cy = g.cycles;
        out.push_back({"precession", 0, 60, 1, cy.precession_kyr, false,
                       [](double v) { return v > 0.0 ? fmt("%.0f kyr per turn", v) : std::string("off"); },
                       [](ViewSettings& n, double v) { n.config.glacial.cycles.precession_kyr = v; }});
        out.push_back({"obliquity +-", 0, 5, 0.1, cy.obliquity_amplitude_deg, false,
                       [](double v) { return fmt("%.1f deg", v); },
                       [](ViewSettings& n, double v) { n.config.glacial.cycles.obliquity_amplitude_deg = v; }});
        out.push_back({"obliq. period", 10, 120, 1, cy.obliquity_kyr, false, [](double v) { return fmt("%.0f kyr", v); },
                       [](ViewSettings& n, double v) { n.config.glacial.cycles.obliquity_kyr = v; }});
        out.push_back({"eccentric. +-", 0, 0.06, 0.002, cy.eccentricity_amplitude, false,
                       [](double v) { return fmt("%.3f", v); },
                       [](ViewSettings& n, double v) { n.config.glacial.cycles.eccentricity_amplitude = v; }});
        out.push_back({"ecc. period", 20, 400, 10, cy.eccentricity_kyr, false, [](double v) { return fmt("%.0f kyr", v); },
                       [](ViewSettings& n, double v) { n.config.glacial.cycles.eccentricity_kyr = v; }});
        // Weather: winds, rain and clouds rebuild the climate (it is solved
        // under its clouds); the looks of the clouds only redraw them.
        const procgen::PrecipitationParams& w = s.config.precipitation;
        out.push_back({"Hadley edge", 15, 60, 1, w.hadley_edge_deg, false,
                       [](double v) { return fmt("%.0f deg", v) + " (desert belts)"; },
                       [](ViewSettings& n, double v) { n.config.precipitation.hadley_edge_deg = v; }});
        out.push_back({"wind", 2, 20, 0.5, w.wind_speed_ms, false, [](double v) { return fmt("%.1f m/s", v); },
                       [](ViewSettings& n, double v) { n.config.precipitation.wind_speed_ms = v; }});
        out.push_back({"monsoon", 0, 0.15, 0.005, w.thermal_pressure_per_k, false,
                       [](double v) { return fmt("%.3f per K", v); },
                       [](ViewSettings& n, double v) { n.config.precipitation.thermal_pressure_per_k = v; }});
        out.push_back({"condensation", 0.5, 1, 0.01, w.condensation_humidity, false,
                       [](double v) { return fmt("at %.0f%% humidity", 100.0 * v); },
                       [](ViewSettings& n, double v) { n.config.precipitation.condensation_humidity = v; }});
        out.push_back({"rain from", 0.05, 1, 0.05, w.autoconversion_mm, false,
                       [](double v) { return fmt("%.2f mm cloud water", v); },
                       [](ViewSettings& n, double v) { n.config.precipitation.autoconversion_mm = v; }});
        out.push_back({"cloud feedback", 0, 3, 1, double(w.feedback_passes), false,
                       [](double v) { return v > 0.0 ? fmt("%.0f pass", v) + (v > 1.0 ? "es" : "") : std::string("off"); },
                       [](ViewSettings& n, double v) { n.config.precipitation.feedback_passes = int(v); }});
        // The rest of the moisture model: every slider rebuilds the climate.
        auto rain = [&](const char* label, double lo, double hi, double step, double procgen::PrecipitationParams::*field,
                        const char* format, double scale = 1.0) {
            out.push_back({label, lo, hi, step, w.*field, false, [format, scale](double v) { return fmt(format, v * scale); },
                           [field](ViewSettings& n, double v) { n.config.precipitation.*field = v; }});
        };
        using P = procgen::PrecipitationParams;
        rain("wind turn", 0, 90, 1, &P::max_deflection_deg, "%.0f deg by the spin");
        rain("cloud wind", 0, 3, 0.1, &P::cloud_wind_scale, "%.1f x surface wind");
        rain("mixing", 0, 1e7, 1e5, &P::mixing_m2_per_s, "%.1f million m2/s", 1e-6);
        rain("vapour at 0 C", 2, 30, 0.5, &P::vapor_at_0c_mm, "%.1f mm saturated");
        rain("vapour per K", 0, 0.12, 0.005, &P::vapor_per_k, "%.1f%% per K", 100.0);
        rain("sea evap.", 0.5, 20, 0.5, &P::evaporation_days, "%.1f days to saturate");
        rain("soil water", 10, 500, 10, &P::soil_capacity_mm, "%.0f mm");
        rain("condens. time", 1, 48, 1, &P::condensation_hours, "%.0f hours");
        rain("lifted layer", 0, 3, 0.1, &P::boundary_layer_km, "%.1f km");
        rain("vapour height", 0.5, 6, 0.1, &P::moisture_scale_km, "%.1f km scale");
        rain("cloud decay", 1, 72, 1, &P::cloud_dissipation_hours, "%.0f hours in dry air");
        rain("rain time", 0.5, 24, 0.5, &P::precipitation_hours, "%.1f hours");
        rain("cloud cover", 0.05, 2, 0.05, &P::cloud_cover_mm, "%.2f mm hides 63%%");
        rain("rain radius", 1000, 20000, 100, &P::planet_radius_km, "%.0f km");
        out.push_back({"rain spin-up", 1, 10, 1, double(w.spinup_years), false,
                       [](double v) { return fmt("%.0f year", v) + (v > 1.0 ? "s" : ""); },
                       [](ViewSettings& n, double v) { n.config.precipitation.spinup_years = int(v); }});
        const procgen::CloudParams& cl = s.config.clouds;
        out.push_back({"cloud size", 500, 6000, 100, cl.scale_km, false, [](double v) { return fmt("%.0f km", v); },
                       [](ViewSettings& n, double v) { n.config.clouds.scale_km = v; }});
        out.push_back({"cloud detail", 1, 12, 1, double(cl.octaves), false,
                       [](double v) { return fmt("%.0f octave", v) + (v > 1.0 ? "s" : "") + " of noise"; },
                       [](ViewSettings& n, double v) { n.config.clouds.octaves = int(v); }});
        out.push_back({"cloud life", 6, 240, 6, cl.lifetime_hours, false, [](double v) { return fmt("%.0f hours", v); },
                       [](ViewSettings& n, double v) { n.config.clouds.lifetime_hours = v; }});
        out.push_back({"cloud edges", 0.05, 1, 0.05, cl.softness, false,
                       [](double v) { return fmt("%.2f", v) + (v < 0.2 ? " (sharp)" : v > 0.6 ? " (soft)" : ""); },
                       [](ViewSettings& n, double v) { n.config.clouds.softness = v; }});
        // Rivers: only the rivers are rebuilt (the climate is kept).
        const procgen::RiverParams& rv = s.config.rivers;
        out.push_back({"rivers from", 100, 5000, 100, rv.river_min_discharge_m3s, false,
                       [](double v) { return fmt("%.0f m3/s", v); },
                       [](ViewSettings& n, double v) { n.config.rivers.river_min_discharge_m3s = v; }});
        out.push_back({"snow below", -5, 5, 0.5, rv.snow_temperature_c, false, [](double v) { return fmt("%.1f C", v); },
                       [](ViewSettings& n, double v) { n.config.rivers.snow_temperature_c = v; }});
        out.push_back({"snowmelt", 0, 10, 0.5, rv.melt_mm_per_degree_day, false,
                       [](double v) { return fmt("%.1f mm/day per K", v); },
                       [](ViewSettings& n, double v) { n.config.rivers.melt_mm_per_degree_day = v; }});
        out.push_back({"evaporation", 0.05, 0.5, 0.01, rv.pet_mm_per_day_per_k, false,
                       [](double v) { return fmt("%.2f mm/day per K", v); },
                       [](ViewSettings& n, double v) { n.config.rivers.pet_mm_per_day_per_k = v; }});
        out.push_back({"Budyko w", 1.5, 5, 0.1, rv.budyko_omega, false,
                       [](double v) { return fmt("%.1f", v) + (v > 3.5 ? " (thirsty land)" : v < 2.0 ? " (wet land)" : ""); },
                       [](ViewSettings& n, double v) { n.config.rivers.budyko_omega = v; }});
        out.push_back({"baseflow", 0, 1, 0.05, rv.baseflow_share, false,
                       [](double v) { return fmt("%.0f%% of runoff", 100.0 * v); },
                       [](ViewSettings& n, double v) { n.config.rivers.baseflow_share = v; }});
        out.push_back({"lakes from", 0, 500, 10, rv.lake_min_depth_m, false, [](double v) { return fmt("%.0f m deep", v); },
                       [](ViewSettings& n, double v) { n.config.rivers.lake_min_depth_m = v; }});
        out.push_back({"lake evap.", 0, 3, 0.1, rv.lake_evaporation_scale, false,
                       [](double v) { return fmt("%.1f x potential", v); },
                       [](ViewSettings& n, double v) { n.config.rivers.lake_evaporation_scale = v; }});
        out.push_back({"time speed", 0, TimeSpeed::kMaxPosition, 1, time_speed_, true,
                       [](double v) { return TimeSpeed::format(v); }, [](ViewSettings&, double) {},
                       Slider::Target::TimeSpeed});
        return out;
    }

    [[nodiscard]] static Rectangle row_rect(std::size_t row) {
        return {static_cast<float>(kPanelX), static_cast<float>(kPanelY + 8 + static_cast<int>(row) * kLineHeight),
                static_cast<float>(kPanelWidth), static_cast<float>(kLineHeight)};
    }

    [[nodiscard]] static double track_value(const Slider& sl, float x) {
        const double t = (static_cast<double>(x) - kTrackX0) / (kTrackX1 - kTrackX0);
        return sl.snap(sl.min + std::clamp(t, 0.0, 1.0) * (sl.max - sl.min));
    }

    void apply_slider(const Slider& sl, double v) {
        switch (sl.target) {
            case Slider::Target::Zoom: camera_.set_zoom_percent(v); return;
            case Slider::Target::TimeSpeed: time_speed_ = v; return;
            case Slider::Target::Scene: break;
        }
        ViewSettings next = settings_;
        sl.set(next, v);
        apply(next, sl.label + " = " + sl.format(v));
    }

    /// Handles mouse input on the status panel (sliders and switches). Returns true if it used the
    /// mouse wheel. Sets ui_capture_ while a press that started on the panel
    /// is held, so the camera ignores it.
    bool handle_sliders(Vector2 mouse) {
        const std::vector<Slider> list = sliders();
        const Panel p = build_panel(list);
        const std::vector<Row>& rows = p.rows;
        const Rectangle panel_rect{static_cast<float>(kPanelX), static_cast<float>(kPanelY),
                                   static_cast<float>(kPanelWidth), static_cast<float>(rows.size() * kLineHeight + 16)};
        auto slider_at = [&](Vector2 point) -> int {
            for (std::size_t r = 0; r < rows.size(); ++r) {
                if (rows[r].slider >= 0 && CheckCollisionPointRec(point, row_rect(r))) return rows[r].slider;
            }
            return -1;
        };
        auto find = [&](const std::string& label) -> const Slider* {
            for (const Slider& sl : list) {
                if (sl.label == label) return &sl;
            }
            return nullptr;
        };

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, panel_rect)) {
            ui_capture_ = true;
            for (const Switch& sw : p.switches) {
                if (CheckCollisionPointRec(mouse, sw.rect)) {
                    toggle(sw.id, sw.arg);
                    return false;
                }
            }
            for (std::size_t r = 0; r < rows.size(); ++r) {
                if (rows[r].section >= 0 && CheckCollisionPointRec(mouse, row_rect(r))) {
                    toggle_section(static_cast<Section>(rows[r].section));
                    return false;
                }
            }
            const int i = slider_at(mouse);
            if (i >= 0 && mouse.x >= kTrackX0 - 10 && mouse.x <= kTrackX1 + 10) {
                active_slider_ = list[static_cast<std::size_t>(i)].label;
                drag_value_ = list[static_cast<std::size_t>(i)].value;
                drag_applied_ = drag_value_;
            }
        }
        if (active_slider_) {
            const Slider* sl = find(*active_slider_);
            if (!sl) {
                active_slider_.reset();
            } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                drag_value_ = track_value(*sl, mouse.x);
                if (sl->live && drag_value_ != drag_applied_) {
                    drag_applied_ = drag_value_;
                    apply_slider(*sl, drag_value_);
                }
            } else {
                if (drag_value_ != drag_applied_) apply_slider(*sl, drag_value_);
                active_slider_.reset();
            }
        }
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) ui_capture_ = false;

        // Mouse wheel over a slider: one step.
        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f && !active_slider_) {
            const int i = slider_at(mouse);
            if (i >= 0) {
                const Slider& sl = list[static_cast<std::size_t>(i)];
                const double v = sl.snap(sl.value + (wheel > 0.0f ? sl.step : -sl.step));
                if (v != sl.value) apply_slider(sl, v);
                return true;
            }
        }
        return CheckCollisionPointRec(mouse, panel_rect) && wheel != 0.0f;
    }

    void select_at(Vector2 screen_pos) {
        const auto hit = pick_at(screen_pos);
        if (hit) {
            selected_ = hit->cell_index;
            selected_ok_ = verify_pick(scene_, *hit);
        } else {
            selected_.reset();
        }
    }

    std::optional<PickResult> pick_at(Vector2 screen_pos) const {
        const Ray ray = GetScreenToWorldRay(screen_pos, camera_.camera());
        return pick(scene_, from_rl(ray.position), from_rl(ray.direction));
    }

    void update_hover() {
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
            hover_point_ = hit->point;
        } else {
            hovered_.reset();
        }
    }

    // ------------------------------------------------------------------ draw
    void draw() {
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
        if (rivers_shown()) renderer_->draw_rivers(cam, lighting);
        // With the daily mean the star's position within the day is not
        // shown (it would flicker): only its daily path, which gives the season.
        if (starlit()) draw_star(lighting.star_direction, !daily_mean_);
        if (show_edges_ && !edges_hidden_) draw_segments(edges_, show_faces_ ? kEdge : Color{200, 205, 220, 200});
        if (show_axes_) draw_axes_3d();
        if (clouds_shown()) renderer_->draw_clouds(cam, lighting);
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
            draw_status_panel();
            draw_cell_panel();
            draw_rain_legend();
        }
        draw_message();
        EndDrawing();
    }

    /// The star's path over the current day in the planet's sky (a circle of
    /// constant declination) and, if `show_star`, the star itself and the
    /// subsolar point on the surface.
    void draw_star(const Vec3& dir, bool show_star) const {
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

    void draw_axes_3d() const {
        const float l = static_cast<float>(settings_.radius * 1.45 + settings_.explode * settings_.radius);
        DrawLine3D({0, 0, 0}, {l, 0, 0}, {230, 80, 80, 255});
        DrawLine3D({0, 0, 0}, {0, l, 0}, {90, 210, 110, 255});
        DrawLine3D({0, 0, 0}, {0, 0, l}, {90, 140, 255, 255});
    }

    void draw_axis_labels(const Camera3D& cam) const {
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

    static void panel(int x, int y, int w, int h) {
        DrawRectangle(x, y, w, h, kPanel);
        DrawRectangleLines(x, y, w, h, {70, 78, 98, 255});
    }

    static void text_line(const std::string& s, int x, int& y, Color c = kText) {
        DrawText(s.c_str(), x, y, kFontSize, c);
        y += kLineHeight;
    }

    /// Rows of the status panel (text lines, sliders and switches).
    [[nodiscard]] Panel build_panel(const std::vector<Slider>& list) const {
        char b[160];
        Panel out;
        std::vector<Row>& rows = out.rows;
        // Rows of a folded section are left out (its header stays, with the
        // switches placed on it).
        bool folded = false;
        int skipped = 0;  // rows left out since the header
        auto header = [&](Section id, std::string title) {
            const bool open = section_open_[static_cast<std::size_t>(id)];
            rows.push_back({std::move(title), kAccent, -1, static_cast<int>(id)});
            folded = !open;
            skipped = 0;
        };
        // Places a switch on the last row, at x (or after the previous one).
        float next_x = 0.0f;
        auto sw = [&](Toggle id, bool on, std::string label, int arg = 0, bool box = false, float x = -1.0f,
                      std::string alt = {}) {
            if (folded && skipped > 0) return;  // on a row left out
            const Rectangle row = row_rect(rows.size() - 1);
            if (x >= 0.0f) next_x = x;
            const std::string shown = alt.empty() ? label : label + " / " + alt;
            const float text_w = box ? 0.0f : static_cast<float>(MeasureText(shown.c_str(), kFontSize)) + 8.0f;
            const float w = box ? static_cast<float>(kBoxSize) : static_cast<float>(kPillWidth) + 6.0f + text_w;
            out.switches.push_back({id, arg, on, std::move(label), box, {next_x, row.y, w, row.height}, std::move(alt)});
            next_x += w + (box ? 5.0f : 14.0f);
        };
        auto labelled = [&](const char* label) {
            if (folded) ++skipped;
            else rows.push_back({label, kText});
        };
        constexpr float kSwitchX = kTrackX0;
        auto add = [&](Color c, const char* f, auto... args) {
            if (folded) {
                ++skipped;
                return;
            }
            if constexpr (sizeof...(args) == 0) {
                rows.push_back({f, c});
            } else {
                std::snprintf(b, sizeof b, f, args...);
                rows.push_back({b, c});
            }
        };
        auto slider = [&](const char* label) {
            if (folded) {
                ++skipped;
                return;
            }
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (list[i].label == label) rows.push_back({"", kText, static_cast<int>(i)});
            }
        };
        const ViewSettings& s = settings_;
        std::snprintf(b, sizeof b, "SPHOREX VIEWER                       %d fps", GetFPS());
        header(Section::View, b);
        slider("zoom");
        slider("depth n");
        slider("shells M");
        labelled("radial mode");
        sw(Toggle::RadialMode, s.radial_mode == RadialMode::Linear, to_string(RadialMode::ConstantVolume), 0, false,
           kSwitchX, to_string(RadialMode::Linear));
        slider(s.planet ? "relief r_min" : "r_min");
        add(kDim, "cells          48 x 2^%d x %u = %zu", s.depth, s.num_shells, scene_.total_cells);
        add(kDim, "visible        %zu cells, %zu tris", scene_.cells.size(), scene_.triangle_count());
        slider("tessellation");
        if (scene_.tessellation_used < s.tessellation) add(kAccent, "tessellation auto-reduced to %d", scene_.tessellation_used);
        slider("explode");
        slider("shrink");
        add(kText, "colour         %s  [C K P]", to_string(s.color_mode));
        labelled("octants");
        for (int o = 0; o < 8; ++o) {
            sw(Toggle::Octant, ((s.octant_mask >> o) & 1u) != 0, std::string(1, static_cast<char>('1' + o)), o, true,
               o == 0 ? kSwitchX : -1.0f);
        }
        sw(Toggle::AllOctants, s.octant_mask == 0xFF, "all", 0, false, next_x + 6.0f);
        add(kText, "cut            %s  [H]", to_string(s.cut));
        slider("shell filter");
        labelled("show");
        sw(Toggle::Edges, show_edges_, "edges", 0, false, kSwitchX - 60.0f);
        sw(Toggle::Faces, show_faces_, "faces");
        sw(Toggle::Axes, show_axes_, "axes");
        if (edges_hidden_ && show_edges_) add(kAccent, "edges hidden: too many segments");
        if (s.planet && scene_.planet) {
            const procgen::VoxelPlanet& planet = *scene_.planet;
            header(Section::Planet, "PLANET");
            sw(Toggle::Planet, true, "on", 0, false, kSwitchX);
            slider("seed");
            slider("plates");
            slider("continental");
            slider(s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction ? "sea (ocean %)" : "sea (km)");
            labelled("sea in");
            sw(Toggle::SeaMode, s.config.voxels.sea.mode == procgen::SeaLevel::Mode::OceanFraction, "km", 0, false,
               kSwitchX, "ocean %");
            labelled("water");
            sw(Toggle::Water, s.show_water, s.show_water ? "shown" : "hidden", 0, false, kSwitchX);
            add(kDim, "relief         %.1f .. %.1f km%s, %.2f km/shell", planet.min_elevation_km(),
                planet.max_elevation_km(), s.config.voxels.fit_elevation_range ? " (fit)" : "", planet.km_per_shell());
            slider("equalization");
            header(Section::Tectonics, "TECTONICS");
            add(kDim, "plates (all rebuild the terrain):");
            for (const char* name : {"plate sizes", "plate spread", "radius", "area samples"}) slider(name);
            add(kDim, "motion and boundaries:");
            for (const char* name : {"slowest plate", "fastest plate", "relief speed", "speed effect", "transform at",
                                     "boundary warp", "warp freq.", "warp octaves"}) {
                slider(name);
            }
            add(kDim, "noise on features and terrain:");
            for (const char* name : {"feature var.", "feature freq.", "feature oct.", "roughness", "rough. freq.",
                                     "rough. oct."}) {
                slider(name);
            }
            header(Section::Relief, "RELIEF");
            add(kDim, "base levels (all rebuild the terrain):");
            for (const char* name : {"continents", "ocean floor", "shelf width", "land swell", "floor swell", "swell freq.",
                                     "swell octaves"}) {
                slider(name);
            }
            add(kDim, "converging plates:");
            for (const char* name : {"collision", "collision w.", "trench", "trench offset", "trench w.", "volcanic arc",
                                     "v. arc offset", "v. arc w.", "island arc", "i. arc offset", "i. arc w."}) {
                slider(name);
            }
            add(kDim, "spreading and sliding plates:");
            for (const char* name : {"ridge", "ridge w.", "rift", "rift w.", "rift shoulder", "shoulder off.", "transform",
                                     "transform w."}) {
                slider(name);
            }
            if (scene_.star_system) add_star_rows(*scene_.star_system, header, add, labelled, sw, slider);
            if (scene_.climate) add_climate_rows(*scene_.climate, header, add, slider);
            if (scene_.climate) add_ice_age_rows(header, add, labelled, sw, slider);
            if (scene_.climate && scene_.precipitation) {
                add_weather_rows(*scene_.climate, *scene_.precipitation, header, add, sw, slider);
            }
            if (const procgen::Rivers* rv = scene_.rivers.get()) add_river_rows(*rv, header, add, sw, slider);
        } else {
            header(Section::Planet, "PLANET");
            sw(Toggle::Planet, false, "off", 0, false, kSwitchX);
        }
        header(Section::Help, "HELP");
        {
            add(kDim, "sliders: drag, or mouse wheel for one step");
            add(kDim, "switches: click   colour [C K P], cut [H]");
            add(kDim, "F5 save planet.params, F12 screenshot");
            if (s.planet) add(kDim, "T stop / restart the time");
            add(kDim, "mouse: L-drag/R-drag rotate, wheel zoom");
            add(kDim, "click: select cell (empty = clear)");
            add(kDim, "arrows rotate, PgUp/PgDn zoom");
            add(kDim, "Space reset camera, Backspace unselect, Esc quit");
            add(kDim, "headers: click to fold / unfold a section");
        }
        return out;
    }

    /// Time, orbit and star rows of the planet section.
    template <typename Header, typename Add, typename Labelled, typename Sw, typename SliderRow>
    void add_star_rows(const procgen::StarSystem& star, Header& header, Add& add, Labelled& labelled, Sw& sw,
                       SliderRow& slider) const {
        constexpr double kDeg = 180.0 / kPi;
        const procgen::StarSystemParams& p = star.params();
        const double year = star.year_days();
        const double year_index = std::floor(time_days_ / year);
        header(Section::Star, "STAR");
        labelled("light");
        sw(Toggle::StarLight, star_light_, "camera", 0, false, static_cast<float>(kTrackX0), "star");
        if (star_light_) {
            labelled("starlight");
            sw(Toggle::DailyMean, daily_mean_, "instant", 0, false, static_cast<float>(kTrackX0), "daily mean");
        }
        slider("time speed");
        add(kDim, "date           year %.0f, day %.2f of %.1f", year_index + 1.0, time_days_ - year_index * year, year);
        const double sol = star.solar_day_hours();
        char day[48];
        if (std::isinf(sol)) std::snprintf(day, sizeof day, "tidally locked");
        else std::snprintf(day, sizeof day, "%.2f h", sol);
        add(kDim, "day            sidereal %.2f h, solar %s", p.sidereal_day_hours, day);
        add(kDim, "orbit          a %.2f AU, e %.3f, now %.3f AU", p.semi_major_axis_au, p.eccentricity,
            star.star_distance_au(time_days_));
        add(kDim, "axis           obliquity %.1f deg%s", p.obliquity_deg, p.obliquity_deg > 90.0 ? " (retrograde)" : "");
        add(kDim, "subsolar       lat %+.1f deg, %.0f W/m2", star.subsolar_latitude(time_days_) * kDeg,
            star.flux(time_days_));
        add(kDim, "daily mean     N pole %.0f, equator %.0f, S pole %.0f W/m2",
            star.daily_mean_irradiance(time_days_, 0.5 * kPi), star.daily_mean_irradiance(time_days_, 0.0),
            star.daily_mean_irradiance(time_days_, -0.5 * kPi));
        add(kDim, "star (rebuild the climate):");
        slider("luminosity");
        slider("star mass");
        slider("distance");
        slider("day length");
        const procgen::StarSystemParams& set = settings_.config.star_system;
        labelled("orbit, spin");
        sw(Toggle::StarRandom, !set.random, "from seed", 0, false, static_cast<float>(kTrackX0), "set");
        if (set.random) {
            slider("max eccentric.");
            slider("max obliquity");
        } else {
            slider("eccentricity");
            slider("periapsis");
            slider("start anomaly");
            slider("obliquity");
            slider("axis azimuth");
            slider("rotation");
        }
    }

    /// Climate rows of the planet section.
    template <typename Header, typename Add, typename SliderRow>
    void add_climate_rows(const procgen::ClimateMap& m, Header& header, Add& add, SliderRow& slider) const {
        header(Section::Climate, "CLIMATE  (energy balance, land and sea)");
        add(kDim, "now            mean %.1f C, ice %.0f%% of the surface", m.global_mean_temperature(time_days_),
            100.0 * m.ice_area(time_days_));
        // Seasonal range at mid-latitudes: continentality.
        double land = 0.0, sea = 0.0, nl = 0.0, ns = 0.0;
        for (std::size_t i = 0; i < m.cell_count(); ++i) {
            const double lat = std::abs(m.cell_latitude(i)) * 180.0 / kPi;
            if (lat < 25.0 || lat > 55.0) continue;
            const double range = m.cell_annual_max(i) - m.cell_annual_min(i);
            if (m.land_fraction(i) > 0.9) land += range, nl += 1.0;
            if (m.land_fraction(i) < 0.1) sea += range, ns += 1.0;
        }
        add(kDim, "seasons 25-55  land %.0f K, sea %.0f K (max - min)", nl > 0.0 ? land / nl : 0.0,
            ns > 0.0 ? sea / ns : 0.0);
        add(kDim, "year           mean %.1f C, ice all year %.0f%%", m.global_annual_mean_temperature(),
            100.0 * m.permanent_ice_area());
        add(kDim, "sea ice        %.0f%% of the surface now", 100.0 * m.sea_ice_area(time_days_));
        if (m.permanent_ice_area() > 0.999) add(kAccent, "snowball planet");
        if (!m.converged()) add(kAccent, "climate spin-up stopped after %d years", m.spinup_years());
        add(kDim, "radiation (all rebuild the climate):");
        for (const char* name : {"greenhouse", "IR per K", "heat transport", "cloud ref.", "cloud shade", "cloud warming"}) {
            slider(name);
        }
        add(kDim, "surfaces:");
        for (const char* name : {"albedo sea", "albedo land", "albedo ice", "ice below", "ice blend", "lapse rate"}) {
            slider(name);
        }
        slider("start temp");

        header(Section::ClimateModel, "CLIMATE MODEL");
        add(kDim, "climate mesh   %zu cells (depth %d), converged in %d years", m.cell_count(), m.mesh_depth(),
            m.spinup_years());
        add(kDim, "heat storage (all rebuild the climate):");
        for (const char* name : {"ocean depth", "land heat", "coast mixing"}) slider(name);
        add(kDim, "sea ice:");
        for (const char* name : {"sea freezing", "ice conduct.", "thin ice", "ice brightens", "max sea ice"}) slider(name);
        add(kDim, "numerics:");
        for (const char* name : {"climate mesh", "steps/year", "zonal bands", "max spin-up", "tolerance"}) slider(name);
    }

    /// Ice ages: the run shown, the glacial mass balance and the orbital
    /// cycles that drive it.
    template <typename Header, typename Add, typename Labelled, typename Sw, typename SliderRow>
    void add_ice_age_rows(Header& header, Add& add, Labelled& labelled, Sw& sw, SliderRow& slider) const {
        header(Section::IceAge, "ICE AGE");
        slider("ice age");
        if (const procgen::Glaciation* g = scene_.glaciation.get()) {
            const procgen::StarSystemParams& o = g->star_params();
            add(kDim, "orbit then     obliquity %.2f deg, e %.3f, axis %.0f deg", o.obliquity_deg, o.eccentricity,
                o.axis_azimuth_deg);
            add(kDim, "ice sheets     %.1f%% of the surface, sea level %+.0f m", 100.0 * g->ice_sheet_area(),
                g->sea_level_change_m());
            // The range over the run: how deep the ice age went.
            double lo = 0.0;
            for (const procgen::Glaciation::Record& r : g->history()) lo = std::min(lo, r.sea_level_change_m);
            add(kDim, "lowest sea     %+.0f m in %.0f kyr", lo, g->years() / 1000.0);
        } else {
            add(kDim, "               (off: the sliders below apply once it runs)");
        }
        const procgen::GlacialParams& gp = settings_.config.glacial;
        add(kDim, "ice sheets (the run starts again):");
        labelled("snow from");
        sw(Toggle::IceSnow, gp.snowfall_from_precipitation, "formula", 0, false, kTrackX0, "rain model");
        if (!gp.snowfall_from_precipitation) {
            slider("snowfall");
            slider("snow per K");
        }
        slider("glacial step");
        slider("ice melt");
        slider("thickest ice");
        slider("ice flow");
        add(kDim, "orbital cycles:");
        slider("precession");
        slider("obliquity +-");
        slider("obliq. period");
        slider("eccentric. +-");
        slider("ecc. period");
    }

    /// Winds, rain and clouds: what they give now and over the year, and
    /// the sliders of the moisture model and of the clouds' looks.
    template <typename Header, typename Add, typename Sw, typename SliderRow>
    void add_weather_rows(const procgen::ClimateMap& m, const procgen::Precipitation& pr, Header& header, Add& add,
                          Sw& sw, SliderRow& slider) const {
        header(Section::Weather, "WEATHER");
        sw(Toggle::Clouds, show_clouds_, show_clouds_ ? "clouds shown" : "clouds hidden", 0, false, kTrackX0);
        if (show_clouds_ && !clouds_fit(settings_)) add(kDim, "clouds         (not over a cut or exploded planet)");
        add(kDim, "rain           %.2f m/yr (land %.2f, sea %.2f)", pr.global_precipitation_m(),
            pr.land_precipitation_m(), pr.sea_precipitation_m());
        int k = static_cast<int>(std::floor(time_days_ / pr.year_days() * pr.samples_per_year()));
        k = ((k % pr.samples_per_year()) + pr.samples_per_year()) % pr.samples_per_year();
        add(kDim, "rain belt      thermal equator at %+.1f deg now", pr.thermal_equator(k) * 180.0 / kPi);
        add(kDim, "Hadley cells   to %.0f deg from it (spin-adjusted)", pr.hadley_edge_deg());
        double cover = 0.0;
        const std::vector<double> field = pr.cloud_cover_field(time_days_);
        for (std::size_t i = 0; i < m.cell_count(); ++i) cover += m.cell_area(i) * field[i];
        add(kDim, "clouds         %.0f%% of the sky now, %.0f%% over the year", 100.0 * cover,
            100.0 * pr.global_cloud_cover());
        if (m.has_clouds()) {
            add(kDim, "cloud effect   shade %+.1f, greenhouse %+.1f W/m2", -m.cloud_shade_wm2(), m.cloud_greenhouse_wm2());
        }
        if (TimeSpeed::days_per_second(time_speed_) > kWeatherDaysPerSecond) {
            add(kDim, "               (cloud pattern held still: time too fast)");
        }
        add(kDim, "winds and rain (rebuild the climate):");
        slider("Hadley edge");
        slider("wind");
        slider("monsoon");
        slider("condensation");
        slider("rain from");
        slider("cloud feedback");
        add(kDim, "looks of the clouds:");
        slider("cloud size");
        slider("cloud detail");
        slider("cloud life");
        slider("cloud edges");

        header(Section::RainModel, "RAIN MODEL");
        add(kDim, "evaporation    %.2f m/yr, %d snapshots a year", pr.global_evaporation_m(), pr.samples_per_year());
        add(kDim, "winds (all rebuild the climate):");
        for (const char* name : {"wind turn", "cloud wind", "mixing"}) slider(name);
        add(kDim, "vapour:");
        for (const char* name : {"vapour at 0 C", "vapour per K", "sea evap.", "soil water"}) slider(name);
        add(kDim, "clouds and rain:");
        for (const char* name : {"condens. time", "lifted layer", "vapour height", "cloud decay", "rain time",
                                 "cloud cover"}) {
            slider(name);
        }
        add(kDim, "model:");
        slider("rain radius");
        slider("rain spin-up");
    }

    /// Rivers and lakes: what they carry and the sliders of the river model.
    template <typename Header, typename Add, typename Sw, typename SliderRow>
    void add_river_rows(const procgen::Rivers& rv, Header& header, Add& add, Sw& sw, SliderRow& slider) const {
        header(Section::Rivers, "RIVERS");
        sw(Toggle::Rivers, show_rivers_, show_rivers_ ? "shown" : "hidden", 0, false, kTrackX0);
        if (show_rivers_ && !clouds_fit(settings_)) add(kDim, "               (not over a cut or exploded planet)");
        add(kDim, "network        %zu river and %zu lake columns", rv.river_columns(), rv.lake_columns());
        add(kDim, "to the sea     %.0f thousand m3/s, %.0f%% of the land", rv.discharge_to_sea_m3s() / 1000.0,
            100.0 * rv.exorheic_land_share());
        add(kDim, "largest        %.0f thousand m3/s", rv.max_discharge_m3s() / 1000.0);
        slider("rivers from");
        slider("snow below");
        slider("snowmelt");
        slider("evaporation");
        slider("Budyko w");
        slider("baseflow");
        slider("lakes from");
        slider("lake evap.");
    }

    void draw_status_panel() const {
        const std::vector<Slider> list = sliders();
        const Panel p = build_panel(list);
        const std::vector<Row>& rows = p.rows;
        panel(kPanelX, kPanelY, kPanelWidth, static_cast<int>(rows.size()) * kLineHeight + 16);
        const Vector2 mouse = GetMousePosition();
        for (const Switch& sw : p.switches) {
            const bool hot = !active_slider_ && CheckCollisionPointRec(mouse, sw.rect);
            const float cy = sw.rect.y + sw.rect.height * 0.5f - 1.0f;
            const Color on_color{90, 160, 230, 255};
            const Color off_color{70, 78, 98, 255};
            if (sw.box) {
                const Rectangle box{sw.rect.x, cy - kBoxSize * 0.5f, float(kBoxSize), float(kBoxSize)};
                DrawRectangleRounded(box, 0.3f, 4, sw.on ? on_color : off_color);
                if (hot) DrawRectangleRoundedLinesEx(box, 0.3f, 4, 1.5f, kAccent);
                const int tw = MeasureText(sw.label.c_str(), 16);
                DrawText(sw.label.c_str(), static_cast<int>(box.x + static_cast<float>(kBoxSize - tw) * 0.5f), static_cast<int>(box.y + 1),
                         16, sw.on ? kText : kDim);
                continue;
            }
            const Rectangle pill{sw.rect.x, cy - kPillHeight * 0.5f, float(kPillWidth), float(kPillHeight)};
            DrawRectangleRounded(pill, 1.0f, 8, sw.on ? on_color : off_color);
            const float r = kPillHeight * 0.5f - 2.0f;
            DrawCircleV({sw.on ? pill.x + pill.width - r - 2.0f : pill.x + r + 2.0f, cy}, r, hot ? kAccent : kText);
            const int tx = static_cast<int>(pill.x + kPillWidth + 6);
            const int ty = static_cast<int>(sw.rect.y);
            if (sw.alt.empty()) {
                DrawText(sw.label.c_str(), tx, ty, kFontSize, hot ? kAccent : (sw.on ? kText : kDim));
            } else {
                const Color active = hot ? kAccent : kText;
                const std::string off_text = sw.label + " / ";
                DrawText(off_text.c_str(), tx, ty, kFontSize, sw.on ? kDim : active);
                DrawText(sw.alt.c_str(), tx + MeasureText(off_text.c_str(), kFontSize), ty, kFontSize, sw.on ? active : kDim);
            }
        }
        for (std::size_t r = 0; r < rows.size(); ++r) {
            const Rectangle rect = row_rect(r);
            const int y = static_cast<int>(rect.y);
            if (rows[r].section >= 0) {
                // A triangle that points down when open, right when folded.
                const bool open = section_open_[static_cast<std::size_t>(rows[r].section)];
                const bool hot = !active_slider_ && CheckCollisionPointRec(mouse, rect) &&
                                 std::none_of(p.switches.begin(), p.switches.end(), [&](const Switch& sw) {
                                     return CheckCollisionPointRec(mouse, sw.rect);
                                 });
                const Color c = hot ? kText : kAccent;
                const float cx = static_cast<float>(kPanelX + 16);
                const float cy = rect.y + rect.height * 0.5f - 2.0f;
                if (open) DrawTriangle({cx - 5.0f, cy - 3.0f}, {cx, cy + 4.0f}, {cx + 5.0f, cy - 3.0f}, c);
                else DrawTriangle({cx - 3.0f, cy - 5.0f}, {cx - 3.0f, cy + 5.0f}, {cx + 4.0f, cy}, c);
                DrawText(rows[r].text.c_str(), kPanelX + 28, y, kFontSize, c);
                continue;
            }
            if (rows[r].slider < 0) {
                DrawText(rows[r].text.c_str(), kPanelX + 10, y, kFontSize, rows[r].color);
                continue;
            }
            const Slider& sl = list[static_cast<std::size_t>(rows[r].slider)];
            const bool active = active_slider_ && *active_slider_ == sl.label;
            const bool hot = active || (!active_slider_ && CheckCollisionPointRec(mouse, rect));
            const double v = active ? drag_value_ : sl.value;
            const float t = sl.max > sl.min ? static_cast<float>((v - sl.min) / (sl.max - sl.min)) : 0.0f;
            const float cy = rect.y + rect.height * 0.5f - 1.0f;
            const float kx = kTrackX0 + t * static_cast<float>(kTrackX1 - kTrackX0);
            DrawText(sl.label.c_str(), kPanelX + 10, y, kFontSize, hot ? kAccent : kText);
            DrawRectangleRounded({float(kTrackX0), cy - 3.0f, float(kTrackX1 - kTrackX0), 6.0f}, 1.0f, 6,
                                 {70, 78, 98, 255});
            DrawRectangleRounded({float(kTrackX0), cy - 3.0f, kx - kTrackX0, 6.0f}, 1.0f, 6,
                                 sl.live ? Color{90, 160, 230, 255} : Color{200, 160, 60, 255});
            DrawCircleV({kx, cy}, hot ? 8.0f : 7.0f, hot ? kAccent : kText);
            std::string value = sl.format(v);
            if (active && !sl.live && v != sl.value) value += "  (release)";
            DrawText(value.c_str(), kTrackX1 + 14, y, kFontSize, active ? kAccent : kText);
        }
    }

    void draw_cell_panel() const {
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
        panel(x, 10, w, h);
        int y = 18;
        text_line(is_selected ? "SELECTED CELL" : "HOVERED CELL  (click to select)", x + 10, y,
                  is_selected ? kSelected : kHover);
        for (const std::string& line : lines) text_line(line, x + 10, y);
        text_line(ok ? "core check   point_to_cell(hit) == id  OK" : "core check   point_to_cell(hit) MISMATCH",
                  x + 10, y, ok ? Color{120, 220, 130, 255} : Color{255, 90, 90, 255});
    }

    /// Key of the rain colours, at the bottom right, in the units of the mode.
    void draw_rain_legend() const {
        const ColorMode mode = scene_.settings.color_mode;
        if ((mode != ColorMode::Rain && mode != ColorMode::RainYear) || !scene_.precipitation) return;
        const bool now = mode == ColorMode::Rain;
        static constexpr double kStops[] = {0.0, 0.4, 1.0, 2.0, 4.0, 8.0};  // mm per day
        constexpr int kSwatch = 46;
        const int w = 150 + 6 * kSwatch;
        const int h = (now ? 5 : 4) * kLineHeight + 16;
        const int x = GetScreenWidth() - w - 10;
        const int y0 = GetScreenHeight() - h - 10;
        panel(x, y0, w, h);
        int y = y0 + 8;
        text_line(now ? "PRECIPITATION NOW  (mm/day)" : "PRECIPITATION PER YEAR  (m)", x + 10, y, kAccent);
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

    void draw_message() const {
        if (message_.empty() || GetTime() - message_time_ > 2.5) return;
        const int w = MeasureText(message_.c_str(), 20) + 24;
        const int x = (GetScreenWidth() - w) / 2;
        const int y = GetScreenHeight() - 50;
        panel(x, y, w, 34);
        DrawText(message_.c_str(), x + 12, y + 7, 20, kAccent);
    }

    Options options_;
    ViewSettings settings_;
    ViewSettings saved_grid_;
    Scene scene_;
    SceneRenderer* renderer_ = nullptr;
    OrbitCamera camera_;
    std::vector<Vec3> edges_;
    bool edges_hidden_ = false;

    std::optional<std::size_t> hovered_;
    std::optional<std::size_t> selected_;
    bool hover_ok_ = false;
    bool selected_ok_ = false;
    Vec3 hover_point_;
    bool force_pick_ = true;
    Vector2 last_mouse_{-1, -1};
    Vector3 last_cam_{};

    Vector2 press_pos_{};
    bool dragging_ = false;
    bool ui_capture_ = false;                  ///< a press that started on the panel is held
    std::optional<std::string> active_slider_;  ///< label of the slider being dragged
    double drag_value_ = 0.0;
    double drag_applied_ = 0.0;
    bool show_edges_ = true;
    bool show_faces_ = true;
    bool show_axes_ = true;
    /// Open sections, and the order they were opened in (oldest first):
    /// fit_panel() folds the oldest when the panel outgrows the window.
    std::array<bool, kSectionCount> section_open_{true, true, false, false, true, true, false, false, false, false, false, false};
    std::vector<Section> opened_{Section::View, Section::Star, Section::Climate, Section::Planet};
    bool star_light_ = true;          ///< planet lit by its star (else by the headlight)
    bool daily_mean_ = false;         ///< starlight averaged over each day
    bool show_clouds_ = true;         ///< cloud deck over the planet
    double weather_days_ = 0.0;       ///< clock of the clouds' pattern (see advance_time)
    double cloud_update_time_ = -10.0;
    bool show_rivers_ = true;         ///< river ribbons and lakes over the planet
    double river_update_time_ = -10.0;
    double time_days_ = 0.0;          ///< simulated time
    double time_speed_ = TimeSpeed::kDefaultPosition;  ///< time speed slider position (0 = stopped)
    double resume_speed_ = 0.0;       ///< speed restored by toggle_pause()
    long long climate_key_ = -1;      ///< climate_color_key() of the colours on the GPU
    double climate_recolor_time_ = -10.0;
    std::string message_;
    double message_time_ = -10.0;
};

}  // namespace

int main(int argc, char** argv) {
    Options options;
    try {
        options = parse_args(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sphorex_viewer: %s\n", e.what());
        return EXIT_FAILURE;
    }
    if (options.print_params) {
        procgen::save_parameters(planet_config(options.settings), std::cout);
        return EXIT_SUCCESS;
    }
    SetTraceLogLevel(LOG_WARNING);
    ViewerApp app(options);
    return app.run();
}
