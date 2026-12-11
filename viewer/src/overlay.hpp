// Sphorex Viewer — what is drawn over and around the cells: the star, the axes
// and the boxes of text other than the status panel (panel.hpp).
#pragma once

#include "scene.hpp"

#include <raylib.h>

#include <string>

namespace sphorex::viewer {

inline constexpr Color kHover = {255, 255, 255, 255};
inline constexpr Color kSelected = {255, 205, 40, 255};

/// The star's path over the current day in the planet's sky (a circle of
/// constant declination) and, if `show_star`, the star itself, towards `dir`
/// (a unit vector), and the subsolar point on the surface. In 3D mode.
/// `center`: what they are drawn around, the planet's or, on the surface, the
/// viewer's place, as the star is too far away for it to matter. `subsolar`:
/// opacity of the subsolar point, from 0 = none to 1.
void draw_star(const Vec3& dir, double planet_radius, bool show_star, const Vec3& center = {}, double subsolar = 1.0);

/// The axes, in 3D mode, and then their names, in 2D mode.
void draw_axes_3d(const ViewSettings& settings);
void draw_axis_labels(const ViewSettings& settings, const Camera3D& cam);

/// The description of a cell, hovered or selected, at the top right. `ok`:
/// the core agrees that the cell is there (verify_pick()).
void draw_cell_panel(const Scene& scene, const SceneCell& cell, bool is_selected, bool ok);

/// Key of the rain colours, at the bottom right, in the units of the mode;
/// nothing in the other colour modes. `bottom`: the height it stands on.
void draw_rain_legend(const Scene& scene, int bottom);

/// A line of help that stays, centred at the bottom of the window.
void draw_hint(const char* text);

/// A message centred just over the height `bottom`, for a moment.
class Notice {
public:
    void show(std::string text);
    void draw(int bottom) const;

private:
    std::string text_;
    double time_ = -10.0;  ///< when it was shown
};

}  // namespace sphorex::viewer
