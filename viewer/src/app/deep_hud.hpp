// The lines of text over the deep planet's picture: the frame's numbers,
// the date, the climate and the cell under the feet, and the weather.
#pragma once

#include "render/deep_renderer.hpp"
#include "scene/cell_outline.hpp"
#include "scene/deep_clouds.hpp"
#include "scene/deep_controls.hpp"
#include "scene/deep_world.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/star.hpp>

#include <raylib.h>

#include <span>
#include <string>
#include <vector>

namespace sphorex::viewer {

/// The text over the picture, in lines from the top: the frame's numbers,
/// the date, the climate and the cell under the feet, the weather.
std::vector<std::string> hud_lines(DeepWorld& world, const DeepRenderer& renderer, const DeepCamera& camera,
                                   const DeepWalker& walker, const DeepOrbit* orbit, const DeepIso* iso,
                                   const procgen::DeepClimate& climate, const star::StarSystem& star, double t_days,
                                   const DeepClouds* sky);

/// The lines of hud_lines() at the bottom left. Returns how high they reach
/// over the window's bottom (px).
int draw_hud(const std::vector<std::string>& lines);

/// Lines of the scene over the picture, edged in black to show on any
/// ground, fading with their depth (faded_by_depth()).
void draw_outline(const DeepCamera& camera, std::span<const Segment> lines, Color color);
/// Faces of the scene over the picture (faces_seen()), filled so that what is
/// behind them shows through.
void draw_faces(const DeepCamera& camera, std::span<const std::vector<Vec3>> faces, Color color);
/// Lines of the grid of cells, thin, to go under an outline; they fade away
/// from `centre`.
void draw_grid(const DeepCamera& camera, std::span<const Segment> lines, const Vec3& centre);

}  // namespace sphorex::viewer
