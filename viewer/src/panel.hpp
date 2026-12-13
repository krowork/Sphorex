// Sphorex Viewer — the status panel: its sections of text, sliders and
// switches, and the bar at the bottom of the window with the camera, the zoom
// and the time speed. It is built from a PanelView and knows nothing of ViewerApp: what
// the mouse asks for comes back in a PanelInput, for the app to apply.
//
// The rows of each section are in panel_rows*.cpp (made with panel_rows.hpp);
// the mouse, the folding and the drawing in panel.cpp.
#pragma once

#include "calendar.hpp"
#include "display_options.hpp"
#include "scene.hpp"
#include "settings_changes.hpp"
#include "ui.hpp"

#include <raylib.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

/// What the panel shows: the scene and the state of the view.
struct PanelView {
    const ViewSettings& settings;
    const Scene& scene;
    DisplayOptions display{};
    double zoom_percent = 0.0;
    bool edges_hidden = false;  ///< too many to draw
    bool weather_held = false;  ///< the time runs too fast for the clouds' pattern
    double time_days = 0.0;
    double time_speed = 0.0;    ///< TimeSpeed position
    Vec3 place = kReferencePlace;  ///< where the calendar's clock and season are read
    std::vector<std::string> gpus{};  ///< to choose from (fewer than two: no choice)
    int gpu = -1;                   ///< the one in use
};

/// Where a slider is on screen.
struct SliderPlace {
    Rectangle rect{};  ///< the whole slider; its label starts at the left edge
    float track_x0 = 0.0f;
    float track_x1 = 0.0f;
    bool on_bar = false;  ///< on the bar, not on a row of the panel
};

/// A numeric setting edited with a horizontal slider.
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
    enum class Target { Scene, Zoom, TimeSpeed, Display };
    Target target = Target::Scene;
    std::function<void(DisplayOptions&, double)> set_display{};  ///< instead of `set`, for Target::Display
    SliderPlace place{};

    [[nodiscard]] double snap(double v) const {
        v = std::clamp(v, min, max);
        return step > 0.0 ? std::clamp(min + std::round((v - min) / step) * step, min, max) : v;
    }
};

/// Sections of the panel; a click on a section's header folds or unfolds it.
enum class Section { View, Planet, Tectonics, Relief, Star, Moon, Climate, ClimateModel, IceAge, Weather, RainModel, Rivers,
                     Surface, Help };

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
    bool on_bar = false;  ///< on the bar, not on a row of the panel
};

/// One line of the panel: text (none on the row of a slider), or the header
/// of a section.
struct PanelRow {
    std::string text;
    Color color = kText;
    int section = -1;  ///< Section of a header row
};

/// The panel's rows, the switches placed on them, and the sliders of its open
/// sections and of the bar.
struct PanelRows {
    std::vector<PanelRow> rows;
    std::vector<Switch> switches;
    std::vector<Slider> sliders;
    Rectangle bar{};  ///< the bar at the bottom of the window
    /// The date and the clock, on the bar's first line; empty without a star.
    std::string calendar;
    Vector2 calendar_at{};
};

inline constexpr int kPillWidth = 34;
inline constexpr int kPillHeight = 16;
inline constexpr int kBoxSize = 18;
inline constexpr int kPanelX = 10;
inline constexpr int kPanelY = 10;
inline constexpr int kPanelWidth = 510;
inline constexpr int kTrackX0 = kPanelX + 150;
inline constexpr int kTrackX1 = kPanelX + 300;
inline constexpr int kMargin = 10;  ///< between the panel, the bar and the window's edges
inline constexpr int kBarHeight = kLineHeight + 16;  ///< one line; two with the calendar

/// Where a row of the panel is on screen.
[[nodiscard]] inline Rectangle panel_row_rect(std::size_t row) {
    return {static_cast<float>(kPanelX), static_cast<float>(kPanelY + 8 + static_cast<int>(row) * kLineHeight),
            static_cast<float>(kPanelWidth), static_cast<float>(kLineHeight)};
}

/// Builds the rows of every section, with the contents of the `open` ones;
/// each section adds its sliders where they are shown.
[[nodiscard]] PanelRows build_panel_rows(const PanelView& view, const std::vector<Section>& open);

/// Height of the bar: a second line for the calendar when there is a star.
[[nodiscard]] int bar_height(const PanelView& view);

/// Adds the bar, centred at the bottom of the window: the camera, when there
/// is a planet, the zoom and, when there is a star, the time speed, under the
/// calendar, the clock and the switch of the music.
void add_control_bar(PanelRows& out, const PanelView& view, int screen_width, int screen_height);

/// The mouse in one frame.
struct PanelMouse {
    Vector2 position{};
    bool pressed = false;  ///< the left button went down in this frame
    bool down = false;     ///< the left button is down
    float wheel = 0.0f;
};

/// What the mouse asked of the panel in one frame, to be applied in order.
struct PanelInput {
    struct Flip {
        Toggle id;
        int arg = 0;
    };
    struct Slide {
        Slider slider;
        double value = 0.0;
    };
    std::optional<Flip> flip;
    std::vector<Slide> slides;
    bool used_wheel = false;
};

class StatusPanel {
public:
    /// Builds the panel, folding the sections opened longest ago until it
    /// fits the window above the bar (the newest one stays open even if it
    /// alone does not).
    /// It is what is drawn, and what the mouse acts on in the next frame.
    void fit(const PanelView& view, int screen_width, int screen_height);

    /// Folds and unfolds sections, drags the sliders and returns what is to
    /// be changed.
    [[nodiscard]] PanelInput handle(const PanelMouse& mouse);

    /// A press that started on the panel or the bar is held: the camera ignores it.
    [[nodiscard]] bool captures_mouse() const { return captured_; }

    void draw(Vector2 mouse) const;

    [[nodiscard]] const PanelRows& contents() const { return contents_; }
    [[nodiscard]] bool section_open(Section id) const;

private:
    /// Folds or unfolds a section; an unfolded one becomes the newest.
    void toggle_section(Section id);
    void draw_switch(const Switch& sw, Vector2 mouse) const;
    void draw_header(const PanelRow& row, const Rectangle& rect, Vector2 mouse) const;
    void draw_slider(const Slider& sl, Vector2 mouse) const;

    PanelRows contents_;
    /// The open sections, oldest first (those open at start).
    std::vector<Section> opened_{Section::View, Section::Star, Section::Climate, Section::Planet};
    bool captured_ = false;
    std::optional<std::string> active_slider_;  ///< label of the slider being dragged
    double drag_value_ = 0.0;
    double drag_applied_ = 0.0;
};

}  // namespace sphorex::viewer
