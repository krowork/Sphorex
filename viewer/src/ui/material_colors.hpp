// Sphorex Viewer — the colours that a theme (theme.hpp) gives to what the cells
// hold (terrain::DeepMaterial), for the renderer and for the palette that chooses among them.
#pragma once

#include "scene/cell_tones.hpp"
#include "scene/extension.hpp"
#include "scene/theme.hpp"

#include <sphorex/terrain.hpp>

#include <raylib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace sphorex::viewer {

/// How many of the library's materials (terrain::DeepMaterial) the shader has
/// room for, by their number.
inline constexpr std::size_t kLibraryColors = 88;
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
/// The colours of all the year.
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
/// Those of the seasons, in the same places, a row for each (deep.frag's
/// seasonColors): that of all the year where a material has none.
[[nodiscard]] inline std::vector<Vector3> season_colors(const Theme& theme) {
    std::vector<Vector3> out;
    for (std::size_t season = 0; season < kSeasonNames.size(); ++season) {
        Theme then = theme;
        for (ThemeMaterial& material : then.materials) {
            if (material.seasons[season]) material.color = *material.seasons[season];
        }
        const auto colors = shader_colors(then);
        out.insert(out.end(), colors.begin(), colors.end());
    }
    return out;
}
/// The tones of their cells, in the same places: a row for each of
/// MaterialTones::tints, and one of its patches (deep.frag's materialTones).
[[nodiscard]] inline std::vector<Vector3> tone_colors(const Theme& theme) {
    std::vector<Vector3> out((kToneRows + 1) * kShaderColors, Vector3{1.0f, 1.0f, 1.0f});
    std::fill_n(out.end() - static_cast<std::ptrdiff_t>(kShaderColors), kShaderColors, Vector3{0.0f, 0.0f, 0.0f});
    for (std::size_t m = 0; m < theme.materials.size(); ++m) {
        const std::size_t own = m - std::min(m, terrain::kDeepMaterialCount);
        if (own >= kMostOwnLooks) break;
        const std::size_t at = m < terrain::kDeepMaterialCount ? m : kLibraryColors + own;
        const MaterialTones tones = material_tones(theme, m);
        for (std::size_t row = 0; row < kToneRows; ++row) out[row * kShaderColors + at] = to_vector(tones.tints[row]);
        out[kToneRows * kShaderColors + at] = to_vector(tones.patch);
    }
    return out;
}

}  // namespace sphorex::viewer
