// The panel of a deep planet's window: see deep_panel.hpp.
#include "ui/deep_panel.hpp"

#include "scene/frame_pace.hpp"
#include "scene/theme.hpp"
#include "sphorex/ball_layout.hpp"
#include "ui/ui.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <utility>

namespace sphorex::viewer {

namespace {

constexpr int kIconSize = 34;
constexpr int kWidth = 520;
constexpr int kRowPitch = 20;  ///< from a row to the next: all fit in the window
constexpr int kTop = kMargin + kIconSize + 6;  ///< the panel's, just under the icon
constexpr float kLabelX = 12.0f;  ///< from the panel's left edge
constexpr float kSliderX0 = 175.0f;
constexpr float kSliderX1 = 325.0f;
constexpr float kButtonWidth = 110.0f;
constexpr float kButtonHeight = 28.0f;
constexpr Color kOn{90, 160, 230, 255};
constexpr Color kLater{200, 160, 60, 255};
constexpr Color kTrack{70, 78, 98, 255};
constexpr float kHelpWidth = 560.0f;
constexpr float kHelpKeysX = 12.0f;   ///< from the help's left edge
constexpr float kHelpWhatX = 200.0f;

std::string text(const char* format, double v) {
    char b[64];
    std::snprintf(b, sizeof b, format, v);
    return b;
}

/// A slider on one number of the settings, its position the number itself.
/// `field` returns it, of const and non-const settings alike
/// (`[](auto& s) -> auto& { return s.params.pixels; }`).
template <typename Field>
DeepSlider on(std::string label, double lo, double hi, double step, DeepTarget target, Field field,
              const char* format) {
    return {std::move(label), lo, hi, step, target,
            [field](const DeepSettings& s) { return field(s); },
            [field](DeepSettings& s, double v) { field(s) = v; },
            [format](double v) { return text(format, v); }};
}

/// The same with its position the decimal log of the number.
template <typename Field>
DeepSlider on_log(std::string label, double lo, double hi, double step, DeepTarget target, Field field,
                  const char* format) {
    return {std::move(label), std::log10(lo), std::log10(hi), step, target,
            [field](const DeepSettings& s) { return std::log10(std::max(1e-300, field(s))); },
            [field](DeepSettings& s, double v) { field(s) = std::pow(10.0, v); },
            [format](double v) { return text(format, std::pow(10.0, v)); }};
}

/// How fast the time runs: stopped at the left end, else from 1 to 10 000
/// times the clock's, its position the log.
DeepSlider time_slider() {
    constexpr double kStopped = -0.25;
    return {"time", kStopped, 4.0, 0.25, DeepTarget::Time,
            [](const DeepSettings& s) { return s.time_rate > 0.0 ? std::log10(s.time_rate) : kStopped; },
            [](DeepSettings& s, double v) { s.time_rate = v <= kStopped ? 0.0 : std::pow(10.0, v); },
            [](double v) {
                if (v <= kStopped) return std::string("stopped");
                const double rate = std::pow(10.0, v);
                return text(rate < 10.0 ? "%.1f x" : "%.0f x", rate);
            }};
}

/// The least discharge of the rivers: none at the left end (off, < 0), else
/// from 10 to 10 000 m³/s, its position the log.
DeepSlider rivers_slider() {
    constexpr double kOff = 0.9;
    return {"rivers", kOff, 4.0, 0.05, DeepTarget::Regenerate,
            [](const DeepSettings& s) {
                const double least = s.params.ground.rivers.min_discharge_m3s;
                return least > 0.0 ? std::log10(least) : kOff;
            },
            [](DeepSettings& s, double v) {
                s.params.ground.rivers.min_discharge_m3s = v <= kOff ? -1.0 : std::pow(10.0, v);
            },
            [](double v) { return v <= kOff ? std::string("none") : text("%.0f m3/s", std::pow(10.0, v)); }};
}

/// How fine the cells are: the depth of the ball, shown as the thickness of
/// its cells, those of a ball of this radius. Finer to the right, each step
/// √2 times. It stops short of kMaxDeepDepth (which deep.depth takes): on the
/// Earth, past depth 50 the trees in view would take many GB to keep
/// (memory_limits.hpp), and without them they are grown over and over.
DeepSlider cell_size_slider(double ball_radius_m) {
    return {"cell size", 40.0, 50.0, 1.0, DeepTarget::Regenerate,
            [](const DeepSettings& s) { return static_cast<double>(s.params.ground.depth); },
            [](DeepSettings& s, double v) { s.params.ground.depth = static_cast<int>(std::lround(v)); },
            [ball_radius_m](double v) {
                const int depth = static_cast<int>(std::lround(v));
                char b[64];
                std::snprintf(b, sizeof b, "%.2f m (%d)", ball_radius_m / ball_shell_count(depth), depth);
                return std::string(b);
            }};
}

/// The frames a second at most: as many as the screen shows at the left
/// end (0), else from 30 to 240, shown as they are kept in step with a
/// screen refreshed `screen_hz` times a second (0: unknown).
DeepSlider frames_slider(int screen_hz) {
    constexpr double kScreen = 20.0;
    return {"at most", kScreen, 240.0, 10.0, DeepTarget::Frames,
            [](const DeepSettings& s) { return s.params.max_fps > 0.0 ? s.params.max_fps : kScreen; },
            [](DeepSettings& s, double v) { s.params.max_fps = v <= kScreen ? 0.0 : v; },
            [screen_hz](double v) {
                if (screen_hz <= 0) return v <= kScreen ? std::string("the screen's") : text("%.0f a second", v);
                const FramePace pace = frame_pace(v <= kScreen ? 0.0 : v, screen_hz);
                char b[64];
                if (pace.interval == 1) {
                    std::snprintf(b, sizeof b, "%.0f a second, every refresh", pace.fps);
                } else {
                    std::snprintf(b, sizeof b, "%.0f a second, 1 in %d", pace.fps, pace.interval);
                }
                return std::string(b);
            }};
}

/// The music of the seasons, on or off.
DeepSlider music_switch() {
    return {"music", 0.0, 1.0, 1.0, DeepTarget::Music,
            [](const DeepSettings& s) { return s.music ? 1.0 : 0.0; },
            [](DeepSettings& s, double v) { s.music = v >= 0.5; },
            [](double v) { return std::string(v >= 0.5 ? "on (N)" : "off (N)"); }, true};
}

/// The sounds of the planet, on or off.
DeepSlider sounds_switch() {
    return {"sounds", 0.0, 1.0, 1.0, DeepTarget::Sounds,
            [](const DeepSettings& s) { return s.sounds ? 1.0 : 0.0; },
            [](DeepSettings& s, double v) { s.sounds = v >= 0.5; },
            [](double v) { return std::string(v >= 0.5 ? "on (B)" : "off (B)"); }, true};
}

/// The textures of the materials near the eye, on or off.
DeepSlider textures_switch() {
    return {"textures", 0.0, 1.0, 1.0, DeepTarget::View,
            [](const DeepSettings& s) { return s.params.view.textures ? 1.0 : 0.0; },
            [](DeepSettings& s, double v) { s.params.view.textures = v >= 0.5; },
            [](double v) { return std::string(v >= 0.5 ? "on" : "off"); }, true};
}

/// The holes between the leaves near the eye, on or off.
DeepSlider leaf_holes_switch() {
    return {"leaves' holes", 0.0, 1.0, 1.0, DeepTarget::View,
            [](const DeepSettings& s) { return s.params.view.leaf_holes ? 1.0 : 0.0; },
            [](DeepSettings& s, double v) { s.params.view.leaf_holes = v >= 0.5; },
            [](double v) { return std::string(v >= 0.5 ? "on" : "off"); }, true};
}

/// What falls, fading from cell to cell or moving smoothly.
DeepSlider fall_switch() {
    return {"falls on the grid", 0.0, 1.0, 1.0, DeepTarget::View,
            [](const DeepSettings& s) { return s.params.view.fall_fades ? 1.0 : 0.0; },
            [](DeepSettings& s, double v) { s.params.view.fall_fades = v >= 0.5; },
            [](double v) { return std::string(v >= 0.5 ? "on (F)" : "off (F)"); }, true};
}

/// The theme, its position its place among the names.
DeepSlider theme_slider(const std::vector<std::string>& themes) {
    std::vector<std::string> names{std::string(kDefaultTheme)};
    names.insert(names.end(), themes.begin(), themes.end());
    const auto last = static_cast<double>(names.size() - 1);
    return {"theme", 0.0, last, 1.0, DeepTarget::Theme,
            [names](const DeepSettings& s) {
                const auto at = std::ranges::find(names, s.params.view.theme);
                return at == names.end() ? 0.0 : static_cast<double>(at - names.begin());
            },
            [names](DeepSettings& s, double v) { s.params.view.theme = names[static_cast<std::size_t>(std::lround(v))]; },
            [names](double v) {
                // Of a path, its folder; cut to the room there is.
                std::string name = names[static_cast<std::size_t>(std::lround(v))];
                while (name.size() > 1 && (name.back() == '/' || name.back() == '\\')) name.pop_back();
                name.erase(0, name.find_last_of("/\\") + 1);
                return name.size() > 16 ? name.substr(0, 13) + "..." : name;
            }};
}

/// Where a switch is: a pill at the left of the slider's track.
constexpr float kPillW = static_cast<float>(kPillWidth);
constexpr float kPillH = static_cast<float>(kPillHeight);

}  // namespace

double DeepSlider::snap(double v) const {
    v = std::clamp(v, min, max);
    return step > 0.0 ? std::clamp(min + std::round((v - min) / step) * step, min, max) : v;
}

std::vector<DeepPanelSection> deep_panel_sections(int screen_hz, double ball_radius_m,
                                                  const std::vector<std::string>& themes) {
    using T = DeepTarget;
    return {
        {"TIME", "", {time_slider()}},
        {"SOUND", "", {sounds_switch(), music_switch()}},
        {"FRAMES", "fewer warm the GPU less", {frames_slider(screen_hz)}},
        {"DETAIL", "the cells, with Apply",
         {theme_slider(themes), textures_switch(), leaf_holes_switch(), fall_switch(),
          on("cells", 1.0, 32.0, 0.5, T::Regenerate, [](auto& s) -> auto& { return s.params.pixels; },
             "%.1f px"),
          on("clouds' cells", 4.0, 128.0, 1.0, T::Regenerate,
             [](auto& s) -> auto& { return s.params.cloud_pixels; }, "%.0f px")}},
        {"WATER AND AIR", "",
         {on("water", 0.005, 0.3, 0.005, T::View, [](auto& s) -> auto& { return s.params.view.water_sigma; },
             "%.3f per m"),
          on_log("haze", 2'000.0, 300'000.0, 0.05, T::View,
                 [](auto& s) -> auto& { return s.params.view.air_m; }, "%.0f m"),
          on_log("haze's height", 300.0, 30'000.0, 0.05, T::View,
                 [](auto& s) -> auto& { return s.params.view.air_scale_m; }, "%.0f m"),
          on_log("sky's height", 2'000.0, 200'000.0, 0.05, T::View,
                 [](auto& s) -> auto& { return s.params.view.sky_scale_m; }, "%.0f m"),
          on("blur", 0.0, 4.0, 0.1, T::View, [](auto& s) -> auto& { return s.params.view.blur_px; }, "%.1f px"),
          on_log("blur's distance", 1'000.0, 300'000.0, 0.05, T::View,
                 [](auto& s) -> auto& { return s.params.view.blur_m; }, "%.0f m")}},
        {"TERRAIN", "with Apply: the ground is made again",
         {cell_size_slider(ball_radius_m),
          on("relief's detail", 0.0, 2'000.0, 10.0, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.detail_amplitude_m; }, "%.0f m"),
          on_log("its longest wave", 1'000.0, 1e6, 0.05, T::Regenerate,
                 [](auto& s) -> auto& { return s.params.ground.detail_wavelength_m; }, "%.0f m"),
          on("mountains", 0.0, 8.0, 0.1, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.mountains.amplitude; }, "%.1fx detail"),
          on("their ridges", 0.0, 1.0, 0.05, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.mountains.ridges; }, "%.2f"),
          on("old massifs", 0.0, 1.0, 0.05, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.regions.massifs; }, "%.2f of a mountain"),
          on("plains", 0.05, 1.0, 0.05, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.regions.plains; }, "%.2fx detail"),
          on("valleys' cut", 0.0, 5.0, 0.1, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.valleys.cut; }, "%.1f"),
          on("gullies", 0.0, 0.2, 0.01, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.valleys.gullies; }, "%.2f of their width"),
          on("caves", 0.0, 500.0, 10.0, T::Regenerate,
             [](auto& s) -> auto& { return s.params.ground.caves.depth_m; }, "%.0f m deep"),
          rivers_slider()}},
    };
}

const std::vector<DeepHelpLine>& deep_help_lines() {
    static const std::vector<DeepHelpLine> lines{
        {"mouse", "look around"},
        {"Esc", "show or hide these controls"},
        {"W A S D", "move"},
        {"Space, C", "up, down (flying)"},
        {"Shift", "8 times faster"},
        {"wheel", "the speed; from above, nearer or farther"},
        {"G", "walk (Space jumps) or fly"},
        {"O", "to orbit and back"},
        {"I", "to the isometric view and back"},
        {"Q, E", "turn the cell chosen, or the isometric view"},
        {"right drag", "turn the isometric view"},
        {"from above", "drag: move the planet; click: land there"},
        {"PageUp, PageDown", "zoom in and out"},
        {"right click", "choose a cell and its material, or erase"},
        {"left click", "put the cell chosen, or erase"},
        {"middle click", "put water"},
        {"R, Shift R", "slope the top, the bottom; again: whole"},
        {"X, Shift X", "blow up what is looked at; a larger charge"},
        {"T, Y", "the time later, earlier"},
        {"N", "the music on or off"},
        {"F", "what falls: on the grid or smooth"},
        {"B", "the wind, the rain, the water, the steps"},
        {"M", "the map around; in orbit, of the climate"},
        {"F5", "save the edits"},
        {"F12", "screenshot"},
    };
    return lines;
}

DeepPanel::DeepPanel(DeepSettings settings, double ball_radius_m, std::vector<std::string> themes)
    : settings_(std::move(settings)),
      applied_(settings_),
      ball_radius_m_(ball_radius_m),
      themes_(std::move(themes)) {
    const std::string& theme = settings_.params.view.theme;
    if (theme != kDefaultTheme && std::ranges::find(themes_, theme) == themes_.end()) themes_.push_back(theme);
    sections_ = deep_panel_sections(0, ball_radius_m_, themes_);
}

void DeepPanel::set_screen_hz(int screen_hz) {
    if (screen_hz == screen_hz_) return;
    screen_hz_ = screen_hz;
    // The slider being dragged, if any, is found again among the new ones.
    const std::string dragged = active_ != nullptr ? active_->label : std::string();
    sections_ = deep_panel_sections(screen_hz, ball_radius_m_, themes_);
    active_ = nullptr;
    for (const DeepPanelSection& section : sections_) {
        for (const DeepSlider& sl : section.sliders) {
            if (!dragged.empty() && sl.label == dragged) active_ = &sl;
        }
    }
}

bool DeepPanel::pending() const {
    for (const DeepPanelSection& section : sections_) {
        for (const DeepSlider& sl : section.sliders) {
            if (sl.target == DeepTarget::Regenerate && sl.get(settings_) != sl.get(applied_)) return true;
        }
    }
    return false;
}

void DeepPanel::mark_applied() { applied_ = settings_; }

void DeepPanel::mark_applied(const DeepParams& params) {
    applied_ = settings_;
    applied_.params = params;
}

void DeepPanel::set_open(bool open) noexcept {
    open_ = open;
    if (open_) help_open_ = false;
    else active_ = nullptr;
}

void DeepPanel::set_help_open(bool open) noexcept {
    help_open_ = open;
    if (help_open_) set_open(false);
}

Rectangle DeepPanel::exit_rect(int screen_width) {
    return {static_cast<float>(screen_width - kMargin - kIconSize), static_cast<float>(kMargin),
            static_cast<float>(kIconSize), static_cast<float>(kIconSize)};
}

Rectangle DeepPanel::icon_rect(int screen_width) {
    Rectangle icon = exit_rect(screen_width);
    icon.x -= icon.width + 8.0f;
    return icon;
}

Rectangle DeepPanel::help_rect(int screen_width) {
    Rectangle help = icon_rect(screen_width);
    help.x -= help.width + 8.0f;
    return help;
}

Rectangle DeepPanel::help_box_rect(int screen_width) {
    // A title, its lines, and a margin above and under.
    const auto lines = static_cast<float>(deep_help_lines().size() + 1);
    return {static_cast<float>(screen_width - kMargin) - kHelpWidth, static_cast<float>(kTop), kHelpWidth,
            16.0f + lines * static_cast<float>(kLineHeight)};
}

std::vector<DeepPanel::Row> DeepPanel::rows() const {
    std::vector<Row> out;
    for (std::size_t i = 0; i < sections_.size(); ++i) {
        const int section = static_cast<int>(i);
        out.push_back({section});
        if (!sections_[i].note.empty()) out.push_back({section, nullptr, true});
        for (const DeepSlider& sl : sections_[i].sliders) out.push_back({section, &sl});
    }
    return out;
}

float DeepPanel::row_y(std::size_t row) const { return static_cast<float>(kTop + 8 + static_cast<int>(row) * kRowPitch); }

Rectangle DeepPanel::panel_rect(int screen_width) const {
    const float bottom = row_y(rows().size()) + 8.0f + kButtonHeight + 6.0f + (status_.empty() ? 0.0f : kLineHeight) + 8.0f;
    return {static_cast<float>(screen_width - kMargin - kWidth), static_cast<float>(kTop), static_cast<float>(kWidth),
            bottom - static_cast<float>(kTop)};
}

Rectangle DeepPanel::apply_rect(int screen_width) const {
    const Rectangle panel = panel_rect(screen_width);
    return {panel.x + kLabelX, row_y(rows().size()) + 8.0f, kButtonWidth, kButtonHeight};
}

Rectangle DeepPanel::save_rect(int screen_width) const {
    Rectangle apply = apply_rect(screen_width);
    apply.x += kButtonWidth + 10.0f;
    return apply;
}

std::optional<Rectangle> DeepPanel::track_rect(const std::string& label, int screen_width) const {
    const std::vector<Row> all = rows();
    const float x = panel_rect(screen_width).x;
    for (std::size_t r = 0; r < all.size(); ++r) {
        if (all[r].slider != nullptr && all[r].slider->label == label) {
            return Rectangle{x + kSliderX0, row_y(r), kSliderX1 - kSliderX0, static_cast<float>(kRowPitch)};
        }
    }
    return std::nullopt;
}

double DeepPanel::track_value(const DeepSlider& slider, float x, int screen_width) const {
    const float x0 = panel_rect(screen_width).x + kSliderX0;
    const double t = std::clamp(static_cast<double>((x - x0) / (kSliderX1 - kSliderX0)), 0.0, 1.0);
    return slider.snap(slider.min + t * (slider.max - slider.min));
}

DeepPanelInput DeepPanel::handle(const PanelMouse& mouse, int screen_width) {
    DeepPanelInput input;
    const Vector2 at = mouse.position;
    const bool on_icon = CheckCollisionPointRec(at, icon_rect(screen_width));
    const bool on_exit = CheckCollisionPointRec(at, exit_rect(screen_width));
    const bool on_help = CheckCollisionPointRec(at, help_rect(screen_width));
    const bool on_help_box = help_open_ && CheckCollisionPointRec(at, help_box_rect(screen_width));
    const bool on_panel = open_ && CheckCollisionPointRec(at, panel_rect(screen_width));
    const auto apply = [&](const DeepSlider& sl, double v) {
        sl.set(settings_, v);
        if (sl.live()) input.changed.push_back(sl.target);
    };

    if (mouse.pressed && on_exit) {
        captured_ = true;
        input.quit = true;
    }
    if (mouse.pressed && (on_help || on_help_box)) {
        captured_ = true;
        if (on_help) {
            set_help_open(!help_open_);
            input.help = true;
        }
    }
    if (mouse.pressed && (on_icon || on_panel)) {
        captured_ = true;
        if (on_icon) {
            set_open(!open_);
            input.toggled = true;
        } else if (CheckCollisionPointRec(at, apply_rect(screen_width))) {
            input.apply = pending();
        } else if (CheckCollisionPointRec(at, save_rect(screen_width))) {
            input.save = true;
        } else {
            const std::vector<Row> all = rows();
            const float x = panel_rect(screen_width).x;
            for (std::size_t r = 0; r < all.size(); ++r) {
                const Rectangle row{x, row_y(r), static_cast<float>(kWidth), static_cast<float>(kRowPitch)};
                if (all[r].slider == nullptr || !CheckCollisionPointRec(at, row)) continue;
                if (all[r].slider->toggle) {
                    // A click anywhere on its row turns it over.
                    const DeepSlider& sw = *all[r].slider;
                    apply(sw, sw.get(settings_) >= 0.5 * (sw.min + sw.max) ? sw.min : sw.max);
                } else if (at.x >= x + kSliderX0 - 10.0f && at.x <= x + kSliderX1 + 10.0f) {
                    active_ = all[r].slider;
                    drag_value_ = drag_applied_ = active_->get(settings_);
                }
            }
        }
    }
    if (active_ != nullptr) {
        if (mouse.down) {
            drag_value_ = track_value(*active_, at.x, screen_width);
            if (active_->live() && drag_value_ != drag_applied_) {
                drag_applied_ = drag_value_;
                apply(*active_, drag_value_);
            }
        } else {
            if (drag_value_ != drag_applied_) apply(*active_, drag_value_);
            active_ = nullptr;
        }
    }
    // The wheel over a slider: one step.
    if (mouse.wheel != 0.0f && active_ == nullptr && on_panel) {
        const std::vector<Row> all = rows();
        const float x = panel_rect(screen_width).x;
        for (std::size_t r = 0; r < all.size(); ++r) {
            const Rectangle row{x, row_y(r), static_cast<float>(kWidth), static_cast<float>(kRowPitch)};
            if (all[r].slider == nullptr || !CheckCollisionPointRec(at, row)) continue;
            const DeepSlider& sl = *all[r].slider;
            const double from = sl.get(settings_);
            const double v = sl.snap(from + (mouse.wheel > 0.0f ? sl.step : -sl.step));
            if (v != from) apply(sl, v);
        }
    }
    input.captures = captured_ || on_icon || on_exit || on_help || on_help_box || on_panel;
    if (!mouse.down && !mouse.pressed) captured_ = false;
    return input;
}

void DeepPanel::draw_button(const Rectangle& rect, const char* label, bool enabled, Vector2 mouse) const {
    const bool hot = enabled && active_ == nullptr && CheckCollisionPointRec(mouse, rect);
    const Color fill = !enabled ? Color{40, 44, 56, 255} : hot ? Color{60, 110, 170, 255} : Color{45, 80, 125, 255};
    DrawRectangleRounded(rect, 0.3f, 4, fill);
    DrawRectangleRoundedLinesEx(rect, 0.3f, 4, 1.5f, !enabled ? kTrack : hot ? kAccent : kOn);
    const int tw = MeasureText(label, kFontSize);
    DrawText(label, static_cast<int>(rect.x + (rect.width - static_cast<float>(tw)) * 0.5f),
             static_cast<int>(rect.y + (rect.height - kFontSize) * 0.5f), kFontSize, enabled ? kText : kDim);
}

void DeepPanel::draw_help(Vector2 mouse, int screen_width, bool open) {
    // The icon: a question mark.
    const Rectangle icon = help_rect(screen_width);
    const bool hot = CheckCollisionPointRec(mouse, icon);
    DrawRectangleRounded(icon, 0.25f, 4, open ? Color{40, 60, 90, 230} : kPanel);
    DrawRectangleRoundedLinesEx(icon, 0.25f, 4, 1.5f, hot ? kAccent : Color{70, 78, 98, 255});
    constexpr int kMarkSize = 24;
    const int mw = MeasureText("?", kMarkSize);
    DrawText("?", static_cast<int>(icon.x + (icon.width - static_cast<float>(mw)) * 0.5f),
             static_cast<int>(icon.y + (icon.height - kMarkSize) * 0.5f) + 1, kMarkSize, hot || open ? kAccent : kText);
    if (!open) return;

    // The keys, under the icons.
    const Rectangle box = help_box_rect(screen_width);
    draw_panel_box(static_cast<int>(box.x), static_cast<int>(box.y), static_cast<int>(box.width),
                   static_cast<int>(box.height));
    int y = static_cast<int>(box.y) + 8;
    DrawText("KEYS", static_cast<int>(box.x + kHelpKeysX), y, kFontSize, kAccent);
    y += kLineHeight;
    for (const DeepHelpLine& line : deep_help_lines()) {
        DrawText(line.keys.c_str(), static_cast<int>(box.x + kHelpKeysX), y, kFontSize, kText);
        DrawText(line.what.c_str(), static_cast<int>(box.x + kHelpWhatX), y, kFontSize, kDim);
        y += kLineHeight;
    }
}

void DeepPanel::draw(Vector2 mouse, int screen_width) const {
    // The icon: three lines, as of a menu.
    const Rectangle icon = icon_rect(screen_width);
    const bool icon_hot = CheckCollisionPointRec(mouse, icon);
    DrawRectangleRounded(icon, 0.25f, 4, open_ ? Color{40, 60, 90, 230} : kPanel);
    DrawRectangleRoundedLinesEx(icon, 0.25f, 4, 1.5f, icon_hot ? kAccent : Color{70, 78, 98, 255});
    for (int i = 0; i < 3; ++i) {
        DrawRectangleRounded({icon.x + 8.0f, icon.y + 9.0f + 7.0f * static_cast<float>(i), icon.width - 16.0f, 3.0f},
                             1.0f, 4, icon_hot || open_ ? kAccent : kText);
    }
    // The exit icon: a cross, red under the mouse.
    const Rectangle exit = exit_rect(screen_width);
    const bool exit_hot = CheckCollisionPointRec(mouse, exit);
    DrawRectangleRounded(exit, 0.25f, 4, exit_hot ? Color{120, 40, 40, 230} : kPanel);
    DrawRectangleRoundedLinesEx(exit, 0.25f, 4, 1.5f, exit_hot ? Color{240, 110, 100, 255} : Color{70, 78, 98, 255});
    const float in = 10.0f;
    const Color cross = exit_hot ? Color{255, 225, 220, 255} : kText;
    DrawLineEx({exit.x + in, exit.y + in}, {exit.x + exit.width - in, exit.y + exit.height - in}, 3.0f, cross);
    DrawLineEx({exit.x + exit.width - in, exit.y + in}, {exit.x + in, exit.y + exit.height - in}, 3.0f, cross);
    draw_help(mouse, screen_width, help_open_);
    if (!open_) return;

    const Rectangle panel = panel_rect(screen_width);
    draw_panel_box(static_cast<int>(panel.x), static_cast<int>(panel.y), static_cast<int>(panel.width),
                   static_cast<int>(panel.height));
    const std::vector<Row> all = rows();
    for (std::size_t r = 0; r < all.size(); ++r) {
        const Row& row = all[r];
        const float y = row_y(r);
        const int iy = static_cast<int>(y);
        if (row.slider == nullptr) {
            const DeepPanelSection& section = sections_[static_cast<std::size_t>(row.section)];
            if (row.note) DrawText(section.note.c_str(), static_cast<int>(panel.x + kLabelX), iy, kFontSize, kDim);
            else DrawText(section.title.c_str(), static_cast<int>(panel.x + kLabelX), iy, kFontSize, kAccent);
            continue;
        }
        const DeepSlider& sl = *row.slider;
        const bool active = active_ == &sl;
        const Rectangle rect{panel.x, y, panel.width, static_cast<float>(kRowPitch)};
        const bool hot = active || (active_ == nullptr && CheckCollisionPointRec(mouse, rect));
        if (sl.toggle) {
            const bool on = sl.get(settings_) >= 0.5 * (sl.min + sl.max);
            const Rectangle pill{panel.x + kSliderX0, y + (kLineHeight - kPillH) * 0.5f - 1.0f, kPillW, kPillH};
            DrawText(sl.label.c_str(), static_cast<int>(panel.x + kLabelX + 10.0f), iy, kFontSize, hot ? kAccent : kText);
            DrawRectangleRounded(pill, 1.0f, 8, on ? kOn : kTrack);
            const float knob = kPillH * 0.5f - 2.0f;
            DrawCircleV({on ? pill.x + pill.width - knob - 2.0f : pill.x + knob + 2.0f, pill.y + kPillH * 0.5f}, knob,
                        hot ? kAccent : kText);
            DrawText(sl.format(on ? sl.max : sl.min).c_str(), static_cast<int>(pill.x + pill.width) + 14, iy, kFontSize,
                     kText);
            continue;
        }
        // The value itself, but while it is dragged: it may be off the steps.
        const double v = active ? drag_value_ : sl.get(settings_);
        const float t =
            sl.max > sl.min ? static_cast<float>(std::clamp((v - sl.min) / (sl.max - sl.min), 0.0, 1.0)) : 0.0f;
        const float x0 = panel.x + kSliderX0;
        const float x1 = panel.x + kSliderX1;
        const float cy = y + kLineHeight * 0.5f - 1.0f;
        const float kx = x0 + t * (x1 - x0);
        DrawText(sl.label.c_str(), static_cast<int>(panel.x + kLabelX + 10.0f), iy, kFontSize, hot ? kAccent : kText);
        DrawRectangleRounded({x0, cy - 3.0f, x1 - x0, 6.0f}, 1.0f, 6, kTrack);
        DrawRectangleRounded({x0, cy - 3.0f, kx - x0, 6.0f}, 1.0f, 6, sl.target == DeepTarget::Regenerate ? kLater : kOn);
        DrawCircleV({kx, cy}, hot ? 8.0f : 7.0f, hot ? kAccent : kText);
        std::string value = sl.format(v);
        const bool waiting = sl.target == DeepTarget::Regenerate && v != sl.get(applied_);
        if (waiting) value += " *";
        DrawText(value.c_str(), static_cast<int>(x1) + 14, iy, kFontSize, active ? kAccent : waiting ? kLater : kText);
    }
    // The buttons, and what is waiting for Apply.
    const bool waiting = pending();
    draw_button(apply_rect(screen_width), "Apply", waiting, mouse);
    const Rectangle save = save_rect(screen_width);
    draw_button(save, "Save", true, mouse);
    if (waiting) {
        DrawText("changes wait for Apply", static_cast<int>(save.x + save.width + 12.0f),
                 static_cast<int>(save.y + (save.height - kFontSize) * 0.5f), kFontSize, kLater);
    }
    if (!status_.empty()) {
        // Cut to the panel's width.
        std::string shown = status_;
        const int room = static_cast<int>(panel.width - 2.0f * kLabelX);
        if (MeasureText(shown.c_str(), kFontSize) > room) {
            while (!shown.empty() && MeasureText((shown + "...").c_str(), kFontSize) > room) shown.pop_back();
            shown += "...";
        }
        DrawText(shown.c_str(), static_cast<int>(panel.x + kLabelX), static_cast<int>(save.y + save.height + 6.0f),
                 kFontSize, kDim);
    }
}

namespace {

constexpr float kCameraBoxWidth = 380.0f;
constexpr float kCameraLabelX = kMargin + 12.0f;
constexpr float kZoomX0 = kMargin + 80.0f;
constexpr float kZoomX1 = kMargin + 250.0f;

constexpr std::array<DeepCameraMode, 3> kCameraModes{DeepCameraMode::Surface, DeepCameraMode::Isometric,
                                                     DeepCameraMode::Orbit};

const char* mode_name(DeepCameraMode mode) {
    switch (mode) {
        case DeepCameraMode::Surface: return "surface";
        case DeepCameraMode::Isometric: return "isometric";
        case DeepCameraMode::Orbit: return "orbit";
    }
    return "";
}

/// A height or a distance, in metres or kilometres.
std::string length_text(double m) {
    return m < 1000.0 ? text("%.0f m", m) : text(m < 10'000.0 ? "%.1f km" : "%.0f km", m / 1000.0);
}

float camera_row_y(int row) { return static_cast<float>(kMargin + 8 + row * (kLineHeight + 4)); }

}  // namespace

Rectangle DeepCameraControls::box_rect(const DeepCameraView& view) {
    (void)view;  // the same with all the cameras: the switch and the zoom
    return {static_cast<float>(kMargin), static_cast<float>(kMargin), kCameraBoxWidth,
            static_cast<float>(2 * (kLineHeight + 4) + 12)};
}

Rectangle DeepCameraControls::mode_rect(DeepCameraMode mode) {
    const float width = (kCameraBoxWidth - 24.0f) / static_cast<float>(kCameraModes.size());
    return {kCameraLabelX + static_cast<float>(mode) * width, camera_row_y(0), width, static_cast<float>(kLineHeight)};
}

Rectangle DeepCameraControls::zoom_track() {
    return {kZoomX0, camera_row_y(1), kZoomX1 - kZoomX0, static_cast<float>(kLineHeight)};
}

double DeepCameraControls::zoom_of(double height_m, const DeepCameraView& view) {
    const double span = std::log(view.most_m / view.least_m);
    if (!(span > 0.0)) return 0.0;
    return std::clamp(1.0 - std::log(height_m / view.least_m) / span, 0.0, 1.0);
}

double DeepCameraControls::height_of(double zoom, const DeepCameraView& view) {
    return view.least_m * std::pow(view.most_m / view.least_m, 1.0 - std::clamp(zoom, 0.0, 1.0));
}

double DeepCameraControls::binoculars_of(double zoom, const DeepCameraView& view) {
    if (!(view.most_zoom > 1.0)) return 0.0;
    return std::clamp(std::log(zoom) / std::log(view.most_zoom), 0.0, 1.0);
}

double DeepCameraControls::zoom_at(double position, const DeepCameraView& view) {
    return std::pow(view.most_zoom, std::clamp(position, 0.0, 1.0));
}

double DeepCameraControls::position(const DeepCameraView& view) {
    return view.mode == DeepCameraMode::Surface ? binoculars_of(view.zoom, view) : zoom_of(view.height_m, view);
}

void DeepCameraControls::set_position(double position, const DeepCameraView& view, DeepCameraInput& input) {
    if (view.mode == DeepCameraMode::Surface) input.zoom = zoom_at(position, view);
    else input.height_m = height_of(position, view);
}

DeepCameraInput DeepCameraControls::handle(const PanelMouse& mouse, const DeepCameraView& view) {
    DeepCameraInput input;
    const Vector2 at = mouse.position;
    const bool on_box = CheckCollisionPointRec(at, box_rect(view));
    const Rectangle track = zoom_track();
    const Rectangle zoom_row{static_cast<float>(kMargin), track.y, kCameraBoxWidth, track.height};
    const auto along = [&](float x) { return static_cast<double>((x - track.x) / track.width); };
    if (mouse.pressed && on_box) {
        captured_ = true;
        for (const DeepCameraMode mode : kCameraModes) {
            if (CheckCollisionPointRec(at, mode_rect(mode)) && mode != view.mode) input.mode = mode;
        }
        if (CheckCollisionPointRec(at, zoom_row) && at.x >= track.x - 10.0f &&
                   at.x <= track.x + track.width + 10.0f) {
            dragging_ = true;
        }
    }
    if (dragging_) {
        if (mouse.down || mouse.pressed) set_position(along(at.x), view, input);
        if (!mouse.down) dragging_ = false;
    }
    // The wheel over the slider: a twentieth of it.
    if (!dragging_ && mouse.wheel != 0.0f && CheckCollisionPointRec(at, zoom_row)) {
        set_position(position(view) + (mouse.wheel > 0.0f ? 0.05 : -0.05), view, input);
    }
    input.captures = captured_ || on_box;
    if (!mouse.down && !mouse.pressed) captured_ = false;
    return input;
}

void DeepCameraControls::draw(Vector2 mouse, const DeepCameraView& view) const {
    const Rectangle box = box_rect(view);
    draw_panel_box(static_cast<int>(box.x), static_cast<int>(box.y), static_cast<int>(box.width),
                   static_cast<int>(box.height));
    // The switch: the three cameras side by side, the one in use lit.
    for (const DeepCameraMode mode : kCameraModes) {
        const Rectangle rect = mode_rect(mode);
        const bool used = mode == view.mode;
        const bool hot = !dragging_ && CheckCollisionPointRec(mouse, rect);
        const char* name = mode_name(mode);
        DrawRectangleRounded({rect.x + 1.0f, rect.y - 2.0f, rect.width - 2.0f, rect.height}, 0.4f, 6, used ? kOn : kTrack);
        DrawText(name, static_cast<int>(rect.x + (rect.width - static_cast<float>(MeasureText(name, kFontSize))) * 0.5f),
                 static_cast<int>(rect.y), kFontSize, hot ? kAccent : used ? kText : kDim);
    }
    // The zoom: the height or the distance; on the surface, the binoculars'.
    const Rectangle track = zoom_track();
    const Rectangle row{box.x, track.y, box.width, track.height};
    const bool zoom_hot = dragging_ || CheckCollisionPointRec(mouse, row);
    const float t = static_cast<float>(position(view));
    const float zy = track.y + track.height * 0.5f - 1.0f;
    const float kx = track.x + t * track.width;
    DrawText("zoom", static_cast<int>(kCameraLabelX), static_cast<int>(track.y), kFontSize, zoom_hot ? kAccent : kText);
    DrawRectangleRounded({track.x, zy - 3.0f, track.width, 6.0f}, 1.0f, 6, kTrack);
    DrawRectangleRounded({track.x, zy - 3.0f, kx - track.x, 6.0f}, 1.0f, 6, kOn);
    DrawCircleV({kx, zy}, zoom_hot ? 8.0f : 7.0f, zoom_hot ? kAccent : kText);
    const std::string value = view.mode != DeepCameraMode::Surface ? length_text(view.height_m)
                              : text(view.zoom < 9.95 ? "x%.1f" : "x%.0f", view.zoom);
    DrawText(value.c_str(), static_cast<int>(track.x + track.width) + 14,
             static_cast<int>(track.y), kFontSize, dragging_ ? kAccent : kText);
}

}  // namespace sphorex::viewer
