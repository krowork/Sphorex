// Sphorex Viewer — the colours that a theme (theme.hpp) gives to what the cells
// hold (terrain::DeepMaterial), for the renderer and for the palette that chooses among them.
#pragma once

#include "scene/extension.hpp"
#include "scene/theme.hpp"

#include <sphorex/terrain.hpp>

#include <raylib.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace sphorex::viewer {

/// How many of the library's materials (terrain::DeepMaterial) the shader has
/// room for, by their number.
inline constexpr std::size_t kLibraryColors = 48;
static_assert(terrain::kDeepMaterialCount <= kLibraryColors);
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
[[nodiscard]] inline Vector3 to_vector(const std::array<float, 3>& color) { return {color[0], color[1], color[2]}; }
[[nodiscard]] inline std::array<Vector3, kShaderColors> shader_colors(const Theme& theme) {
    std::array<Vector3, kShaderColors> out;
    out.fill(kPlainColor);
    for (std::size_t m = 0; m < theme.materials.size(); ++m) {
        const std::size_t own = m - std::min(m, terrain::kDeepMaterialCount);
        if (own >= kMostOwnLooks) break;
        out[m < terrain::kDeepMaterialCount ? m : kLibraryColors + own] = to_vector(theme.materials[m].color);
    }
    return out;
}

}  // namespace sphorex::viewer
