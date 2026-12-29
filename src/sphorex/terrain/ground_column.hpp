// What the parts of a DeepTerrain pass each other of the columns of a chunk:
// their ground, and the water over it (not part of the public headers).
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/deep_caves.hpp"
#include "sphorex/terrain/deep_cover.hpp"
#include "sphorex/terrain/deep_geology.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sphorex::terrain {

/// The ground of a column: its radius, and what lies at its top, found
/// only when a cell near it needs it. A column's is that of its corners
/// (DeepTerrain::column_over()); a corner's is the ground there.
struct GroundColumn {
    double radius = 0.0;
    double water = 0.0;  ///< radius of the water's surface: the sea's or higher
    std::array<double, 3> corners{};  ///< of a column: the ground's radius at its corners a, b, c
    std::array<double, 3> waters{};   ///< and the water's
    std::array<double, 3> damps{};    ///< and how damp a water near keeps it (DeepWaters::Shape::damp)
    double damp = 0.0;                ///< of a column: the mean of its corners'
    std::array<CoverLie, 3> lies{};   ///< of a column: how the ground lies at its corners
    /// How deep a river is as it is (DeepWaters::Shape::river_m); the most at
    /// a column's corners.
    double river = -1.0;
    double still = 0.0;               ///< of a column all in a lake: its level's radius; else 0
    Vec3 dir;
    Vec3 normal;  ///< of a column: where the plane through its corners' ground faces
    GroundLayers layers;
    bool known = false;
    /// Is the sea's top frozen in it? Found only for the cell there.
    std::optional<bool> frozen;
    DeepCaves::Column cave;
    /// Down to how deep (m) its soil fell into a cave (0: it did not), once known.
    std::optional<double> fallen_m;
    DeepGeology::Column rocks;
};

/// The ground of a column as its cover looks at it from far, over the sea.
inline CoverGround cover_ground(const GroundColumn& g, double sea_radius) {
    CoverGround out{g.radius - sea_radius, g.water - sea_radius, g.damp, {}};
    for (const CoverLie& lie : g.lies) {
        out.lie.over_m += lie.over_m / 3.0;
        out.lie.slope = out.lie.slope + lie.slope * (1.0 / 3.0);
    }
    return out;
}

/// Which cells over the ground the water fills.
struct WaterLine {
    double sea_radius = 0.0;            ///< m
    double finest_m = 0.0;              ///< the thickness of the cells of level 0
    std::vector<double> lake_levels{};  ///< radii of the lakes' surfaces, increasing

    /// Whether lakes keep their level in cells `thick` thick, as the sea
    /// does: in all but the finest, which hold only what is wholly under it.
    [[nodiscard]] bool levelled(double thick) const { return thick > 1.5 * finest_m; }
    /// The level a column's cells are filled to by their middles: the sea's,
    /// or in all the cells but the finest the lake's.
    [[nodiscard]] double level(const GroundColumn& ground, double thick) const {
        return ground.still > 0.0 && levelled(thick) ? ground.still : sea_radius;
    }
    /// What a cell over the ground holds, but for what stands there: water
    /// under the level or wholly under a river's or a lake's, or air.
    [[nodiscard]] DeepMaterial over(double middle, const GroundColumn& ground, double thick) const {
        if (middle < level(ground, thick)) return DeepMaterial::Water;
        return middle + 0.5 * thick <= ground.water ? DeepMaterial::Water : DeepMaterial::Air;
    }
    /// Whether the room over a slope that comes out of the water, in a cell,
    /// is under the surface at a corner where the slope is low: of the sea,
    /// of a lake, or of a river the whole cell is under.
    [[nodiscard]] bool wets(double middle, double thick, double corner_water) const {
        if (middle < sea_radius) return true;
        if (levelled(thick) && std::ranges::binary_search(lake_levels, corner_water)) return middle < corner_water;
        return middle + 0.5 * thick <= corner_water;
    }
    /// Whether a column's ground is under no sea, river or lake.
    [[nodiscard]] bool dry(const GroundColumn& ground) const {
        return ground.radius >= ground.water && ground.radius > sea_radius;
    }
    /// The level's radius of a lake all of a column's corners are in, from
    /// the water at them; 0 for none.
    [[nodiscard]] double still_over(const std::array<double, 3>& water) const {
        if (!(water[0] > sea_radius) || water[1] != water[0] || water[2] != water[0]) return 0.0;
        return std::ranges::binary_search(lake_levels, water[0]) ? water[0] : 0.0;
    }
};

/// The crown at a corner of the columns of a level of the canopy: how
/// many cells high, and of what.
struct CoverCrown {
    std::uint8_t cells = 0;
    DeepMaterial material = DeepMaterial::Air;
};

/// The ground of the columns of a chunk's footprint
/// (DeepTerrain::column_tile()).
struct ColumnTile {
    std::vector<double> radius, water;  ///< of each column (GroundColumn)
    std::vector<Vec3> dir, normal;
    /// The ground and the water at the columns' corners
    /// (ChunkTopology::corners).
    std::vector<double> corner_radius, corner_water, corner_damp, corner_river;
    /// How the rivers run at the corners in one, not in a lake, in cells up to
    /// DeepTerrain::kFlowCellM thick.
    std::vector<RiverFlow> flows;
    std::vector<CoverLie> corner_lie;  ///< empty where it is level (DeepTerrain::tells_lie())
    double highest = 0.0;  ///< of the radii and the waters' surfaces
    /// The places near it with a piece, or the crowns at its corners, and
    /// the radius of the top of them all (0: none).
    std::vector<CoverPlace> places;
    std::vector<CoverCrown> crowns;
    double cover_highest = 0.0;
    std::uint64_t cover_version = 0;  ///< DeepCover::version() as it was made
};

/// The ground of a tile's column.
inline GroundColumn tile_ground(const ColumnTile& tile, const ChunkTopology& topology, std::uint32_t j,
                                const WaterLine& water) {
    GroundColumn ground;
    ground.radius = tile.radius[j];
    ground.water = tile.water[j];
    ground.dir = tile.dir[j];
    ground.normal = tile.normal[j];
    for (std::size_t k = 0; k < 3; ++k) {
        ground.corners[k] = tile.corner_radius[topology.corners[j][k]];
        ground.waters[k] = tile.corner_water[topology.corners[j][k]];
        ground.damps[k] = tile.corner_damp[topology.corners[j][k]];
        if (!tile.corner_lie.empty()) ground.lies[k] = tile.corner_lie[topology.corners[j][k]];
    }
    ground.damp = (ground.damps[0] + ground.damps[1] + ground.damps[2]) / 3.0;
    ground.still = water.still_over(ground.waters);
    for (const std::uint32_t c : topology.corners[j]) ground.river = std::max(ground.river, tile.corner_river[c]);
    return ground;
}

/// The middles and thicknesses of the cells over and under a chunk, for
/// its halo: in the next band, as thick as its own; none outside the ball
/// (`outside`) or under the centre (first_shell 0).
struct HaloShells {
    bool outside = false;
    double over = 0.0, over_m = 0.0;
    double under = 0.0, under_m = 0.0;
};

inline HaloShells halo_shells(const DeepBall& ball, const ChunkGeometry& g) {
    HaloShells out;
    const std::uint64_t thick = std::uint64_t{1} << g.key.level;
    out.outside = g.end_shell >= ball.num_shells();
    if (!out.outside) {
        const std::uint32_t band_end = ball.band(g.key.depth).second;
        const auto over_end = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            g.end_shell + thick, g.end_shell < band_end ? std::uint64_t{band_end} : std::uint64_t{ball.num_shells()}));
        out.over = 0.5 * (ball.boundary(g.end_shell) + ball.boundary(over_end));
        out.over_m = ball.boundary(over_end) - ball.boundary(g.end_shell);
    }
    const std::uint32_t under_first = g.first_shell > thick ? g.first_shell - static_cast<std::uint32_t>(thick) : 0;
    out.under = 0.5 * (ball.boundary(under_first) + ball.boundary(g.first_shell));
    out.under_m = ball.boundary(g.first_shell) - ball.boundary(under_first);
    return out;
}

}  // namespace sphorex::terrain
