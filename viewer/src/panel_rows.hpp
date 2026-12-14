// Sphorex Viewer — how the rows of the status panel are made, shared by the
// panel_rows sources (not part of panel.hpp).
#pragma once

#include "panel.hpp"

#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::viewer::rows {

/// Switches of a row start under the slider tracks.
inline constexpr float kSwitchX = kTrackX0;

using Format = std::function<std::string(double)>;

inline std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

/// Slider text: the value, times `scale`, through a printf format.
inline Format fixed(const char* format, double scale = 1.0) {
    return [format, scale](double v) { return fmt(format, v * scale); };
}

/// A slider on one numeric field of the settings, rebuilt on release.
/// `group` returns the struct that holds the field and is called on const
/// and non-const settings alike (`[](auto& n) -> auto& { return n.x; }`);
/// `field` is a double or integer member of it (integers are truncated).
template <typename Group, typename Struct, typename Value>
Slider field_slider(const ViewSettings& settings, std::string label, double lo, double hi, double step, Group group,
                    Value Struct::*field, Format format) {
    return {std::move(label), lo, hi, step, static_cast<double>(group(settings).*field), false, std::move(format),
            [group, field](ViewSettings& n, double v) { group(n).*field = static_cast<Value>(v); }};
}

/// The slider, applied while dragging.
inline Slider live(Slider slider) {
    slider.live = true;
    return slider;
}

/// A slider on the display options: nothing is rebuilt.
inline Slider display_slider(std::string label, double lo, double hi, double step, double value, Format format,
                      std::function<void(DisplayOptions&, double)> set) {
    return {std::move(label), lo, hi, step, value, true, std::move(format), [](ViewSettings&, double) {},
            Slider::Target::Display, std::move(set)};
}

/// Adds the rows of the panel, section by section. The rows of a
/// folded section are left out (its header stays, with the switches placed
/// on it), and so are its sliders.
class PanelBuilder {
public:
    PanelBuilder(const ViewSettings& settings, const std::vector<Section>& open, PanelRows& out)
        : settings_(settings), open_(open), out_(out) {}

    void header(Section id, std::string title) {
        out_.rows.push_back({std::move(title), kAccent, static_cast<int>(id)});
        folded_ = std::ranges::find(open_, id) == open_.end();
        skipped_ = 0;
    }

    /// A line of text, through a printf format when there are arguments.
    template <typename... Args>
    void text(Color c, const char* f, Args... args) {
        if (skip()) return;
        if constexpr (sizeof...(args) == 0) {
            out_.rows.push_back({f, c});
        } else {
            char b[160];
            std::snprintf(b, sizeof b, f, args...);
            out_.rows.push_back({b, c});
        }
    }

    /// A label for the switches placed after it on its row.
    void labelled(const char* label) {
        if (!skip()) out_.rows.push_back({label, kText});
    }

    void slider(Slider s) {
        if (skip()) return;
        Rectangle rect = panel_row_rect(out_.rows.size());
        rect.x += 10.0f;
        rect.width -= 10.0f;
        s.place = {rect, float(kTrackX0), float(kTrackX1)};
        out_.rows.push_back({"", kText});
        out_.sliders.push_back(std::move(s));
    }

    /// A slider on one field of the settings (see field_slider).
    template <typename Group, typename Struct, typename Value>
    void param(std::string label, double lo, double hi, double step, Group group, Value Struct::*field,
               Format format) {
        if (folded_) {
            ++skipped_;
            return;
        }
        slider(field_slider(settings_, std::move(label), lo, hi, step, group, field, std::move(format)));
    }

    /// Places a switch on the last row, at x (or after the previous one).
    void sw(Toggle id, bool on, std::string label, int arg = 0, bool box = false, float x = -1.0f,
            std::string alt = {}) {
        if (folded_ && skipped_ > 0) return;  // on a row left out
        const Rectangle row = panel_row_rect(out_.rows.size() - 1);
        if (x >= 0.0f) next_x_ = x;
        const std::string shown = alt.empty() ? label : label + " / " + alt;
        const float text_w = box ? 0.0f : static_cast<float>(MeasureText(shown.c_str(), kFontSize)) + 8.0f;
        const float w = box ? static_cast<float>(kBoxSize) : static_cast<float>(kPillWidth) + 6.0f + text_w;
        out_.switches.push_back({id, arg, on, std::move(label), box, {next_x_, row.y, w, row.height}, std::move(alt)});
        next_x_ += w + (box ? 5.0f : 14.0f);
    }

    /// Where the next switch goes.
    [[nodiscard]] float next_x() const { return next_x_; }

private:
    /// Counts a row left out when the section is folded.
    bool skip() {
        if (folded_) ++skipped_;
        return folded_;
    }

    const ViewSettings& settings_;
    const std::vector<Section>& open_;
    PanelRows& out_;
    bool folded_ = false;
    int skipped_ = 0;  ///< rows left out since the header
    float next_x_ = 0.0f;
};

/// Where the slider fields live in the settings (see field_slider).
inline constexpr auto in_view = [](auto& n) -> auto& { return n; };
inline constexpr auto in_voxels = [](auto& n) -> auto& { return n.config.voxels; };
inline constexpr auto in_tectonics = [](auto& n) -> auto& { return n.config.tectonics; };
inline constexpr auto in_relief = [](auto& n) -> auto& { return n.config.tectonics.relief; };
inline constexpr auto in_star = [](auto& n) -> auto& { return n.config.star_system; };
inline constexpr auto in_moon = [](auto& n) -> auto& { return n.config.moon; };
inline constexpr auto in_climate = [](auto& n) -> auto& { return n.config.climate; };
inline constexpr auto in_glacial = [](auto& n) -> auto& { return n.config.glacial; };
inline constexpr auto in_cycles = [](auto& n) -> auto& { return n.config.glacial.cycles; };
inline constexpr auto in_rain = [](auto& n) -> auto& { return n.config.precipitation; };
inline constexpr auto in_snow = [](auto& n) -> auto& { return n.config.precipitation.snow; };
inline constexpr auto in_clouds = [](auto& n) -> auto& { return n.config.clouds; };
inline constexpr auto in_rivers = [](auto& n) -> auto& { return n.config.rivers; };

/// The sections of the panel, in its order: each adds its header and rows.
void add_view_rows(PanelBuilder& b, const PanelView& view);
void add_planet_rows(PanelBuilder& b, const PanelView& view);
void add_tectonics_rows(PanelBuilder& b, const PanelView& view);
void add_relief_rows(PanelBuilder& b);
void add_star_rows(PanelBuilder& b, const PanelView& view, const star::StarSystem& star);
void add_moon_rows(PanelBuilder& b, const PanelView& view, const procgen::PlanetModels& models);
void add_climate_rows(PanelBuilder& b, const PanelView& view, const climate::ClimateMap& m);
void add_ice_age_rows(PanelBuilder& b, const PanelView& view);
void add_weather_rows(PanelBuilder& b, const PanelView& view, const climate::ClimateMap& m,
                      const climate::Precipitation& pr);
void add_river_rows(PanelBuilder& b, const PanelView& view, const surface::Rivers& rv);
void add_surface_rows(PanelBuilder& b, const PanelView& view);
void add_help_rows(PanelBuilder& b, const PanelView& view);

}  // namespace sphorex::viewer::rows
