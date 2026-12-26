// Sphorex Viewer — the colours of what the cells hold (terrain::DeepMaterial),
// for the renderer and for the palette that chooses among them.
#pragma once

#include <sphorex/terrain.hpp>

#include <raylib.h>

#include <array>

namespace sphorex::viewer {

inline constexpr Vector3 kWaterColor{0.03f, 0.17f, 0.24f};
/// The colours the shader has (materialColors), of terrain::DeepMaterial by
/// its number.
inline constexpr int kShaderColors = 48;
static_assert(terrain::kDeepMaterialCount <= kShaderColors);
inline constexpr std::array<Vector3, kShaderColors> kMaterialColors{{
    {0.00f, 0.00f, 0.00f},  // air
    kWaterColor,            // water
    {0.45f, 0.43f, 0.40f},  // rock
    {0.40f, 0.30f, 0.20f},  // soil
    {0.80f, 0.74f, 0.53f},  // sand
    {0.30f, 0.52f, 0.18f},  // grass
    {0.62f, 0.58f, 0.30f},  // dry grass
    {0.17f, 0.37f, 0.12f},  // forest floor
    {0.10f, 0.33f, 0.10f},  // jungle floor
    {0.17f, 0.30f, 0.20f},  // taiga floor
    {0.46f, 0.47f, 0.34f},  // tundra
    {0.93f, 0.94f, 0.97f},  // snow
    {0.72f, 0.84f, 0.93f},  // ice
    {0.38f, 0.36f, 0.30f},  // silt
    {0.34f, 0.25f, 0.17f},  // bark
    {0.74f, 0.71f, 0.63f},  // pale bark
    {0.21f, 0.39f, 0.11f},  // leaves
    {0.09f, 0.40f, 0.12f},  // jungle leaves
    {0.45f, 0.49f, 0.19f},  // dry leaves
    {0.10f, 0.27f, 0.18f},  // needles
    {0.33f, 0.42f, 0.20f},  // shrub
    {0.27f, 0.47f, 0.25f},  // cactus
    {0.36f, 0.45f, 0.16f},  // moss
    {0.74f, 0.44f, 0.27f},  // sandstone
    {0.62f, 0.36f, 0.21f},  // clay
    {0.05f, 0.29f, 0.14f},  // giant tree leaves
    {0.29f, 0.50f, 0.11f},  // palm leaves
    {0.42f, 0.57f, 0.17f},  // birch leaves
    {0.32f, 0.45f, 0.27f},  // baobab leaves
    {0.20f, 0.46f, 0.21f},  // bush leaves
    {0.16f, 0.33f, 0.07f},  // banyan leaves
    {0.80f, 0.43f, 0.56f},  // blossom
    {0.43f, 0.55f, 0.36f},  // cecropia leaves
    {0.16f, 0.52f, 0.17f},  // fern fronds
    {0.12f, 0.33f, 0.13f},  // beech leaves
    {0.31f, 0.51f, 0.22f},  // poplar leaves
    {0.18f, 0.35f, 0.20f},  // pine needles
    {0.37f, 0.50f, 0.20f},  // larch needles
    {0.46f, 0.51f, 0.37f},  // olive leaves
    {0.51f, 0.61f, 0.27f},  // willow leaves
    {0.23f, 0.43f, 0.09f},  // mangrove leaves
    {0.13f, 0.31f, 0.12f},  // mountain pine needles
}};

}  // namespace sphorex::viewer
