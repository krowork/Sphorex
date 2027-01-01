// Sphorex Viewer — the tones of the cells: near the eye each cell of a
// material takes one of a few colours close to its own, and wide patches of
// the ground lean to one side or the other, as grass that dries here and
// there (shaders/deep.frag). Both are 1 on average, so that from afar a
// material has its own colour.
//
// Which cell a pixel is in. The vertices of a chunk are shared by its cells
// and do not say it, but its columns are a grid of its quad, halved again and
// again by the middles of its edges: in a chunk of some tens of metres, even
// to a thousandth of a cell on the Earth. So two vectors for each chunk give the
// shader the column of any point of it, and the height the layer. Where a
// chunk lies across an edge of the base quads' triangles, each of its halves is
// even by itself, and a third vector folds the one on the other.
// Free of any windowing dependency.
#pragma once

#include "scene/theme.hpp"

#include <sphorex/deep_ball.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::viewer {

/// Where the cells of a chunk are, for a point relative to its origin.
struct CellGrid {
    /// Their products with the point are its columns from the middle of the
    /// chunk, a whole number on the walls between them (1/m).
    Vec3 across, along;
    /// What the first gets and the second loses: the product with this, if it is
    /// over 0, and `off`.
    Vec3 fold;
    double off = 0.0;
    float seed = 0.0f;   ///< a whole number, of the chunks in the same place of any height
    float layer = 0.0f;  ///< that of its first cells, modulo kLayersWrap

    /// The column of a place, as the shader has it (deep.vert).
    [[nodiscard]] std::array<double, 2> column(const Vec3& place) const;
};
inline constexpr unsigned kLayersWrap = 4096;
/// That of a chunk with this origin (ChunkGeometry::origin).
[[nodiscard]] CellGrid cell_grid(const ChunkKey& key, const Vec3& origin);

/// How many tones a theme may give a material, and rows of them the shader
/// has: a multiple of any number of them, for each to be as likely.
inline constexpr std::size_t kMostTones = 4, kToneRows = 12;

/// What the cells of a material multiply its colour by.
struct MaterialTones {
    std::array<std::array<float, 3>, kToneRows> tints{};  ///< one for each cell, 1 on average
    std::array<float, 3> patch{};  ///< and what the wide patches add to 1 at most, or take
};
/// Those of a material of a theme by its place in it: the theme's or, where it
/// gives none, some that go with its texture.
[[nodiscard]] MaterialTones material_tones(const Theme& theme, std::size_t material);

/// How the ground leans to one side or the other, over a cube of space that
/// repeats: kPatchTexels^3 bytes, kPatchTexelM metres each (deep.frag's), smooth
/// in lumps of some 8 m; 127.5 on average. The same on each call.
inline constexpr int kPatchTexels = 64;
inline constexpr double kPatchTexelM = 2.0;
[[nodiscard]] std::vector<std::uint8_t> patch_texels();

/// How much of the textures is seen in cells of this thickness (m), from 0 to
/// 1: where the cells are fine, they are the detail.
[[nodiscard]] double texture_share(double cell_m);

/// And how much of the tones, from 1 down: cells as large as a stride in clear
/// colours would be a mosaic.
[[nodiscard]] double tone_share(double cell_m);

}  // namespace sphorex::viewer
