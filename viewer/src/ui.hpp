// Sphorex Viewer — what the panels share: their font size, colours and frame.
#pragma once

#include <raylib.h>

#include <string>

namespace sphorex::viewer {

inline constexpr int kFontSize = 18;
inline constexpr int kLineHeight = 21;
inline constexpr Color kPanel = {12, 14, 20, 200};
inline constexpr Color kText = {225, 230, 240, 255};
inline constexpr Color kDim = {150, 158, 175, 255};
inline constexpr Color kAccent = {255, 205, 70, 255};
inline constexpr int kMargin = 10;  ///< between the panels and the window's edges
inline constexpr int kPillWidth = 34;  ///< of a switch
inline constexpr int kPillHeight = 16;

/// The background of a panel.
inline void draw_panel_box(int x, int y, int w, int h) {
    DrawRectangle(x, y, w, h, kPanel);
    DrawRectangleLines(x, y, w, h, {70, 78, 98, 255});
}

/// A box `w` wide at (x, y) telling how far a long computation has gone: a
/// title, the stage under way and a bar, filled to `fraction` (0 to 1).
/// Returns its height.
inline int draw_progress_box(const std::string& title, const std::string& stage, double fraction, int x, int y,
                             int w) {
    constexpr int kPad = 12;
    constexpr int kBar = 10;
    const int h = 2 * kPad + 2 * kLineHeight + kBar;
    draw_panel_box(x, y, w, h);
    const int percent = static_cast<int>(100.0 * fraction);
    DrawText(title.c_str(), x + kPad, y + kPad, kFontSize, kAccent);
    const std::string amount = std::to_string(percent) + "%";
    DrawText(amount.c_str(), x + w - kPad - MeasureText(amount.c_str(), kFontSize), y + kPad, kFontSize, kText);
    DrawText(stage.c_str(), x + kPad, y + kPad + kLineHeight, kFontSize, kDim);
    const float bar_y = static_cast<float>(y + kPad + 2 * kLineHeight);
    const float bar_w = static_cast<float>(w - 2 * kPad);
    DrawRectangleRounded({static_cast<float>(x + kPad), bar_y, bar_w, kBar}, 1.0f, 6, {70, 78, 98, 255});
    const float filled = bar_w * static_cast<float>(fraction < 0.0 ? 0.0 : fraction > 1.0 ? 1.0 : fraction);
    if (filled >= 1.0f) DrawRectangleRounded({static_cast<float>(x + kPad), bar_y, filled, kBar}, 1.0f, 6, kAccent);
    return h;
}

/// A line of text; moves y to the next one.
inline void draw_text_line(const std::string& s, int x, int& y, Color c = kText) {
    DrawText(s.c_str(), x, y, kFontSize, c);
    y += kLineHeight;
}

}  // namespace sphorex::viewer
