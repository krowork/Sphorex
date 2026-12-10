// Sphorex Viewer — the status panel: its sections of text, sliders and
// switches. It is built from a PanelView and knows nothing of ViewerApp: what
// the mouse asks for comes back in a PanelInput, for the app to apply.
//
// The rows of each section are in panel_rows.cpp; the mouse, the folding and
// the drawing in panel.cpp.
#pragma once

#include "scene.hpp"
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
    double zoom_percent = 0.0;
    bool show_edges = true;
    bool show_faces = true;
    bool show_axes = true;
    bool show_clouds = true;
    bool show_rain = true;
    bool edges_hidden = false;  ///< too many to draw
    bool star_light = true;     ///< planet lit by its star (else by the headlight)
    bool daily_mean = false;    ///< starlight averaged over each day
    bool weather_held = false;  ///< the time runs too fast for the clouds' pattern
    double time_days = 0.0;
    double time_speed = 0.0;    ///< TimeSpeed position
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
    enum class Target { Scene, Zoom, TimeSpeed };
    Target target = Target::Scene;

    [[nodiscard]] double snap(double v) const {
        v = std::clamp(v, min, max);
        return step > 0.0 ? std::clamp(min + std::round((v - min) / step) * step, min, max) : v;
    }
};

/// What a switch turns on or off.
enum class Toggle { RadialMode, Edges, Faces, Axes, Octant, AllOctants, Planet, SeaMode, Water, Clouds, Rain, Rivers, IceSnow, StarRandom, StarLight, DailyMean };

/// Sections of the panel; a click on a section's header folds or unfolds it.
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

/// One line of the panel: text, or a slider (index into the panel's
/// sliders), or the header of a section.
struct PanelRow {
    std::string text;
    Color color = kText;
    int slider = -1;
    int section = -1;  ///< Section of a header row
};

/// The panel's rows, the switches placed on them and the sliders of its
/// open sections.
struct PanelRows {
    std::vector<PanelRow> rows;
    std::vector<Switch> switches;
    std::vector<Slider> sliders;
};

inline constexpr int kPillWidth = 34;
inline constexpr int kPillHeight = 16;
inline constexpr int kBoxSize = 18;
inline constexpr int kPanelX = 10;
inline constexpr int kPanelY = 10;
inline constexpr int kPanelWidth = 510;
inline constexpr int kTrackX0 = kPanelX + 150;
inline constexpr int kTrackX1 = kPanelX + 300;

/// Where a row of the panel is on screen.
[[nodiscard]] inline Rectangle panel_row_rect(std::size_t row) {
    return {static_cast<float>(kPanelX), static_cast<float>(kPanelY + 8 + static_cast<int>(row) * kLineHeight),
            static_cast<float>(kPanelWidth), static_cast<float>(kLineHeight)};
}

/// Builds the rows of every section, with the contents of the `open` ones;
/// each section adds its sliders where they are shown.
[[nodiscard]] PanelRows build_panel_rows(const PanelView& view, const std::vector<Section>& open);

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
    /// fits the window (the newest one stays open even if it alone does not).
    /// It is what is drawn, and what the mouse acts on in the next frame.
    void fit(const PanelView& view, int screen_height);

    /// Folds and unfolds sections, drags the sliders and returns what is to
    /// be changed.
    [[nodiscard]] PanelInput handle(const PanelMouse& mouse);

    /// A press that started on the panel is held: the camera ignores it.
    [[nodiscard]] bool captures_mouse() const { return captured_; }

    void draw(Vector2 mouse) const;

    [[nodiscard]] const PanelRows& contents() const { return contents_; }
    [[nodiscard]] bool section_open(Section id) const;

private:
    /// Folds or unfolds a section; an unfolded one becomes the newest.
    void toggle_section(Section id);
    void draw_switch(const Switch& sw, Vector2 mouse) const;
    void draw_header(const PanelRow& row, const Rectangle& rect, Vector2 mouse) const;
    void draw_slider(const Slider& sl, const Rectangle& rect, Vector2 mouse) const;

    PanelRows contents_;
    /// The open sections, oldest first (those open at start).
    std::vector<Section> opened_{Section::View, Section::Star, Section::Climate, Section::Planet};
    bool captured_ = false;
    std::optional<std::string> active_slider_;  ///< label of the slider being dragged
    double drag_value_ = 0.0;
    double drag_applied_ = 0.0;
};

}  // namespace sphorex::viewer
