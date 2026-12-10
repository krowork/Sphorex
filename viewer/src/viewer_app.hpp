// Sphorex Viewer — the interactive window: scene, time, input and drawing.
// What the status panel shows and how its mouse works is in panel.hpp.
#pragma once

#include "camera.hpp"
#include "options.hpp"
#include "panel.hpp"
#include "renderer.hpp"
#include "scene.hpp"

#include <raylib.h>

#include <cstddef>
#include <future>
#include <optional>
#include <string>

namespace sphorex::viewer {

/// Fastest time speed (days per second) at which the clouds' pattern moves.
inline constexpr double kWeatherDaysPerSecond = 2.0;
inline constexpr Color kEdge = {20, 22, 30, 150};
inline constexpr Color kHover = {255, 255, 255, 255};
inline constexpr Color kSelected = {255, 205, 40, 255};

class ViewerApp {
public:
    explicit ViewerApp(const Options& options);

    int run();

private:
    // ------------------------------------------------------------------ scene
    bool rebuild(const ViewSettings& next);

    void rebuild_edges();

    void apply(const ViewSettings& next, const std::string& message);

    void notify(std::string message);

    // ------------------------------------------------------------------- time
    /// The star lights the planet (planet shown and star light switched on).
    [[nodiscard]] bool starlit() const { return star_light_ && scene_.star_system.has_value(); }

    void advance_time(float dt);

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
    /// Weather time of the storms shown; none while the time runs too fast to
    /// follow them.
    [[nodiscard]] std::optional<double> storm_days() const;
    /// The hour of storm_days(), to know when the storms have moved.
    [[nodiscard]] long long weather_key() const;

    /// Recolours the planet when the climate colours are out of date, at most
    /// ten times a second (a recolour rewrites every vertex colour).
    void refresh_climate_colors();

    /// Stops the time, or restarts it at the speed it had before.
    void toggle_pause();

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

    /// The star's path over the current day in the planet's sky (a circle of
    /// constant declination) and, if `show_star`, the star itself and the
    /// subsolar point on the surface.
    void draw_star(const Vec3& dir, bool show_star) const;

    void draw_axes_3d() const;

    void draw_axis_labels(const Camera3D& cam) const;

    void draw_cell_panel() const;

    /// Key of the rain colours, at the bottom right, in the units of the mode.
    void draw_rain_legend() const;

    void draw_message() const;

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

    Vector2 press_pos_{};
    bool dragging_ = false;
    bool show_edges_ = true;
    bool show_faces_ = true;
    bool show_axes_ = true;
    StatusPanel panel_;
    bool star_light_ = true;          ///< planet lit by its star (else by the headlight)
    bool daily_mean_ = false;         ///< starlight averaged over each day
    bool show_clouds_ = true;         ///< clouds in the planet's air cells
    bool show_rain_ = true;           ///< rain and snow in the air cells under them
    double weather_days_ = 0.0;       ///< clock of the clouds' pattern (see advance_time)
    double cloud_update_time_ = -10.0;
    double water_update_time_ = -10.0;
    double time_days_ = 0.0;          ///< simulated time
    double time_speed_ = TimeSpeed::kDefaultPosition;  ///< time speed slider position (0 = stopped)
    double resume_speed_ = 0.0;       ///< speed restored by toggle_pause()
    long long weather_key_ = 0;       ///< weather_key() of the moment shown
    double climate_recolor_cost_ = 0.0;  ///< seconds the last recolouring took
    long long climate_key_ = -1;      ///< climate_color_key() of the colours on the GPU
    double climate_recolor_time_ = -10.0;
    std::string message_;
    double message_time_ = -10.0;
};

}  // namespace sphorex::viewer
