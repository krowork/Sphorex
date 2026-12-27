// Sphorex Viewer — the textures of what the cells hold (terrain::DeepMaterial),
// made from noise: no files. Each multiplies its material's colour
// (material_colors.hpp) and is 1 on average, so that seen from far, or by its
// smallest mipmap, a material keeps its colour. Free of any windowing
// dependency.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sphorex::viewer {

/// Texels across each, a power of 2.
inline constexpr int kTextureSize = 256;
/// What a texel's byte is divided by to give what it multiplies by: 0 to 2.
inline constexpr double kTextureOne = 127.5;

/// What a texture is like.
enum class Pattern : std::uint8_t {
    Rough,    ///< rock, cracked
    Grains,   ///< soil, with small stones
    Ripples,  ///< of sand
    Blades,   ///< grass and needles
    Litter,   ///< fallen leaves
    Smooth,   ///< all but plain, as snow
    Cracks,   ///< plates, as of ice
    Fibres,   ///< bark, upright
    Foliage,  ///< leaves
    Strata    ///< layers, as of sandstone
};

/// The textures of all the materials (terrain::kDeepMaterialCount), one after
/// another by their number: kTextureSize² texels of 4 bytes (red, green, blue
/// and 255) each. Then those of the patterns of `own`, for the materials of
/// one's own that have a look (extension.hpp), and a smooth one, for the rest
/// of them. Each repeats without a seam. The same on each call.
[[nodiscard]] std::vector<std::uint8_t> make_material_textures(std::span<const Pattern> own = {});

}  // namespace sphorex::viewer
