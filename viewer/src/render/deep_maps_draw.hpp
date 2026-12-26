// Sphorex Viewer — drawing the maps of the climate (deep_maps.hpp) over the
// planet seen from orbit, and their legend.
#pragma once

#include "scene/deep_maps.hpp"

#include <string>

namespace sphorex::viewer {

/// Draws the map shown over the sphere of `sea_radius` (m) as the camera
/// sees it, over what is already drawn: its colours, fading out towards the
/// limb, and its tracers' trails. `opacity` (0 to 1) fades all of it.
void draw_climate_map(const ClimateMaps& maps, const DeepCamera& camera, double sea_radius, double opacity);

/// The legend of the map shown: what it shows, at what date (`date`), and
/// its colours' scale. At the bottom right of the window, or, `centred`,
/// in the middle of its bottom (under the planet, for pictures).
void draw_map_legend(const ClimateMaps& maps, const std::string& date, bool centred);

}  // namespace sphorex::viewer
