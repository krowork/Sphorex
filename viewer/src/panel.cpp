// The status panel: the mouse, the folding of its sections and its drawing.
#include "panel.hpp"

#include <algorithm>
#include <cstddef>
#include <string>

namespace sphorex::viewer {

namespace {

int panel_height(const PanelRows& contents) { return static_cast<int>(contents.rows.size()) * kLineHeight + 16; }

double track_value(const Slider& sl, float x) {
    const double t = static_cast<double>((x - sl.place.track_x0) / (sl.place.track_x1 - sl.place.track_x0));
    return sl.snap(sl.min + std::clamp(t, 0.0, 1.0) * (sl.max - sl.min));
}

}  // namespace

bool StatusPanel::section_open(Section id) const { return std::ranges::find(opened_, id) != opened_.end(); }

void StatusPanel::toggle_section(Section id) {
    if (section_open(id)) std::erase(opened_, id);
    else opened_.push_back(id);
}

void StatusPanel::fit(const PanelView& view, int screen_width, int screen_height) {
    const int bottom = screen_height - kMargin - bar_height(view) - kMargin;
    contents_ = build_panel_rows(view, opened_);
    while (opened_.size() > 1 && kPanelY + panel_height(contents_) > bottom) {
        opened_.erase(opened_.begin());
        contents_ = build_panel_rows(view, opened_);
    }
    add_control_bar(contents_, view, screen_width, screen_height);
}

PanelInput StatusPanel::handle(const PanelMouse& mouse) {
    PanelInput input;
    const std::vector<PanelRow>& rows = contents_.rows;
    const Vector2 at = mouse.position;
    const Rectangle panel_rect{static_cast<float>(kPanelX), static_cast<float>(kPanelY),
                               static_cast<float>(kPanelWidth), static_cast<float>(panel_height(contents_))};
    // The bar covers the panel where a section too tall for the window meets it.
    const bool on_bar = CheckCollisionPointRec(at, contents_.bar);
    const bool on_panel = on_bar || CheckCollisionPointRec(at, panel_rect);
    auto slider_at = [&](Vector2 point) -> const Slider* {
        const auto sl = std::ranges::find_if(contents_.sliders, [&](const Slider& s) {
            return s.place.on_bar == on_bar && CheckCollisionPointRec(point, s.place.rect);
        });
        return sl == contents_.sliders.end() ? nullptr : &*sl;
    };

    if (mouse.pressed && on_panel) {
        captured_ = true;
        for (const Switch& sw : contents_.switches) {
            if (sw.on_bar == on_bar && CheckCollisionPointRec(at, sw.rect)) {
                input.flip = {sw.id, sw.arg};
                return input;
            }
        }
        for (std::size_t r = 0; r < rows.size(); ++r) {
            if (!on_bar && rows[r].section >= 0 && CheckCollisionPointRec(at, panel_row_rect(r))) {
                toggle_section(static_cast<Section>(rows[r].section));
                return input;
            }
        }
        const Slider* sl = slider_at(at);
        if (sl && at.x >= sl->place.track_x0 - 10.0f && at.x <= sl->place.track_x1 + 10.0f) {
            active_slider_ = sl->label;
            drag_value_ = sl->value;
            drag_applied_ = drag_value_;
        }
    }
    if (active_slider_) {
        const auto sl = std::ranges::find(contents_.sliders, *active_slider_, &Slider::label);
        if (sl == contents_.sliders.end()) {
            active_slider_.reset();
        } else if (mouse.down) {
            drag_value_ = track_value(*sl, at.x);
            if (sl->live && drag_value_ != drag_applied_) {
                drag_applied_ = drag_value_;
                input.slides.push_back({*sl, drag_value_});
            }
        } else {
            if (drag_value_ != drag_applied_) input.slides.push_back({*sl, drag_value_});
            active_slider_.reset();
        }
    }
    if (!mouse.down && !mouse.pressed) captured_ = false;

    // Mouse wheel over a slider: one step.
    if (mouse.wheel != 0.0f && !active_slider_) {
        if (const Slider* sl = slider_at(at)) {
            const double v = sl->snap(sl->value + (mouse.wheel > 0.0f ? sl->step : -sl->step));
            if (v != sl->value) input.slides.push_back({*sl, v});
            input.used_wheel = true;
            return input;
        }
    }
    input.used_wheel = on_panel && mouse.wheel != 0.0f;
    return input;
}

void StatusPanel::draw(Vector2 mouse) const {
    draw_panel_box(kPanelX, kPanelY, kPanelWidth, panel_height(contents_));
    for (const Switch& sw : contents_.switches) {
        if (!sw.on_bar) draw_switch(sw, mouse);
    }
    for (std::size_t r = 0; r < contents_.rows.size(); ++r) {
        const PanelRow& row = contents_.rows[r];
        const Rectangle rect = panel_row_rect(r);
        if (row.section >= 0) {
            draw_header(row, rect, mouse);
        } else {
            DrawText(row.text.c_str(), kPanelX + 10, static_cast<int>(rect.y), kFontSize, row.color);
        }
    }
    for (const Slider& sl : contents_.sliders) {
        if (!sl.place.on_bar) draw_slider(sl, mouse);
    }
    const Rectangle& bar = contents_.bar;
    DrawRectangleRec(bar, {kPanel.r, kPanel.g, kPanel.b, 255});  // hides a panel too tall for the window
    draw_panel_box(static_cast<int>(bar.x), static_cast<int>(bar.y), static_cast<int>(bar.width),
                   static_cast<int>(bar.height));
    if (!contents_.calendar.empty()) {
        DrawText(contents_.calendar.c_str(), static_cast<int>(contents_.calendar_at.x),
                 static_cast<int>(contents_.calendar_at.y), kFontSize, kAccent);
    }
    for (const Switch& sw : contents_.switches) {
        if (sw.on_bar) draw_switch(sw, mouse);
    }
    for (const Slider& sl : contents_.sliders) {
        if (sl.place.on_bar) draw_slider(sl, mouse);
    }
}

void StatusPanel::draw_switch(const Switch& sw, Vector2 mouse) const {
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
        return;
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

void StatusPanel::draw_header(const PanelRow& row, const Rectangle& rect, Vector2 mouse) const {
    const int y = static_cast<int>(rect.y);
    // A triangle that points down when open, right when folded.
    const bool open = section_open(static_cast<Section>(row.section));
    const bool hot = !active_slider_ && CheckCollisionPointRec(mouse, rect) &&
                     std::none_of(contents_.switches.begin(), contents_.switches.end(), [&](const Switch& sw) {
                         return CheckCollisionPointRec(mouse, sw.rect);
                     });
    const Color c = hot ? kText : kAccent;
    const float cx = static_cast<float>(kPanelX + 16);
    const float cy = rect.y + rect.height * 0.5f - 2.0f;
    if (open) DrawTriangle({cx - 5.0f, cy - 3.0f}, {cx, cy + 4.0f}, {cx + 5.0f, cy - 3.0f}, c);
    else DrawTriangle({cx - 3.0f, cy - 5.0f}, {cx - 3.0f, cy + 5.0f}, {cx + 4.0f, cy}, c);
    DrawText(row.text.c_str(), kPanelX + 28, y, kFontSize, c);
}

void StatusPanel::draw_slider(const Slider& sl, Vector2 mouse) const {
    const Rectangle& rect = sl.place.rect;
    const float x0 = sl.place.track_x0;
    const float x1 = sl.place.track_x1;
    const int y = static_cast<int>(rect.y);
    const bool active = active_slider_ && *active_slider_ == sl.label;
    const bool hot = active || (!active_slider_ && CheckCollisionPointRec(mouse, rect));
    const double v = active ? drag_value_ : sl.value;
    const float t = sl.max > sl.min ? static_cast<float>((v - sl.min) / (sl.max - sl.min)) : 0.0f;
    const float cy = rect.y + rect.height * 0.5f - 1.0f;
    const float kx = x0 + t * (x1 - x0);
    DrawText(sl.label.c_str(), static_cast<int>(rect.x), y, kFontSize, hot ? kAccent : kText);
    DrawRectangleRounded({x0, cy - 3.0f, x1 - x0, 6.0f}, 1.0f, 6, {70, 78, 98, 255});
    DrawRectangleRounded({x0, cy - 3.0f, kx - x0, 6.0f}, 1.0f, 6,
                         sl.live ? Color{90, 160, 230, 255} : Color{200, 160, 60, 255});
    DrawCircleV({kx, cy}, hot ? 8.0f : 7.0f, hot ? kAccent : kText);
    std::string value = sl.format(v);
    if (active && !sl.live && v != sl.value) value += "  (release)";
    DrawText(value.c_str(), static_cast<int>(x1) + 14, y, kFontSize, active ? kAccent : kText);
}

}  // namespace sphorex::viewer
