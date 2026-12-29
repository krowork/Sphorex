// The lines of text over the deep planet's picture: the frame's numbers,
// the date, the climate and the cell under the feet, and the weather.
#pragma once

#include "render/deep_renderer.hpp"
#include "scene/blast_looks.hpp"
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

/// A cross in the middle of the window, where the left button acts.
void draw_aim();

/// Lines of the scene over the picture, edged in black to show on any
/// ground, fading with their depth (faded_by_depth()).
void draw_outline(const DeepCamera& camera, std::span<const Segment> lines, Color color);
/// Draws the puffs of the explosions, over the picture; `day` (0 … 1) lights
/// those that do not shine.
void draw_puffs(const DeepCamera& camera, std::span<const BlastLooks::Puff> puffs, double day);

}  // namespace sphorex::viewer
