// What the sources of the deep planet's renderer share: how far it draws, the
// looks of the clouds and the texture slots of the shadows.
#pragma once

#include <raylib.h>

#include <array>

namespace sphorex::viewer::deep_render {

/// The far end of the logarithm of the depths (m; the shaders' logFar).
constexpr double kFar = 1e8;
/// What the clouds look like (deep.frag's skyLook), by their contents less
/// 32: of each genus (clouds::CloudGenus), then rain and snow (whose streaks
/// fall around the eye): colour and opacity.
constexpr int kSkyLooks = 18;
constexpr std::array<Vector4, kSkyLooks> kSkyLook{{
    {1.00f, 1.00f, 1.00f, 0.00f},  // (no genus)
    {0.98f, 0.98f, 1.00f, 0.35f},  // cirrus
    {0.97f, 0.98f, 1.00f, 0.40f},  // cirrocumulus
    {0.96f, 0.96f, 0.99f, 0.30f},  // cirrostratus
    {0.95f, 0.96f, 0.98f, 0.80f},  // altocumulus
    {0.81f, 0.83f, 0.88f, 0.75f},  // altostratus
    {0.63f, 0.65f, 0.70f, 0.95f},  // nimbostratus
    {0.87f, 0.88f, 0.91f, 0.88f},  // stratocumulus
    {0.78f, 0.79f, 0.82f, 0.88f},  // stratus
    {0.99f, 0.99f, 0.99f, 0.92f},  // cumulus
    {0.55f, 0.57f, 0.62f, 0.95f},  // cumulonimbus
    {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f},
    {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f},
    {0.70f, 0.75f, 0.83f, 0.12f},  // rain
    {0.93f, 0.95f, 0.97f, 0.25f},  // snow
}};
/// The texture slots of the maps of the clouds' and the terrain's shadows,
/// for deep.frag.
constexpr int kShadowSlot = 4;
constexpr int kTerrainSlot = 5;
/// And that of the materials' textures.
constexpr int kMaterialSlot = 6;

}  // namespace sphorex::viewer::deep_render
