// Sphorex terrain — the ground of a DeepBall, chunk by chunk, at any level of
// detail.
//
// The elevation of the ground, at a direction and a level of detail, is that
// of its relief (DeepRelief): the plates', with a detail over it that gains
// octaves as the cells get smaller, and the valleys that water has cut.
// Elevations are over the sea level, the sphere of TectonicParams::
// planet_radius_km, which stands at sea_level_m on the plates' relief
// (deep_terrain_params() puts it where a ColumnPlanet has it). Rivers and
// lakes (DeepWaters), if any, cut the ground and raise their shores, and
// stand over it. Below the ground is rock (of the kinds
// that DeepGeology says, if the parameters have any), between it and the water (the sea
// level, or a river's or a lake's) water, above it air: a cell holds what is
// at its middle (generate()). The ground of a column is that at its corners,
// which the columns and chunks sharing one agree on: a cell is of the ground
// if it is over its middle at any of its corners, and its top is lowered at
// the others (CellShape, top_shape()): a slope through the corners' heights,
// rounded to the cells; where it comes out of the water, a wet one, for the
// room over it to hold water too. Its water is the lowest at its corners. But for the
// water of a river or a lake, which fills only the cells wholly under its
// level. So the water of a coarse
// level never stands higher than that of a finer one next to it, where the
// eye would see under it, through the step, the ground it covers.
// The sea, though, keeps a cell wherever its floor is under its level, in
// cells kSeaCellM thick or more: the highest whose middle is under the sea
// level, so that its top is within half a cell of it, as by the middles.
// By their middles alone, a sea shallower than half a cell (most of it, in
// the cells of some kilometres seen from orbit) would be all floor and no
// water. So does a lake, in all the cells but the finest, whose level is its
// own: else its water would draw back from its shores by as much ground as a
// cell is high, some kilometres of a gentle one, and show its floor there.
// The meshes of all levels put its top where the finest cells have it, and a
// river's, whose bed they draw as deep under it (ChunkHalo::still, beds).
//
// Bounds. uniform_material() and classify() say which chunks are all rock,
// all water or all air without generating them, from bounds of the elevation
// over the chunk's triangle (elevation_range()), which are never too narrow:
//   * the relief's are DeepRelief::range()'s;
//   * the waters near the chunk widen them by how low they cut and how high
//     they raise the ground or their water (DeepWaters::widen()).
//
// Caves (DeepCaves). Under dry ground, in some regions, tunnels wind through
// the rock, in the finest levels only. So a chunk of a coarse level, or out
// of the regions, or under their depth, is still known to be all rock. At their
// entrances, the soil that would not bear itself over a tunnel is not there.
//
// Rocks (DeepGeology). Which rock lies where never makes a face to draw while
// it is all under the ground: so a chunk of several rocks is still "all rock"
// to uniform_material() and classify(), and never made, until something is
// dug in it. Then generate() gives each of its cells its own.
//
// What stands on the ground (DeepCover: trees, stones), if anything, is laid
// over it, in the air alone, as cells of its own. Its pieces are grown once
// for each level and kept, for the chunks and the single cells that look at
// them; the bounds go up by as high as they may stand.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/deep_mesh.hpp"
#include "sphorex/deep_view.hpp"
#include "sphorex/terrain/column_planet.hpp"
#include "sphorex/terrain/deep_caves.hpp"
#include "sphorex/terrain/deep_cover.hpp"
#include "sphorex/terrain/sea_ice.hpp"
#include "sphorex/terrain/deep_geology.hpp"
#include "sphorex/terrain/deep_material.hpp"
#include "sphorex/terrain/deep_relief.hpp"
#include "sphorex/terrain/deep_terrain_params.hpp"
#include "sphorex/terrain/deep_valleys.hpp"
#include "sphorex/terrain/deep_waters.hpp"
#include "sphorex/terrain/tectonics.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::terrain {

// Parts of the sources: ground_column.hpp and cover_layer.hpp.
struct GroundColumn;
struct WaterLine;
struct ColumnTile;
struct CoverPiece;
class CoverLayer;
template <class Key, class Hash>
class OneMaker;

/// The parameters of a DeepTerrain of the same planet as a ColumnPlanet of
/// these plates (whose planet_radius_km it must have): the sea where the
/// planet has it (ColumnPlanet::sea_level_km()) and, if its terrain has a
/// fixed range, the relief clamped to it. The detail and the spacing of the
/// samples are left as they are by default.
[[nodiscard]] DeepTerrainParams deep_terrain_params(const TectonicParams& tectonics, const ColumnPlanet& planet);

/// The ground of a DeepBall (see the top of this header).
class DeepTerrain {
public:
    /// The ball must reach over the sea level. Without a surface, the ground
    /// is rock to its top; without waters, the only water is the sea's.
    /// `sea_ice`: which of the sea is frozen (null: none).
    /// Throws std::invalid_argument for invalid parameters.
    DeepTerrain(DeepBall ball, const DeepTerrainParams& params, std::shared_ptr<const DeepSurface> surface = {},
                std::shared_ptr<const DeepWaters> waters = {}, std::shared_ptr<const DeepCover> cover = {},
                std::shared_ptr<const DeepValleys> valleys = {}, std::shared_ptr<const SeaIce> sea_ice = {});
    ~DeepTerrain();
    DeepTerrain(const DeepTerrain&) = delete;
    DeepTerrain& operator=(const DeepTerrain&) = delete;

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }
    /// Its parts: the relief of its dry ground, and the caves under it.
    [[nodiscard]] const DeepRelief& relief() const noexcept { return relief_; }
    [[nodiscard]] const DeepCaves& caves() const noexcept { return caves_; }
    /// The rocks under it (null: all DeepMaterial::Rock).
    [[nodiscard]] const DeepGeology* geology() const noexcept { return geology_ ? &*geology_ : nullptr; }
    [[nodiscard]] const DeepTerrainParams& params() const noexcept { return relief_.params(); }
    [[nodiscard]] const TectonicPlanet& tectonics() const noexcept { return relief_.tectonics(); }
    /// The top of the ground (null: rock).
    [[nodiscard]] const std::shared_ptr<const DeepSurface>& surface() const noexcept { return surface_; }
    /// The rivers and lakes (null: none).
    [[nodiscard]] const std::shared_ptr<const DeepWaters>& waters() const noexcept { return waters_; }
    /// What stands on the ground (null: nothing). elevation() is without it.
    [[nodiscard]] const std::shared_ptr<const DeepCover>& cover() const noexcept { return cover_; }
    /// The coarsest level with the pieces of the cover (-1: none): those to
    /// make again when its version changes.
    [[nodiscard]] int coarsest_piece_level() const noexcept;
    /// The ice on the sea (null: none).
    [[nodiscard]] const std::shared_ptr<const SeaIce>& sea_ice() const noexcept { return sea_ice_; }
    /// Whether a chunk, or the cells around it, may hold ice of the sea as it
    /// is now (never wrong when they do, but by a cover that comes and goes
    /// within a small part of the chunk).
    [[nodiscard]] bool may_freeze(const ChunkKey& key) const;
    /// The valleys (null: none).
    [[nodiscard]] const std::shared_ptr<const DeepValleys>& valleys() const noexcept { return relief_.valleys(); }
    /// The elevation (m) at some directions with only the waves of the detail
    /// at least `shortest_m` long, without valleys or waters, into `out` (as
    /// many): what the valleys are cut into.
    void long_waves(std::span<const Vec3> dirs, double shortest_m, std::span<double> out) const {
        relief_.long_waves(dirs, shortest_m, out);
    }
    /// What lies at the top of the ground towards a unit direction, whose
    /// ground is `elevation_m` over the sea level and faces `normal`: rock
    /// without a surface.
    [[nodiscard]] GroundLayers layers(const Vec3& dir, double elevation_m, const Vec3& normal) const {
        return surface_ ? surface_->layers(dir, elevation_m, normal) : GroundLayers{};
    }
    /// As of level ground.
    [[nodiscard]] GroundLayers layers(const Vec3& dir, double elevation_m) const {
        return layers(dir, elevation_m, dir);
    }
    /// Radius of the sea level (m).
    [[nodiscard]] double sea_radius() const noexcept { return relief_.sea_radius(); }
    /// Depth of the triangles the plates are sampled at.
    [[nodiscard]] int tectonic_depth() const noexcept { return relief_.tectonic_depth(); }
    /// What the plates' relief may reach, from its parameters (m).
    [[nodiscard]] std::pair<double, double> tectonic_range_m() const noexcept { return relief_.tectonic_range_m(); }
    /// Octaves of detail at a level: those at least twice as long as its
    /// cells. Throws std::invalid_argument unless 0 ≤ level ≤ kMaxChunkLevel.
    [[nodiscard]] int detail_octaves(int level) const { return relief_.detail_octaves(level); }
    /// Caves are only in cells this thick at most (m): of the finest levels.
    static constexpr double kCaveCellM = DeepCaves::kCellM;
    /// In cells this thick or more (m), the sea keeps a cell over its floor
    /// (at()): of the coarse levels only, seen from far.
    static constexpr double kSeaCellM = 4.0;
    /// The caves' fields are taken at the points of a cubic lattice this far
    /// apart (m), and interpolated within each cube.
    static constexpr double kCaveStepM = DeepCaves::kStepM;
    /// The coarsest level with caves (-1: none).
    [[nodiscard]] int cave_level() const noexcept { return caves_.level(); }
    /// Whether the cave regions reach any point of a triangle (never wrong
    /// when they do).
    [[nodiscard]] bool caves_may_reach(const SphericalTri& tri) const { return caves_.may_reach(tri); }
    /// Whether the rock at a point is a cave's, at a level, `depth_m` under
    /// dry ground there (its column's ground, as its cells have it).
    [[nodiscard]] bool in_cave(const Vec3& point, double depth_m, int level) const;

    /// Elevation of the ground over the sea level (m) towards a unit
    /// direction, at a level of detail, as the waters leave it. Throws as
    /// detail_octaves().
    [[nodiscard]] double elevation(const Vec3& dir, int level) const;
    /// The surface of the water over the ground there (m over the sea level):
    /// the sea level, or a river's or a lake's over it; under the ground where
    /// there is none (elevation() is over it).
    [[nodiscard]] double water_level(const Vec3& dir, int level) const;
    /// Bounds of the elevation over a chunk's triangle at the chunk's level
    /// (m), never too narrow. Throws std::invalid_argument unless the chunk
    /// is one of the ball's.
    [[nodiscard]] std::pair<double, double> elevation_range(const ChunkBounds& bounds) const;
    /// What every cell of a chunk holds, if elevation_range() tells: Rock if
    /// the ground is over its top everywhere (of whichever kinds, with a
    /// geology), air or water if it is under its
    /// bottom, and water not within one of the chunk's cells of the sea
    /// level, whose top the chunk of the water draws. Throws as
    /// elevation_range().
    [[nodiscard]] std::optional<DeepMaterial> uniform_material(const ChunkBounds& bounds) const;
    /// Uniform where uniform_material() tells. The answers are kept: the same
    /// chunk is asked of every frame.
    [[nodiscard]] ChunkFill classify(const ChunkBounds& bounds) const;
    /// classify() as a ChunkSelection takes it (the terrain must outlive it).
    [[nodiscard]] ChunkClassifier classifier() const;
    /// Forgets the answers classify() keeps.
    void clear_classified() const;

    /// The cells of a chunk (DeepMaterial each) and their shapes: each column
    /// sampled at the corners of its triangle, each cell by its middle
    /// radius. Throws
    /// std::invalid_argument unless the chunk is one of the ball's. A chunk
    /// uniform_material() knows is not sampled, but for its rocks.
    [[nodiscard]] ChunkCells generate(const ChunkGeometry& geometry) const;
    /// generate(), and the cells around the chunk for build_chunk_mesh(),
    /// all of the terrain: over and under its columns from their ground (a
    /// band of another depth over or under it is taken as the chunk's
    /// columns: kilometres under the ground), and across its edges as the
    /// chunks there would give them, to the bit. Outside the ball is air;
    /// under the centre, nothing.
    [[nodiscard]] ChunkCells generate(const ChunkGeometry& geometry, ChunkHalo& halo) const;
    /// What one cell of a level holds, as generate() would give it, to the
    /// bit (some 7 µs), without the rest of its chunk. Throws
    /// std::invalid_argument unless the ball's is_chunk_cell().
    [[nodiscard]] DeepMaterial material(const ChunkCell& cell) const;
    /// The shape of one cell of a level, as generate() would give it. Throws
    /// as material().
    [[nodiscard]] CellShape shape(const ChunkCell& cell) const;
    /// material() and shape() of one cell, sampling its ground once.
    [[nodiscard]] std::pair<DeepMaterial, CellShape> material_and_shape(const ChunkCell& cell) const;
    /// material() of several cells, sharing the plates' samples: as quick
    /// as one for cells of a chunk near each other.
    [[nodiscard]] std::vector<DeepMaterial> materials(std::span<const ChunkCell> cells) const;
    /// material_and_shape() of several cells, in the same way.
    [[nodiscard]] std::vector<std::pair<DeepMaterial, CellShape>> materials_and_shapes(
        std::span<const ChunkCell> cells) const;

private:
    struct ChunkWork;
    /// The triangles along the last bisection path walked.
    struct Walk;
    /// The bare ground for the cover to look at.
    class Probe;
    /// Whether how the ground lies is told to the cover at the corners of a
    /// level's columns: in those of the canopy and of the colours from far,
    /// up to kLieCellM thick. Finer, the pieces ask the probe; in larger ones
    /// hollows and crests are lost.
    static constexpr double kLieCellM = 64.0;
    [[nodiscard]] bool tells_lie(int level) const {
        return cover_ && thickness(level) > DeepCover::kPiecesM && thickness(level) <= kLieCellM;
    }

    /// How the rivers run is told to the meshes of cells up to this thick (m):
    /// from where larger ones are drawn, their waves are not seen.
    static constexpr double kFlowCellM = 32.0;

    static const SphericalTri& walk_to(Walk& walk, int base, int depth, std::uint64_t path);
    /// The cell of a level in a chunk's first shell holding the direction
    /// `dir`, found as DeepBall::locate() does, and its column's triangle.
    [[nodiscard]] std::pair<ChunkCell, SphericalTri> column_at(const Vec3& dir, const ChunkKey& like,
                                                               std::uint32_t shell) const;
    /// The ground in a cell's column.
    [[nodiscard]] GroundColumn ground(const ChunkCell& cell, DeepRelief::VertexValues& values, Walk& walk) const;
    /// The ground at a corner of a column towards `dir`, at a level with
    /// `octaves` of detail, as elevation() and water_level() give it (`near`:
    /// the waters that may change it): a function of the direction alone,
    /// so the columns and the chunks that share a corner agree on it.
    [[nodiscard]] GroundColumn corner_ground(const Vec3& dir, int level, int octaves, DeepRelief::VertexValues& values,
                                             std::span<const std::uint32_t> near,
                                             DeepRelief::DetailCells* cells = nullptr,
                                             DeepWaters::WarpCells* warp_cells = nullptr) const;
    /// As corner_ground(), with the plates' values there known.
    [[nodiscard]] GroundColumn corner_ground(const Vec3& dir, const DeepRelief::PlateValue& plates, int level,
                                             int octaves, std::span<const std::uint32_t> near,
                                             DeepRelief::DetailCells* cells, DeepWaters::WarpCells* warp_cells) const;
    /// The ground of a column from that at its corners: as
    /// high as the highest, so that a cell is of the ground where any of its
    /// corners is under it (its shape lowers the others), its water as low
    /// as the lowest.
    [[nodiscard]] GroundColumn column_over(const SphericalTri& column, const std::array<double, 3>& radius,
                                           const std::array<double, 3>& water, const std::array<double, 3>& damp,
                                           const std::array<double, 3>& river) const;
    /// The shape of a cell whose middle is at a radius over a column's
    /// ground, holding `holds`: its top lowered at the corners whose ground
    /// is not over its middle, if it is of the ground.
    [[nodiscard]] CellShape shape_at(double middle, double thick, const GroundColumn& ground, DeepMaterial holds) const;
    [[nodiscard]] std::pair<DeepMaterial, CellShape> value(const ChunkCell& cell, DeepRelief::VertexValues& values,
                                                           Walk& walk, DeepCaves::Lattice& lattice,
                                                           DeepGeology::Cache& rocks) const;

    [[nodiscard]] ChunkCells generate(const ChunkGeometry& geometry, ChunkHalo* halo) const;
    /// What is in a cell `thick` thick (as it is: by the centre, thinner than
    /// its level's) whose middle is at a radius over a ground: the topmost
    /// cell of ground the top layer, then the one under it, then rock; over
    /// the ground water under the sea level or wholly under a river's or a
    /// lake's, air above.
    /// `caves`: of a level with them.
    [[nodiscard]] DeepMaterial at(double radius, GroundColumn& ground, double thick, bool caves) const;
    /// What a place whose material is `material` holds: if Rock, whichever
    /// rock is there.
    [[nodiscard]] DeepMaterial of_rock(DeepMaterial material, double radius, GroundColumn& ground, double thick) const;
    /// at() without the ice on the sea.
    [[nodiscard]] DeepMaterial thawed(double radius, GroundColumn& ground, double thick, bool caves) const;
    /// Down to how deep the soil of a column, its layers known, fell into a
    /// cave too wide for it to roof (m; 0: it did not).
    [[nodiscard]] double fallen(GroundColumn& ground, double thick) const;
    /// Whether a column may have caves (in a region, under dry ground): at()
    /// of a level with them gives the same as without them where it has not.
    [[nodiscard]] bool may_cave(GroundColumn& ground) const;
    /// Thickness of the cells of a level.
    [[nodiscard]] double thickness(int level) const { return std::ldexp(ball_.shell_thickness(), level); }
    /// generate()'s passes: what a column's cells hold and their shapes
    /// (from `out` and `shapes`, `stride` apart), and the halo across the
    /// chunk's edges.
    void column_cells(const ChunkGeometry& geometry, GroundColumn& ground, bool caves, std::uint8_t* out,
                      CellShape* shapes, std::size_t stride) const;
    void halo_across(ChunkWork& work, const ColumnTile& tile,
                     const std::vector<std::shared_ptr<const CoverPiece>>& pieces, ChunkHalo& halo) const;
    /// Where the finest cells have the top of a water at this level (radii).
    double finest_top(double water) const;
    /// The lakes and rivers at a chunk's corners, for its mesh, if it or the
    /// cells across its edges hold any water, in a level that keeps their level.
    void halo_still(const ChunkGeometry& geometry, const ColumnTile& tile, const ChunkCells& cells,
                    ChunkHalo& halo) const;
    /// How deep the rivers' beds are drawn at a chunk's corners, for its mesh,
    /// in the same levels.
    void halo_beds(const ChunkGeometry& geometry, const ColumnTile& tile, ChunkHalo& halo) const;
    /// The ground of a column towards `dir`, `elevation_m` high before the
    /// waters in `near` (for a cap holding it) change it, at a level.
    [[nodiscard]] GroundColumn ground_of(const Vec3& dir, double elevation_m, int level,
                                         std::span<const std::uint32_t> near,
                                         DeepWaters::WarpCells* warp_cells = nullptr) const;
    /// The ground of a column towards `dir` at a level, as the waters leave
    /// it: what elevation() and water_level() give.
    [[nodiscard]] GroundColumn plain_ground(const Vec3& dir, int level) const;
    /// The waters that may change a point, at a level.
    [[nodiscard]] std::vector<std::uint32_t> waters_near(const Vec3& dir, int level) const;

    DeepBall ball_;
    DeepRelief relief_;
    DeepCaves caves_;
    std::optional<DeepGeology> geology_;  ///< of relief_
    double sea_radius_ = 0.0;  ///< m
    /// A boundary of the layers of the chunks at the sea level, of every
    /// level, over it (m): DeepWaters::shape()'s.
    double layers_from_m_ = std::numeric_limits<double>::quiet_NaN();
    std::shared_ptr<const DeepSurface> surface_;
    double max_under_ = 0.0;  ///< the surface's max_under_m()
    std::shared_ptr<const DeepWaters> waters_;
    std::unique_ptr<const WaterLine> water_line_;  ///< the levels of the sea and the lakes
    std::shared_ptr<const DeepCover> cover_;
    std::shared_ptr<const SeaIce> sea_ice_;
    std::unique_ptr<const CoverLayer> cover_layer_;  ///< it, as cells; null without it
    mutable std::mutex classified_mutex_;
    mutable std::unordered_map<ChunkKey, ChunkFill> classified_;

    /// The ground of the columns of a chunk's footprint (its key with group
    /// 0): the same for every chunk of the stack over it, so made once for
    /// them all (column_tile()). The last kTiles made are kept. With them,
    /// and a chunk over all of its columns' ground and water taken for air
    /// without a cell sampled, a chunk took 3.0 ms rather than 5.4 flying
    /// at 150 m/s, and the workers some 20% less time in all.
    static constexpr std::size_t kTiles = 1024;
    [[nodiscard]] std::shared_ptr<const ColumnTile> column_tile(ChunkWork& work) const;
    mutable std::mutex tiles_mutex_;
    mutable std::unordered_map<ChunkKey, std::shared_ptr<const ColumnTile>> tiles_;
    mutable std::vector<ChunkKey> tile_order_;  ///< a ring: the oldest at tile_next_ once full
    mutable std::size_t tile_next_ = 0;
    /// The tiles being made: the chunks of a stack are asked for one after
    /// the other, so that several workers want the same one at once.
    std::unique_ptr<OneMaker<ChunkKey, std::hash<ChunkKey>>> tiles_making_;
};

}  // namespace sphorex::terrain
