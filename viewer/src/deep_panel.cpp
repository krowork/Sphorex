// The panel of a deep planet's window: see deep_panel.hpp.
#include "deep_panel.hpp"

#include "ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace sphorex::viewer {

namespace {

constexpr int kIconSize = 34;
constexpr int kWidth = 520;
/// The panel's top: under the icon and the four lines of text in the top
/// left corner, which a narrow window would bring under it.
constexpr int kTop = kMargin + 4 * kLineHeight + 24;
constexpr float kLabelX = 12.0f;  ///< from the panel's left edge
constexpr float kSliderX0 = 175.0f;
constexpr float kSliderX1 = 325.0f;
constexpr float kButtonWidth = 110.0f;
constexpr float kButtonHeight = 28.0f;
constexpr Color kOn{90, 160, 230, 255};
constexpr Color kLater{200, 160, 60, 255};
constexpr Color kTrack{70, 78, 98, 255};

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
            [](const DeepSettings& s) { return s.params.rivers_m3s > 0.0 ? std::log10(s.params.rivers_m3s) : kOff; },
            [](DeepSettings& s, double v) { s.params.rivers_m3s = v <= kOff ? -1.0 : std::pow(10.0, v); },
            [](double v) { return v <= kOff ? std::string("none") : text("%.0f m3/s", std::pow(10.0, v)); }};
}

}  // namespace

double DeepSlider::snap(double v) const {
    v = std::clamp(v, min, max);
    return step > 0.0 ? std::clamp(min + std::round((v - min) / step) * step, min, max) : v;
}

std::vector<DeepPanelSection> deep_panel_sections() {
    using T = DeepTarget;
    return {
        {"TIME", "", {time_slider()}},
        {"DETAIL", "with Apply",
         {on("cells", 1.0, 32.0, 0.5, T::Regenerate, [](auto& s) -> auto& { return s.params.pixels; },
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
                 [](auto& s) -> auto& { return s.params.view.sky_scale_m; }, "%.0f m")}},
        {"TERRAIN", "with Apply: the ground is made again",
         {on("relief's detail", 0.0, 2'000.0, 10.0, T::Regenerate,
             [](auto& s) -> auto& { return s.params.detail_amplitude_m; }, "%.0f m"),
          on_log("its longest wave", 1'000.0, 1e6, 0.05, T::Regenerate,
                 [](auto& s) -> auto& { return s.params.detail_wavelength_m; }, "%.0f m"),
          on("caves", 0.0, 500.0, 10.0, T::Regenerate,
             [](auto& s) -> auto& { return s.params.caves.depth_m; }, "%.0f m deep"),
          rivers_slider()}},
    };
}

DeepPanel::DeepPanel(DeepSettings settings)
    : settings_(std::move(settings)), applied_(settings_), sections_(deep_panel_sections()) {}

bool DeepPanel::pending() const {
    for (const DeepPanelSection& section : sections_) {
        for (const DeepSlider& sl : section.sliders) {
            if (sl.target == DeepTarget::Regenerate && sl.get(settings_) != sl.get(applied_)) return true;
        }
    }
    return false;
}

void DeepPanel::mark_applied() { applied_ = settings_; }

void DeepPanel::set_open(bool open) noexcept {
    open_ = open;
    if (!open_) active_ = nullptr;
}

Rectangle DeepPanel::icon_rect(int screen_width) {
    return {static_cast<float>(screen_width - kMargin - kIconSize), static_cast<float>(kMargin),
            static_cast<float>(kIconSize), static_cast<float>(kIconSize)};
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

float DeepPanel::row_y(std::size_t row) const { return static_cast<float>(kTop + 8 + static_cast<int>(row) * kLineHeight); }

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
            return Rectangle{x + kSliderX0, row_y(r), kSliderX1 - kSliderX0, static_cast<float>(kLineHeight)};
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
    const bool on_panel = open_ && CheckCollisionPointRec(at, panel_rect(screen_width));
    const auto apply = [&](const DeepSlider& sl, double v) {
        sl.set(settings_, v);
        if (sl.live()) input.changed.push_back(sl.target);
    };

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
                const Rectangle row{x, row_y(r), static_cast<float>(kWidth), static_cast<float>(kLineHeight)};
                if (all[r].slider == nullptr || !CheckCollisionPointRec(at, row)) continue;
                if (at.x >= x + kSliderX0 - 10.0f && at.x <= x + kSliderX1 + 10.0f) {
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
            const Rectangle row{x, row_y(r), static_cast<float>(kWidth), static_cast<float>(kLineHeight)};
            if (all[r].slider == nullptr || !CheckCollisionPointRec(at, row)) continue;
            const DeepSlider& sl = *all[r].slider;
            const double from = sl.get(settings_);
            const double v = sl.snap(from + (mouse.wheel > 0.0f ? sl.step : -sl.step));
            if (v != from) apply(sl, v);
        }
    }
    input.captures = captured_ || on_icon || on_panel;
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
        const Rectangle rect{panel.x, y, panel.width, static_cast<float>(kLineHeight)};
        const bool hot = active || (active_ == nullptr && CheckCollisionPointRec(mouse, rect));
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

}  // namespace sphorex::viewer
