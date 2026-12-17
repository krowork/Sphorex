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

/// A line of text; moves y to the next one.
inline void draw_text_line(const std::string& s, int x, int& y, Color c = kText) {
    DrawText(s.c_str(), x, y, kFontSize, c);
    y += kLineHeight;
}

}  // namespace sphorex::viewer
