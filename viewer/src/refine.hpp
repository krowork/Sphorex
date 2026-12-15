// Sphorex Viewer — cells finer than the planet's, near the eye.
//
// Near the eye even the planet's own cells may look larger than a few
// pixels (refine_depths()). There a detail patch can be drawn with cells a
// few depths finer than the grid's, of the same relief: the rock of each is
// what the tectonics give at its centroid (VoxelTerrain::rock_shells_at()),
// as for the planet's columns. What lies on the rock (ice, snow) is as thick
// as on the column the cell is in, and it takes that column's colours; its
// water stands as high as the column's, or where the column has none, as a
// neighbour's (along the coasts). The walls at the edges of the
// patch reach down to a bottom under all the ground, so that whatever is
// drawn next to it leaves no gap.
#pragma once

#include "scene.hpp"

#include <sphorex/sphorex.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace sphorex::viewer {

/// What the finer cells take from a scene's columns.
struct RefineSource {
    static constexpr std::uint32_t kNoColor = std::numeric_limits<std::uint32_t>::max();

    std::shared_ptr<const terrain::VoxelPlanet> planet;
    /// Of each column of the planet: the shells up to the top of its ground
    /// and of its water as drawn (0: none).
    std::vector<std::uint16_t> ground, water;
    /// The water of the column, or else of one across its edges (0: none).
    std::vector<std::uint16_t> near_water;
    /// Their colours, as indices into the scene's (Scene::colors); kNoColor:
    /// none.
    std::vector<std::uint32_t> ground_color, water_color, near_water_color;
    /// Of the walls at the edges of a patch (radius).
    double bottom = 0.0;

    /// The source of a scene whose planet is drawn whole, on a grid of
    /// kDetailPatchDepth or finer; else null. (The finer cells are small
    /// enough for flat caps, even where the planet's are curved.)
    [[nodiscard]] static std::shared_ptr<const RefineSource> of(const Scene& scene, double bottom);
};

/// How many more rock shells a finer cell `cell` has than the column of the
/// planet it lies in (fewer: less than 0). Its ground stands that much
/// higher than the column's, with what lies on it.
[[nodiscard]] int finer_rock(const terrain::VoxelPlanet& planet, std::size_t column, const SphericalTri& cell);

/// The faces of finer cells: triangles of 3 vertices each, the opaque ones
/// and then those of the water.
struct RefinedFaces {
    std::vector<float> positions;  ///< xyz of each vertex
    std::vector<float> normals;    ///< xyz of each vertex
    /// Of each vertex: its colour (into Scene::colors) and, of water, the
    /// water cells from it down to the ground (SceneCell::water_shells).
    std::vector<std::uint32_t> colors;
    std::vector<float> water_shells;
    std::size_t first_water = 0;  ///< the first vertex of the water

    [[nodiscard]] std::size_t vertices() const { return colors.size(); }
};

/// The cells of detail patch `patch` (detail_patch()) `extra` depths finer
/// than the planet's (≥ 1): the tops of their ground and water, with walls
/// down to their neighbours' tops, and at the edges of the patch to
/// RefineSource::bottom.
[[nodiscard]] RefinedFaces refine_patch(const RefineSource& source, std::size_t patch, int extra);

}  // namespace sphorex::viewer
