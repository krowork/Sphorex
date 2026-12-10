// Sphorex Viewer — the interactive window: scene, time, input and drawing.
// What the status panel shows and how its mouse works is in panel.hpp.
#pragma once

#include "camera.hpp"
#include "clock.hpp"
#include "display_options.hpp"
#include "options.hpp"
#include "overlay.hpp"
#include "panel.hpp"
#include "renderer.hpp"
#include "scene.hpp"
#include "settings_changes.hpp"

#include <raylib.h>

#include <cstddef>
#include <future>
#include <optional>
#include <string>

namespace sphorex::viewer {

inline constexpr Color kEdge = {20, 22, 30, 150};

class ViewerApp {
public:
    explicit ViewerApp(const Options& options);

    int run();

private:
    // ------------------------------------------------------------------ scene
    bool rebuild(const ViewSettings& next);

    void rebuild_edges();

    void apply(const SettingsChange& change);

    // ------------------------------------------------------------------- time
    /// The star lights the planet (planet shown and star light switched on).
    [[nodiscard]] bool starlit() const { return display_.star_light && scene_.star_system.has_value(); }

    /// The clouds are drawn (switched on, faces shown and the planet whole).
    [[nodiscard]] bool clouds_shown() const;
    /// The same for the rain and snow under them.
    [[nodiscard]] bool rain_shown() const;
    /// The planet's sky can be drawn: faces shown and the planet whole.
    [[nodiscard]] bool sky_fits() const;

    /// Moves the clouds and their rain to the current time, at most fifteen times a second.
    /// Every column samples the clouds and their cells are rebuilt: another
    /// thread does it (cloud_job_) and a later frame shows the result.
    void refresh_clouds();

    /// Waits for the clouds being worked out, if any, and drops them: they
    /// read the scene, so it must not be replaced before.
    void drop_cloud_job();

    /// Freezes and thaws the sea, rivers and lakes with the seasons, at most four
    /// times a second and when at least a day has passed.
    void refresh_water();

    /// Climate snapshot shown by the colours, in half snapshots (changes as
    /// the time runs; -1 without a climate).
    [[nodiscard]] long long climate_color_key() const;

    /// Recolours the planet when the climate colours are out of date, at most
    /// ten times a second (a recolour rewrites every vertex colour).
    void refresh_climate_colors();

    // ------------------------------------------------------------------ input
    void handle_input();

    /// What the status panel shows.
    [[nodiscard]] PanelView panel_view() const;

    /// Applies a switch of the panel.
    void toggle(Toggle id, int arg);

    /// Applies a slider of the panel.
    void apply_slider(const Slider& sl, double v);

    void select_at(Vector2 screen_pos);

    std::optional<PickResult> pick_at(Vector2 screen_pos) const;

    void update_hover();

    // ------------------------------------------------------------------ draw
    void draw();

    Options options_;
    ViewSettings settings_;
    ViewSettings saved_grid_;
    Scene scene_;
    std::future<std::optional<CloudUpdate>> cloud_job_;  ///< reads scene_: destroyed (and waited for) before it
    SceneRenderer* renderer_ = nullptr;
    OrbitCamera camera_;
    bool edges_hidden_ = false;  ///< too many to draw (see rebuild_edges)

    std::optional<std::size_t> hovered_;
    std::optional<std::size_t> selected_;
    bool hover_ok_ = false;
    bool selected_ok_ = false;
    bool force_pick_ = true;
    Vector2 last_mouse_{-1, -1};
    Vector3 last_cam_{};

    /// Where the left button went down; unset if it is up or it did on the panel.
    std::optional<Vector2> press_pos_;
    bool dragging_ = false;
    DisplayOptions display_;
    StatusPanel panel_;
    double cloud_update_time_ = -10.0;
    double water_update_time_ = -10.0;
    SimClock clock_;
    long long storm_hour_ = 0;        ///< SimClock::storm_hour() of the moment shown
    double climate_recolor_cost_ = 0.0;  ///< seconds the last recolouring took
    long long climate_key_ = -1;      ///< climate_color_key() of the colours on the GPU
    double climate_recolor_time_ = -10.0;
    Notice message_;
};

}  // namespace sphorex::viewer
