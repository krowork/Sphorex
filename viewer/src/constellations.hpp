// Sphorex Viewer — the best-known constellations, their figures and their
// names, over the far stars (renderer.hpp, load_stars()) where they are.
#pragma once

#include <sphorex/types.hpp>

#include <raylib.h>

#include <array>

namespace sphorex::viewer {

/// Draws the lines of their figures, in 3D mode, around the camera's `eye`,
/// `distance` away (past all else, within the far plane). They write no depth:
/// what is drawn before them hides them, the planet and the ground, and what
/// is drawn later, the moon. `axes_among_stars` and `opacity` as for the names.
void draw_constellation_lines(const std::array<Vec3, 3>& axes_among_stars, const Vec3& eye, double distance,
                              double opacity);

/// Writes the names of the constellations that are in the window, in 2D
/// mode. `axes_among_stars`: the scene's axes among the stars, as
/// Lighting::axes_among_stars. Names behind the planet (at the origin, this
/// radius) are left out, so from the surface are those under the horizon.
/// `opacity`: from 0 = none to 1, as much as the stars show.
void draw_constellation_names(const std::array<Vec3, 3>& axes_among_stars, double planet_radius,
                              const Camera3D& cam, double opacity);

}  // namespace sphorex::viewer
