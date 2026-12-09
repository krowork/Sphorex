// Sphorex Viewer — the interactive window: scene, time, input and drawing
// (viewer_app.cpp) and the status panel with its sliders and switches
// (panel.cpp).
#pragma once

#include "camera.hpp"
#include "options.hpp"
#include "renderer.hpp"
#include "scene.hpp"

#include <raylib.h>

#include <cstddef>
#include <functional>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

inline constexpr int kFontSize = 18;
inline constexpr int kLineHeight = 21;
/// Fastest time speed (days per second) at which the clouds' pattern moves.
inline constexpr double kWeatherDaysPerSecond = 2.0;
inline constexpr Color kPanel = {12, 14, 20, 200};
inline constexpr Color kText = {225, 230, 240, 255};
inline constexpr Color kDim = {150, 158, 175, 255};
inline constexpr Color kAccent = {255, 205, 70, 255};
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

    /// Moves the clouds to the current time, at most fifteen times a second.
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
    void toggle(Toggle id, int arg);

    [[nodiscard]] bool section_open(Section id) const;

    /// Folds or unfolds a section; an unfolded one becomes the newest.
    void toggle_section(Section id);

    /// Builds the status panel (panel_), folding the sections opened longest
    /// ago until it fits the window (the newest one stays open even if it
    /// alone does not).
    void fit_panel();

    /// One line of the status panel: text, or a slider (index into the
    /// panel's sliders), or the header of a section.
    struct Row {
        std::string text;
        Color color = kText;
        int slider = -1;
        int section = -1;  ///< Section of a header row
    };

    /// The status panel: its rows, the switches placed on them and the
    /// sliders of its open sections.
    struct Panel {
        std::vector<Row> rows;
        std::vector<Switch> switches;
        std::vector<Slider> sliders;
    };

    /// Adds the rows of the status panel (defined in panel.cpp).
    class PanelBuilder;

    static constexpr int kPanelX = 10;
    static constexpr int kPanelY = 10;
    static constexpr int kPanelWidth = 510;
    static constexpr int kTrackX0 = kPanelX + 150;
    static constexpr int kTrackX1 = kPanelX + 300;
    /// Switches of a row start under the slider tracks.
    static constexpr float kSwitchX = kTrackX0;

    using Format = std::function<std::string(double)>;

    static std::string fmt(const char* f, double v);

    /// Slider text: the value, times `scale`, through a printf format.
    static Format fixed(const char* format, double scale = 1.0);

    /// A slider on one numeric field of the settings, rebuilt on release.
    /// `group` returns the struct that holds the field and is called on const
    /// and non-const settings alike (`[](auto& n) -> auto& { return n.x; }`);
    /// `field` is a double or integer member of it (integers are truncated).
    template <typename Group, typename Struct, typename Value>
    static Slider field_slider(const ViewSettings& settings, std::string label, double lo, double hi, double step,
                               Group group, Value Struct::*field, Format format);

    /// The slider, applied while dragging.
    static Slider live(Slider slider);

    [[nodiscard]] static Rectangle row_rect(std::size_t row);

    [[nodiscard]] static double track_value(const Slider& sl, float x);

    void apply_slider(const Slider& sl, double v);

    /// Handles mouse input on the status panel (sliders and switches). Returns true if it used the
    /// mouse wheel. Sets ui_capture_ while a press that started on the panel
    /// is held, so the camera ignores it.
    bool handle_sliders(Vector2 mouse);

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

    static void panel(int x, int y, int w, int h);

    static void text_line(const std::string& s, int x, int& y, Color c = kText);

    /// The status panel (text lines, sliders and switches), section by
    /// section; each section adds its sliders where they are shown.
    [[nodiscard]] Panel build_panel() const;

    void add_view_rows(PanelBuilder& b) const;

    /// The planet, its tectonics and its relief.
    void add_planet_rows(PanelBuilder& b) const;

    /// Time, orbit and star rows of the planet section.
    void add_star_rows(PanelBuilder& b, const procgen::StarSystem& star) const;

    /// Climate rows of the planet section.
    void add_climate_rows(PanelBuilder& b, const procgen::ClimateMap& m) const;

    /// Ice ages: the run shown, the glacial mass balance and the orbital
    /// cycles that drive it.
    void add_ice_age_rows(PanelBuilder& b) const;

    /// Winds, rain and clouds: what they give now and over the year, and
    /// the sliders of the moisture model and of the clouds' looks.
    void add_weather_rows(PanelBuilder& b, const procgen::ClimateMap& m, const procgen::Precipitation& pr) const;

    /// Rivers and lakes: what they carry and the sliders of the river model.
    void add_river_rows(PanelBuilder& b, const procgen::Rivers& rv) const;

    void add_help_rows(PanelBuilder& b) const;

    void draw_status_panel() const;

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
    bool ui_capture_ = false;                  ///< a press that started on the panel is held
    std::optional<std::string> active_slider_;  ///< label of the slider being dragged
    double drag_value_ = 0.0;
    double drag_applied_ = 0.0;
    bool show_edges_ = true;
    bool show_faces_ = true;
    bool show_axes_ = true;
    /// The open sections, oldest first (those open at start): fit_panel()
    /// folds the oldest when the panel outgrows the window.
    std::vector<Section> opened_{Section::View, Section::Star, Section::Climate, Section::Planet};
    /// The status panel as last built by fit_panel(): drawn, and used for
    /// the mouse in the next frame.
    Panel panel_;
    bool star_light_ = true;          ///< planet lit by its star (else by the headlight)
    bool daily_mean_ = false;         ///< starlight averaged over each day
    bool show_clouds_ = true;         ///< clouds in the planet's air cells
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
