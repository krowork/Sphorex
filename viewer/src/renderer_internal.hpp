// Sphorex Viewer — helpers shared by the sources of SceneRenderer and its
// passes (not part of renderer.hpp): the slots and sizes of the textures, the
// looks the shaders are built with, the culling by blocks and the matrices.
#pragma once

#include "atmosphere.hpp"
#include "renderer.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::viewer::rendering {

/// A normal as PreparedScene::FaceVertex takes it: 10 bits per coordinate.
inline std::uint32_t pack_normal(const float* n) {
    std::uint32_t packed = 0;
    for (int k = 0; k < 3; ++k) {
        const auto x = static_cast<std::int32_t>(std::lround(std::clamp(n[k], -1.0f, 1.0f) * 511.0f));
        packed |= (static_cast<std::uint32_t>(x) & 0x3FFu) << (10 * k);
    }
    return packed;
}

/// Where the shader of the faces looks for the shadows: the colours are in the first.
inline constexpr int kShadowSlot = 1;
inline constexpr int kCloudShadowSlot = 2;
inline constexpr int kStarSlot = 3;

/// The streaks of the rain and the snow on its walls: a tile of their
/// texture is this many cells high (of the lowest one), and half as wide.
inline constexpr double kStreakTileShells = 2.0;
/// Frames per second of their animation (those of the GIFs).
inline constexpr double kStreakFps = 25.0;
/// Those of tiles that look lower than this (rad) are not drawn.
inline constexpr double kStreakLeastSize = 0.004;
/// The look of the clouds' cells, so that they read as clouds and not as
/// prisms: a wall is as thick as this much of a top or a bottom (seen from
/// orbit, the walls at the limb would otherwise stand as slabs) ...
inline constexpr double kCloudWallShare = 0.4;
/// ... and, at its upper edge, this much of what it is at its lower one: the
/// cloud thins upwards instead of ending in a cut.
inline constexpr double kCloudWallTopShare = 0.3;
/// How far the light of the faces goes from their own normal (0) to the
/// vertical (1): the cloud scatters it, and a box would show its edges.
inline constexpr double kCloudRadialLight = 0.8;
/// The star on the clouds (clouds.vert, sun_sheen()): how much brighter it
/// makes the tops turned straight to it, and the thin edges seen right
/// towards it, which scatter its light forwards with this asymmetry
/// (Henyey-Greenstein g, 0 = alike every way).
inline constexpr double kCloudSunSheen = 0.6;
inline constexpr double kCloudSilverLining = 1.2;
inline constexpr double kCloudForwardG = 0.6;
/// Over how much opacity, around the one from which they hide what is behind
/// them, the clouds' faces go from hiding none of it to all: a face that grows
/// or fades as the clouds move hides it little by little, not all at once.
inline constexpr double kCloudHidingRamp = 0.3;
/// The most cells that the refined patches may add (refine.hpp).
inline constexpr std::size_t kRefinedCells = std::size_t{1} << 18;
/// The least of the air's extinctions of each colour over the mean
/// (AIR_COLORS in light.glsl): the red, which it dims least.
inline constexpr double kLeastAirColor = 0.75;
/// The star mirrored by open water (faces.frag, glint()): a sharp glint of
/// this strength and exponent, in a broad sheen.
inline constexpr double kWaterGlint = 1.2;
inline constexpr double kWaterGlintPower = 600.0;
inline constexpr double kWaterSheen = 0.12;
inline constexpr double kWaterSheenPower = 40.0;
/// Share of the light from behind that open water takes along a way as
/// long as a cell is deep: more cells, or a way more aslant, take more (as
/// (1 - it)^cells), up to kWaterMostOpacity, so that even the deep sea lets
/// its floor be seen a little when looked at from right over it.
inline constexpr double kWaterShellOpacity = 0.45;
inline constexpr double kWaterMostOpacity = 0.97;
/// Colour of the water around an eye under it, lit as the eye (faces.frag).
inline constexpr std::array<double, 3> kUnderwaterColor{0.06, 0.24, 0.32};
inline constexpr int kRainSlot = 4;
inline constexpr int kSnowSlot = 5;

/// Cells per row of the texture of their colours, and columns per row of the
/// texture of their corners: within the size every GPU allows.
inline constexpr int kCellsPerRow = 2048;
inline constexpr int kColumnsPerRow = 1024;
static_assert(kMaxVisibleCells < (1u << 24));  // an index is exact as a float

/// Rows of a texture of so many texels, so many to the row.
inline int rows(std::size_t count, int per_row) {
    const auto width = static_cast<std::size_t>(per_row);
    return std::max(1, static_cast<int>((count + width - 1) / width));
}

/// From the scene to the clip space of the camera being drawn.
inline Matrix world_to_clip() { return MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()); }

/// From a matrix by columns, as raylib names its elements.
inline Matrix to_matrix(const std::array<float, 16>& m) {
    return {m[0], m[4], m[8], m[12], m[1], m[5], m[9], m[13], m[2], m[6], m[10], m[14], m[3], m[7], m[11], m[15]};
}

/// Makes a texture the one that the shaders' only sampler reads.
inline void use_texture(unsigned int texture) {
    rlActiveTextureSlot(0);  // where a sampler that is not set looks
    rlEnableTexture(texture);
}

/// Calls draw(first, count) for the ranges of the blocks in sight, joining
/// those that follow each other.
template <class Blocks, class GetRange, class Draw>
void draw_in_sight(const Blocks& blocks, const std::vector<bool>& in_sight, GetRange&& range, Draw&& draw) {
    int first = 0, count = 0;
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (!in_sight[i]) continue;
        const auto [block_first, block_count] = range(blocks[i]);
        if (count > 0 && block_first != first + count) {
            draw(first, count);
            count = 0;
        }
        if (count == 0) first = block_first;
        count += block_count;
    }
    if (count > 0) draw(first, count);
}

template <class Blocks>
std::vector<bool> blocks_in_sight(const Blocks& blocks, const View& view) {
    std::vector<bool> in_sight(blocks.size());
    for (std::size_t i = 0; i < blocks.size(); ++i) in_sight[i] = view.sees(blocks[i].patch);
    return in_sight;
}

template <class Blocks>
std::vector<bool> blocks_casting(const Blocks& blocks, const ShadowBox& box) {
    std::vector<bool> casting(blocks.size());
    for (std::size_t i = 0; i < blocks.size(); ++i) casting[i] = box.casts(blocks[i].patch);
    return casting;
}

/// Lets a loaded texture be seen from afar, where each pixel takes in several
/// of its texels (a blend of them, not one), and repeat beyond its edges.
void smooth_and_repeat(Texture2D& texture);

/// The colours of the sky over an eye at `eye` (scene frame), as the shaders draw it.
[[nodiscard]] SkyColors sky_over(const Vec3& eye, const Lighting& lighting, const Atmosphere& atmosphere);

}  // namespace sphorex::viewer::rendering
