// Sphorex Viewer — what is drawn over and around the cells: the star, the poles
// and the boxes of text other than the status panel (panel.hpp).
#pragma once

#include "scene.hpp"

#include <raylib.h>

#include <string>
#include <vector>

namespace sphorex::viewer {

inline constexpr Color kHover = {255, 255, 255, 255};
inline constexpr Color kSelected = {255, 205, 40, 255};

/// The moon's orbit (points round it, km, as star::Moon::orbit_km()), dashed,
/// `km` scene units to the kilometre; `opacity` from 0 to 1.
void draw_moon_orbit(const std::vector<Vec3>& orbit_km, double km, double opacity = 1.0);
/// A ring around the moon (centre and radius in the scene) and the lines of
/// `text` under it, unless the planet (at the origin) hides it or it is behind the camera.
void draw_moon_label(const Vec3& centre, double radius, double planet_radius, const Camera3D& cam,
                     const std::string& text);
/// The star's daily path (a dashed circle of constant declination) and, if
/// `show_star`, the star itself, towards `dir` (a unit vector), and the
/// subsolar point on the surface. In 3D mode. The star is far beyond all
/// else, so they are drawn around the camera's `eye`, `distance` away (past
/// the moon, within the far plane), with the star's true angular radius
/// (`angle`, radians) and a faint glow around it. They write no depth: what
/// is drawn later, the moon too, hides them. `subsolar`: opacity of the
/// subsolar point on the planet of this radius, from 0 = none to 1.
void draw_star(const Vec3& dir, const Vec3& eye, double distance, double angle, bool show_star,
               double planet_radius, double subsolar = 1.0);

/// The spin axis out of the north and south poles, in 3D mode, and then
/// their names (N, S), in 2D mode, unless the planet hides them.
void draw_poles_3d(const ViewSettings& settings);
void draw_pole_labels(const ViewSettings& settings, const Camera3D& cam);

/// The description of a cell, hovered or selected, at the top right. `ok`:
/// the core agrees that the cell is there (verify_pick()).
void draw_cell_panel(const Scene& scene, const SceneCell& cell, bool is_selected, bool ok);

/// Key of the rain colours, at the bottom right, in the units of the mode;
/// nothing in the other colour modes. `bottom`: the height it stands on.
void draw_rain_legend(const Scene& scene, int bottom);

/// A line of help that stays, centred at the bottom of the window.
void draw_hint(const char* text);
/// The date and the clock, centred over the height `bottom`.
void draw_calendar(const std::string& text, int bottom);

/// How far a long task has gone: its name, its stage and a bar `fraction`
/// full (from 0 to 1), in a box centred on the window's width, its top at `y`.
void draw_progress(const char* task, const char* stage, double fraction, int y);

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
