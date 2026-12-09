// Sphorex Viewer — the interactive window: scene, time, input and drawing
// (viewer_app.cpp) and the status panel with its sliders and switches
// (panel.cpp).
#pragma once

#include "camera.hpp"
#include "options.hpp"
#include "renderer.hpp"
#include "scene.hpp"

#include <raylib.h>

#include <array>
#include <cstddef>
#include <functional>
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

    /// The cloud deck is drawn (switched on, faces shown and the planet whole).
    [[nodiscard]] bool clouds_shown() const;

    /// Moves the clouds to the current time, at most fifteen times a second
    /// (every vertex of the deck samples the clouds).
    void refresh_clouds();

    /// The rivers are drawn (switched on, faces shown and the planet whole).
    [[nodiscard]] bool rivers_shown() const;

    /// Swells and shrinks the rivers with the seasons, at most four times a
    /// second and when at least a day has passed.
    void refresh_rivers();

    /// Climate snapshot shown by the colours, in half snapshots (changes as
    /// the time runs; -1 when the colours do not follow the climate).
    [[nodiscard]] long long climate_color_key() const;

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
    void toggle(Toggle id, int arg);

    /// Folds or unfolds a section; an unfolded one becomes the newest.
    void toggle_section(Section id);

    /// Folds the sections opened longest ago until the status panel fits
    /// the window (the newest one stays open even if it alone does not).
    void fit_panel();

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

    static std::string fmt(const char* f, double v);

    /// Slider text: the value, times `scale`, through a printf format.
    static std::function<std::string(double)> fixed(const char* format, double scale = 1.0);

    /// A slider on one numeric field of the settings, rebuilt on release.
    /// `group` returns the struct that holds the field and is called on const
    /// and non-const settings alike (`[](auto& n) -> auto& { return n.x; }`);
    /// `field` is a double or integer member of it (integers are truncated).
    template <typename Group, typename Struct, typename Value>
    static Slider field_slider(const ViewSettings& settings, std::string label, double lo, double hi, double step,
                               Group group, Value Struct::*field, std::function<std::string(double)> format);

    [[nodiscard]] std::vector<Slider> sliders() const;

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

    /// Rows of the status panel (text lines, sliders and switches).
    [[nodiscard]] Panel build_panel(const std::vector<Slider>& list) const;

    /// Time, orbit and star rows of the planet section.
    template <typename Header, typename Add, typename Labelled, typename Sw, typename SliderRow>
    void add_star_rows(const procgen::StarSystem& star, Header& header, Add& add, Labelled& labelled, Sw& sw,
                       SliderRow& slider) const;

    /// Climate rows of the planet section.
    template <typename Header, typename Add, typename SliderRow>
    void add_climate_rows(const procgen::ClimateMap& m, Header& header, Add& add, SliderRow& slider) const;

    /// Ice ages: the run shown, the glacial mass balance and the orbital
    /// cycles that drive it.
    template <typename Header, typename Add, typename Labelled, typename Sw, typename SliderRow>
    void add_ice_age_rows(Header& header, Add& add, Labelled& labelled, Sw& sw, SliderRow& slider) const;

    /// Winds, rain and clouds: what they give now and over the year, and
    /// the sliders of the moisture model and of the clouds' looks.
    template <typename Header, typename Add, typename Sw, typename SliderRow>
    void add_weather_rows(const procgen::ClimateMap& m, const procgen::Precipitation& pr, Header& header, Add& add,
                          Sw& sw, SliderRow& slider) const;

    /// Rivers and lakes: what they carry and the sliders of the river model.
    template <typename Header, typename Add, typename Sw, typename SliderRow>
    void add_river_rows(const procgen::Rivers& rv, Header& header, Add& add, Sw& sw, SliderRow& slider) const;

    void draw_status_panel() const;

    void draw_cell_panel() const;

    /// Key of the rain colours, at the bottom right, in the units of the mode.
    void draw_rain_legend() const;

    void draw_message() const;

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

}  // namespace sphorex::viewer
