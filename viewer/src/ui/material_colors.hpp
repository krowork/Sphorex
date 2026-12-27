// Sphorex Viewer — the colours of what the cells hold (terrain::DeepMaterial),
// for the renderer and for the palette that chooses among them.
#pragma once

#include "scene/extension.hpp"

#include <sphorex/terrain.hpp>

#include <raylib.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace sphorex::viewer {

inline constexpr Vector3 kWaterColor{0.03f, 0.17f, 0.24f};
/// The colours of the library's materials (terrain::DeepMaterial), by their
/// number.
inline constexpr std::size_t kLibraryColors = 48;
static_assert(terrain::kDeepMaterialCount <= kLibraryColors);
inline constexpr std::array<Vector3, kLibraryColors> kMaterialColors{{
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
/// Of the materials of one's own that have no look.
inline constexpr Vector3 kPlainColor{0.60f, 0.60f, 0.62f};

/// Where the shader has a material's colour (deep.frag's materialColors): the
/// library's by their number, then one's own, and at the end the one of all
/// those past kMostOwnLooks.
inline constexpr std::size_t kShaderColors = kLibraryColors + kMostOwnLooks + 1;
[[nodiscard]] constexpr std::size_t color_index(terrain::DeepMaterial material) noexcept {
    const auto m = static_cast<std::size_t>(material);
    return terrain::is_own_material(material)
               ? kLibraryColors + std::min(m - terrain::kFirstOwnMaterial, kMostOwnLooks)
               : std::min(m, kLibraryColors - 1);
}
[[nodiscard]] inline std::array<Vector3, kShaderColors> shader_colors(const OwnLooks& own) {
    std::array<Vector3, kShaderColors> out;
    out.fill(kPlainColor);
    std::ranges::copy(kMaterialColors, out.begin());
    for (std::size_t n = 0; n < std::min(own.size(), kMostOwnLooks); ++n) {
        out[kLibraryColors + n] = {own[n].color[0], own[n].color[1], own[n].color[2]};
    }
    return out;
}

}  // namespace sphorex::viewer
