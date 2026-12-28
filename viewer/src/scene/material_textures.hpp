// Sphorex Viewer — the textures of what the cells hold (terrain::DeepMaterial),
// made from noise, or from a theme's pictures. Each multiplies its material's
// colour (theme.hpp) and is 1 on average, so that seen from far, or by its
// smallest mipmap, a material keeps its colour. Free of any windowing
// dependency.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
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
    Strata,   ///< layers, as of sandstone
    Waves     ///< of water: light crests that cross
};

/// The texels of a texture, or of several one after another: rows of
/// kTextureSize, of 4 bytes each (red, green, blue and how solid it is: under
/// half, a hole between leaves).
using Texels = std::vector<std::uint8_t>;
inline constexpr std::size_t kTextureBytes = std::size_t{4} * kTextureSize * kTextureSize;

/// What a material's texture is made from: a pattern or, if there is one, a
/// picture of kTextureBytes.
struct TextureSource {
    Pattern pattern = Pattern::Smooth;
    std::shared_ptr<const Texels> picture;
    /// Of leaves (terrain::is_foliage()): Foliage and Blades have holes
    /// between them. The other patterns and the pictures have none.
    bool foliage = false;

    friend bool operator==(const TextureSource&, const TextureSource&) = default;
};

/// The textures of the materials (Theme::textures()), one after another, and
/// a smooth one at the end, for those of one's own without a look. Those of
/// the patterns repeat without a seam, and so do the pictures that are made
/// to. A picture's are its colours over their mean, twice it at most. Those
/// with holes are solid on average, so that their smaller mipmaps close them.
/// The same on each call.
[[nodiscard]] Texels make_material_textures(std::span<const TextureSource> sources);

/// Metres across the texture of the water at each of its sizes (deep.frag's
/// kWavesM).
inline constexpr std::array<double, 3> kWavesM{4.0, 32.0, 256.0};
/// The period of each size in the rivers (s; deep.frag's kRiverS).
inline constexpr std::array<double, 3> kRiverS{3.0, 6.0, 12.0};
/// How far each has drifted after so many seconds, along the texture and
/// across it, in textures: within [0, 1), as they repeat. Each goes its own
/// way at its own speed, the larger faster, so that the crests change as they
/// cross.
struct WaveDrift {
    std::array<double, 3> along{}, across{};
    /// How far each is in its period in the rivers, in [0, 1): there they run
    /// with the water (deep.frag's river_waves()).
    std::array<double, 3> phase{};
};
[[nodiscard]] WaveDrift wave_drift(double seconds);

}  // namespace sphorex::viewer
