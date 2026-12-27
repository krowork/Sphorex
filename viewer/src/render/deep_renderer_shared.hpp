// What the sources of the deep planet's renderer share: how far it draws and
// the texture slots of the shadows and the materials.
#pragma once

namespace sphorex::viewer::deep_render {

/// The far end of the logarithm of the depths (m; the shaders' logFar).
constexpr double kFar = 1e8;
/// The texture slots of the maps of the clouds' and the terrain's shadows,
/// for deep.frag.
constexpr int kShadowSlot = 4;
constexpr int kTerrainSlot = 5;
/// And that of the materials' textures.
constexpr int kMaterialSlot = 6;
/// Those of the seasons: their colours, and the waves of the temperature.
constexpr int kSeasonColorsSlot = 7;
constexpr int kSeasonWavesSlot = 8;

}  // namespace sphorex::viewer::deep_render
