// Sphorex terrain — the ground of a DeepBall, chunk by chunk, at any level of
// detail.
//
// The elevation of the ground, at a direction and a level of detail, is the
// plates' relief and a fractal detail over it:
//   * The plates (TectonicPlanet) are sampled at the vertices of the
//     triangles of tectonic_depth() (about tectonic_spacing_km across) and
//     interpolated linearly within each (by the weights of its plane, as
//     SurfaceMesh::vertex_weights()). Their relief jumps by kilometres where
//     the plates, or the kind of boundary between them, change (up to
//     4.9 km within 100 m, while within a plate it rises at most 0.09 m per
//     metre): a metre apart, that would be a cliff kilometres high.
//     Interpolated, it is a slope across one triangle. Within a plate the
//     relief is far smoother than that, and loses some tens of metres.
//   * The detail is a sum of octaves of gradient noise, from
//     detail_wavelength_m down, each half as long and detail_gain times as
//     high as the one before. A level keeps the octaves at least twice as
//     long as its cells: coarse levels are the fine ones with their smallest
//     waves left out, so the ground does not move as the eye comes nearer,
//     it only gains detail.
//   * In the mountains (DeepMountainParams), the detail is higher and
//     ridged. How much of a mountain a place is, from 0 to 1, comes from
//     what a convergent boundary raises the plates there
//     (TerrainSample::uplift_km), sampled and interpolated as their relief:
//     so it is the same at every level. There, each octave is partly
//     0.5 − 1.5·|noise|, which makes sharp crests along the zeros of the
//     noise and rounded hollows between them, its short waves are higher
//     (a gain of its own) and the whole detail is scaled up.
//   * Out of them, the ground goes by regions (DeepRegionParams): a wave of
//     some thousands of kilometres, taken where the plates are and
//     interpolated as they are, makes some of the land plains, whose detail
//     is lower, and some old massifs, which are partly mountains; the rest,
//     between them, is hills, with the detail as it is.
//   * With DeepValleys, the plates' relief and the long waves of the detail
//     give way to the valleys that water has cut in them, with gullies down
//     their sides, and the short waves of the detail are lower over them.
// Elevations are over the sea level, the sphere of TectonicParams::
// planet_radius_km, which stands at sea_level_m on the plates' relief
// (deep_terrain_params() puts it where a VoxelPlanet has it). Rivers and
// lakes (DeepWaters), if any, cut the ground and raise their shores, and
// stand over it. Below the ground is rock, between it and the water (the sea
// level, or a river's or a lake's) water, above it air: a cell holds what is
// at its middle (generate()). The ground of a column is that at its corners,
// which the columns and chunks sharing one agree on: a cell is of the ground
// if it is over its middle at any of its corners, and its top is lowered at
// the others (CellShape, top_shape()): a slope through the corners' heights,
// rounded to the cells. Its water is the lowest at its corners. But for the
// water of a river or a lake, which
// fills only the cells wholly under its level. So the water of a coarse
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
// The meshes of all levels put its top where the finest cells have it
// (ChunkHalo::still).
//
// Bounds. uniform_material() and classify() say which chunks are all rock,
// all water or all air without generating them, from bounds of the elevation
// over the chunk's triangle (elevation_range()), which are never too narrow:
//   * the plates' part is linear within each triangle of tectonic_depth(), so
//     over a chunk within one of them it lies between the values at the
//     chunk's corners, and over a larger one between those at the vertices
//     within it. Over the largest, it is within what the parameters allow
//     (tectonic_range_m()).
//   * each octave of noise lies within ±kNoiseBound of its amplitude, and
//     changes by at most kNoiseSlope of it per wavelength (a unit of its
//     lattice): it is taken at the middles of the chunk's triangles four
//     depths finer, and widened by as much as it can change from them.
//     Where the chunk may be in the mountains, its ridges and its scale
//     are bounded from those of the noise and from what the share of
//     mountain may be over the chunk (linear as the plates' relief).
//   * the waters near the chunk widen them by how low they cut and how high
//     they raise the ground or their water (DeepWaters::range()).
//
// Caves (DeepCaveParams). Under dry ground, in some regions, tunnels wind
// through the rock: the cells near where two fields of noise are both 0 (the
// line where their zero surfaces meet), wider where a third is high. They are
// air, from under a roof of rock down to some depth, but where the ground
// opens into them (entrances). The fields are taken at the points of a cubic
// lattice kCaveStepM apart, the same for the whole ball, and interpolated
// within each cube, so a cell needs no noise of its own and a chunk only
// some hundreds of points; a cube whose corners are all far from a tunnel
// holds none, so its cells are not looked at. A chunk with caves takes
// some 13 ms with its halo, against 7 without.
// Coarse levels have none: a tunnel is a few
// cells wide only at the finest levels (cells up to kCaveCellM thick), and
// under the ground, out of the eye's way. So a chunk of a coarse level, or out
// of the regions, or under their depth, is still known to be all rock.
//
// What stands on the ground (DeepCover: trees, stones), if anything, is laid
// over it, in the air alone, as cells of its own. Its pieces are grown once
// for each level and kept, for the chunks and the single cells that look at
// them; the bounds go up by as high as they may stand.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/deep_mesh.hpp"
#include "sphorex/deep_view.hpp"
#include "sphorex/terrain/deep_cover.hpp"
#include "sphorex/terrain/deep_valleys.hpp"
#include "sphorex/terrain/deep_waters.hpp"
#include "sphorex/terrain/noise.hpp"
#include "sphorex/terrain/tectonics.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::terrain {

/// What a cell of a DeepTerrain holds (ChunkCells' bytes). The first three
/// are the bulk of the ball; those to Silt lie over the rock at the top of the
/// ground (DeepSurface), and the rest stand on it. The numbers are kept in the edits: new ones go last.
enum class DeepMaterial : std::uint8_t {
    Air,
    Water,
    Rock,
    Soil,      ///< under the plants
    Sand,      ///< beaches, deserts, shallow sea floors
    Grass,     ///< grasslands
    DryGrass,  ///< savannas and steppes
    Forest,    ///< the floor of a temperate forest
    Jungle,    ///< the floor of a tropical forest
    Taiga,     ///< the floor of a cold forest
    Tundra,    ///< moss and low shrubs
    Snow,      ///< where it never thaws
    Ice,       ///< ice sheets
    Silt,      ///< deep sea floors
    // What stands on the ground (procgen/ground_pieces.hpp).
    Bark,         ///< trunks and branches
    PaleBark,     ///< of birches and the giants of the tropics
    Leaves,       ///< of oaks
    JungleLeaves, ///< of the trees of the tropical forest
    DryLeaves,    ///< of acacias and dry bushes
    Needles,      ///< of spruces
    Shrub,        ///< low woody plants
    Cactus,       ///< their stems
    Moss,         ///< over stones and logs
    Sandstone,    ///< of arches and spires
    Clay,         ///< of termites' mounds
    GiantLeaves,  ///< of the giants of the tropics
    PalmLeaves,
    BirchLeaves,
    BaobabLeaves,
    BushLeaves,
    BanyanLeaves,
    Blossom,      ///< of the flowering trees of the tropics
    CecropiaLeaves,
    FernFronds,   ///< of tree ferns
    BeechLeaves,
    PoplarLeaves,
    PineNeedles,
    LarchNeedles,
    OliveLeaves,
    WillowLeaves,
    MangroveLeaves,
    MountainPineNeedles,
};
inline constexpr std::size_t kDeepMaterialCount = 42;
[[nodiscard]] const char* to_string(DeepMaterial material);

/// What lies over the rock at the top of a place's ground.
struct GroundLayers {
    /// The topmost cell of ground of each column, at every level: as the
    /// cells grow coarser, the ground keeps its colour.
    DeepMaterial top = DeepMaterial::Rock;
    /// Under it, this deep (m), then rock.
    DeepMaterial under = DeepMaterial::Rock;
    double under_m = 0.0;

    friend bool operator==(const GroundLayers&, const GroundLayers&) = default;
};

/// What the top of the ground is made of, place by place: from the climate
/// and the biomes in procgen (biome_surface()), or anything else. Its
/// functions may be called from several threads.
class DeepSurface {
public:
    virtual ~DeepSurface() = default;
    /// At a unit direction whose ground is `elevation_m` over the sea level
    /// (under 0: the sea floor) and faces `normal` (a unit vector; `dir` for
    /// level ground).
    [[nodiscard]] virtual GroundLayers layers(const Vec3& dir, double elevation_m, const Vec3& normal) const = 0;
    /// The most under_m that layers() gives, for the bounds of the chunks:
    /// a chunk is all rock only under the skin, and the layers are asked
    /// for only where a cell lies within it, so a surface costs some 7% more
    /// (8.7 ms a chunk with its halo, against 8.2).
    [[nodiscard]] virtual double max_under_m() const = 0;
    /// What it is and from what, in a line, for DeepEdits' ball.info: edits
    /// made over one surface are not for another.
    [[nodiscard]] virtual std::string name() const = 0;
};

/// The caves under the ground (see the top of this header).
struct DeepCaveParams {
    /// Under the ground at most this deep (m); 0: no caves.
    double depth_m = 120.0;
    /// The wavelength of the fields whose zeros the tunnels follow (m), and
    /// how far from them a tunnel reaches, in their units (a tunnel is some
    /// radius·wavelength wide).
    double wavelength_m = 80.0;
    double radius = 0.045;
    /// How much wider the chambers are, where the third field is high.
    double chambers = 2.0;
    /// The regions with caves: where a field this long (m) is over the
    /// threshold (of [-1, 1]).
    double region_wavelength_m = 3'000.0;
    double region_threshold = 0.05;
    /// The rock over a tunnel at least this thick (m), but at the entrances:
    /// where a field this long (m) is over its threshold.
    double roof_m = 8.0;
    double entrance_wavelength_m = 250.0;
    double entrance_threshold = 0.45;

    friend bool operator==(const DeepCaveParams&, const DeepCaveParams&) = default;
};

/// The mountains: where convergent boundaries raise the plates, a higher and
/// ridged detail (see the top of this header).
struct DeepMountainParams {
    /// Where a convergent boundary raises the plates this much (km) or more,
    /// the ground is all mountain; less, partly, from none at 0. > 0.
    double uplift_km = 2.0;
    /// The detail is this many times as high there (1: no higher). ≥ 0.
    double amplitude = 7.0;
    /// And each octave there this many times as high as the one before
    /// (as detail_gain elsewhere; higher: rougher, steeper). In [0, 1).
    double gain = 0.70;
    /// But the octaves shorter than this (m) fall by fine_gain instead: so
    /// the ranges and their peaks are rough, and the ground under the feet
    /// no steeper than a slope of rock. > 0.
    double fine_wavelength_m = 1'000.0;
    /// In [0, 1). Under 0.5 the short waves are less steep than the long.
    /// With `gain` for all the octaves, down to the metre, the ground would
    /// be a field of spikes: its slopes over 1 m some 76° (a tenth over
    /// 85°). With 0.40 they are about as steep at every scale: along any one
    /// direction, over 1 m some 17° (a tenth over 38°, a hundredth over 51°),
    /// over 30 m 16° (36°, 49°), over 300 m 13° (30°, 42°), against 5°, 2.4°
    /// and 1.3° out of the mountains. Down the steepest way, over 30 m they
    /// are some 27°, as in the Earth's young ranges.
    double fine_gain = 0.40;
    /// The share of each octave there that is ridged (0..1; 0: none).
    double ridges = 0.75;

    friend bool operator==(const DeepMountainParams&, const DeepMountainParams&) = default;
};

/// The regions out of the mountains: plains, hills and old massifs (see the
/// top of this header). `plains` 1 and `massifs` 0: hills everywhere.
struct DeepRegionParams {
    /// The longest wave of the field that tells them apart (km). > 0.
    double wavelength_km = 2'000.0;
    /// The detail is this many times as high in the plains. In (0, 1].
    double plains = 0.1;
    /// A massif is this much of a mountain (DeepMountainParams). In [0, 1].
    double massifs = 0.45;

    friend bool operator==(const DeepRegionParams&, const DeepRegionParams&) = default;
};

struct DeepTerrainParams {
    /// The plates. planet_radius_km is the radius of the sea level.
    TectonicParams tectonics;
    /// Spacing of the samples of the plates' relief.
    double tectonic_spacing_km = 15.0;
    /// The longest wave of the detail, and its amplitude.
    double detail_wavelength_m = 50'000.0;
    double detail_amplitude_m = 400.0;
    /// Amplitude of each octave over the one before (each half as long).
    double detail_gain = 0.6;
    DeepMountainParams mountains;
    DeepRegionParams regions;
    /// Where the sea stands on the plates' relief (m): the elevations of the
    /// ground are given over it, and the sea is still the sphere of
    /// planet_radius_km. So the same plates can be under any sea.
    double sea_level_m = 0.0;
    /// The plates' relief is clamped to these (m, on the plates' relief as
    /// sea_level_m), as VoxelTerrain clamps it to a fixed range.
    double lowest_relief_m = -std::numeric_limits<double>::infinity();
    double highest_relief_m = std::numeric_limits<double>::infinity();
    DeepCaveParams caves;

    friend bool operator==(const DeepTerrainParams&, const DeepTerrainParams&) = default;
};

/// The parameters of a DeepTerrain of the same planet as a VoxelPlanet of
/// these plates (whose planet_radius_km it must have): the sea where the
/// planet has it (VoxelPlanet::sea_level_km(), on a shell boundary of its
/// grid) and, unless its terrain fits the range of the relief, the relief
/// clamped to its range. The detail and the spacing of the samples are left
/// as they are by default.
[[nodiscard]] DeepTerrainParams deep_terrain_params(const TectonicParams& tectonics, const VoxelPlanet& planet);

/// What each DeepMaterial is to the eye: air empty, water translucent, the
/// rest (and any other byte) opaque.
[[nodiscard]] ContentKinds deep_material_kinds() noexcept;

/// The ground of a DeepBall (see the top of this header).
class DeepTerrain {
public:
    /// The ball must reach over the sea level. Without a surface, the ground
    /// is rock to its top; without waters, the only water is the sea's.
    /// Throws std::invalid_argument for invalid parameters.
    DeepTerrain(DeepBall ball, const DeepTerrainParams& params, std::shared_ptr<const DeepSurface> surface = {},
                std::shared_ptr<const DeepWaters> waters = {}, std::shared_ptr<const DeepCover> cover = {},
                std::shared_ptr<const DeepValleys> valleys = {});

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }
    [[nodiscard]] const DeepTerrainParams& params() const noexcept { return params_; }
    [[nodiscard]] const TectonicPlanet& tectonics() const noexcept { return tectonics_; }
    /// The top of the ground (null: rock).
    [[nodiscard]] const std::shared_ptr<const DeepSurface>& surface() const noexcept { return surface_; }
    /// The rivers and lakes (null: none).
    [[nodiscard]] const std::shared_ptr<const DeepWaters>& waters() const noexcept { return waters_; }
    /// What stands on the ground (null: nothing). elevation() is without it.
    [[nodiscard]] const std::shared_ptr<const DeepCover>& cover() const noexcept { return cover_; }
    /// The valleys (null: none).
    [[nodiscard]] const std::shared_ptr<const DeepValleys>& valleys() const noexcept { return valleys_; }
    /// The elevation (m) at some directions with only the waves of the detail
    /// at least `shortest_m` long, without valleys or waters, into `out` (as
    /// many): what the valleys are cut into.
    void long_waves(std::span<const Vec3> dirs, double shortest_m, std::span<double> out) const;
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
    [[nodiscard]] double sea_radius() const noexcept { return sea_radius_; }
    /// Depth of the triangles the plates are sampled at.
    [[nodiscard]] int tectonic_depth() const noexcept { return tectonic_depth_; }
    /// What the plates' relief may reach, from its parameters (m).
    [[nodiscard]] std::pair<double, double> tectonic_range_m() const noexcept { return tectonic_range_; }
    /// Octaves of detail at a level: those at least twice as long as its
    /// cells. Throws std::invalid_argument unless 0 ≤ level ≤ kMaxChunkLevel.
    [[nodiscard]] int detail_octaves(int level) const;
    /// Caves are only in cells this thick at most (m): of the finest levels.
    static constexpr double kCaveCellM = 2.0;
    /// In cells this thick or more (m), the sea keeps a cell over its floor
    /// (at()): of the coarse levels only, seen from far.
    static constexpr double kSeaCellM = 4.0;
    /// The caves' fields are taken at the points of a cubic lattice this far
    /// apart (m), and interpolated within each cube.
    static constexpr double kCaveStepM = 8.0;
    /// The coarsest level with caves (-1: none).
    [[nodiscard]] int cave_level() const noexcept { return cave_level_; }
    /// Whether the cave regions reach any point of a triangle (never wrong
    /// when they do).
    [[nodiscard]] bool caves_may_reach(const SphericalTri& tri) const;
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
    /// What every cell of a chunk holds, if elevation_range() tells: rock if
    /// the ground is over its top everywhere, air or water if it is under its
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
    /// uniform_material() knows is not sampled.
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

private:
    /// The plates' relief (m), how much of a mountain the place is (0..1) and
    /// how high its detail is out of the mountains (1: in hills): at a vertex of the triangles of tectonic_depth(), or interpolated
    /// within one.
    struct PlateValue {
        double relief = 0.0;
        double mountain = 0.0;
        double height = 1.0;
    };
    /// The plates' values at the vertices of the triangles of
    /// tectonic_depth() under or over a triangle, keyed by their bits.
    struct VertexKey {
        std::uint64_t x, y, z;
        friend bool operator==(const VertexKey&, const VertexKey&) = default;
    };
    struct VertexHash {
        std::size_t operator()(const VertexKey& k) const noexcept;
    };
    using VertexValues = std::unordered_map<VertexKey, PlateValue, VertexHash>;
    /// A cube of the caves' lattice, by its corner below.
    using Cube = std::array<std::int64_t, 3>;
    /// The caves' fields at the points of their lattice in a box of kSide
    /// on a side around the first asked for (those of a chunk), found once.
    struct CaveLattice {
        static constexpr std::int64_t kSide = 24;
        /// Places the box around a cube, if it is not yet.
        void place(const Cube& cube);
        /// The index of a cube in `cubes` (and of its corner below in
        /// `fields`); -1 unless all its corners are in the box.
        [[nodiscard]] std::ptrdiff_t cube_at(const Cube& cube) const;
        bool placed = false;
        std::array<std::int64_t, 3> origin{};
        std::vector<Vec3> fields;
        std::vector<bool> known;
        /// Of the cube at each point (its corner below): 0 not known yet, 1
        /// no tunnel in it as wide as any can be, 2 maybe.
        std::vector<std::uint8_t> cubes;
        NoiseCell region, entrance;  ///< of cave_region() and cave_entrance()
    };

    [[nodiscard]] PlateValue plate_value(const Vec3& vertex, VertexValues& values) const;
    /// The plates' values within a triangle of tectonic_depth(), from its
    /// values at the corners.
    [[nodiscard]] static PlateValue interpolate(const SphericalTri& tri, const std::array<PlateValue, 3>& at,
                                                const Vec3& dir);
    [[nodiscard]] PlateValue interpolate(const SphericalTri& tri, const Vec3& dir, VertexValues& values) const;
    /// The triangle of tectonic_depth() that holds a direction, under `from`
    /// (a triangle of depth `depth`, which holds it).
    [[nodiscard]] SphericalTri tectonic_triangle(SphericalTri from, int depth, const Vec3& dir) const;
    /// How many times as high octave k of the detail is as octave k − 1,
    /// where the place is `mountain` of a mountain.
    [[nodiscard]] double gain_to(int k, double mountain) const;
    /// How many times as high the whole detail is in a place.
    [[nodiscard]] double detail_scale(double mountain, double height) const;
    /// Each octave's cell of the detail's lattice, in its lane, kept from
    /// one column of a chunk to the next near it: the long octaves are
    /// hashed once for many columns, and a chunk of level 0 takes 30% less.
    /// The cells of the gullies' lattices go with them.
    struct DetailCells {
        NoiseCells noise;
        DeepValleys::Cells gullies;
    };
    /// All the detail, and that of its octaves from `short_from_` on.
    struct Detail {
        double all = 0.0;
        double shorter = 0.0;
    };
    /// The detail at a direction, with its octaves, where the plates' values
    /// are `plates` (the same, to the bit, keeping their cells in `cells`, if
    /// given).
    [[nodiscard]] Detail detail(const Vec3& dir, int octaves, const PlateValue& plates,
                                DetailCells* cells = nullptr) const;
    /// The ground without waters: the plates' relief and the detail, or the
    /// valleys and their gullies.
    [[nodiscard]] double dry_ground(const Vec3& dir, const PlateValue& plates, int level, int octaves,
                                    DetailCells* cells) const;
    /// How much of the short waves is left over the valleys.
    [[nodiscard]] double short_share(double mountain) const;
    /// The middles of a triangle's parts `depth` depths finer, and the most
    /// any point of a part is from its middle (rad).
    struct Middles {
        std::vector<Vec3> points;
        double reach = 0.0;
    };
    [[nodiscard]] static Middles middles_of(const SphericalTri& tri, int depth);
    /// Bounds of the ground over a chunk with the valleys, from those without
    /// them (`low`, `high`), of the short waves of its detail and of its
    /// shares of mountain.
    void valleys_range(const ChunkBounds& bounds, std::pair<double, double> shorter,
                       std::pair<double, double> mountain, double& low, double& high) const;

    /// The caves in a column, found as the cells of the column ask (cave()).
    struct CaveColumn {
        /// How wide the tunnels are (of DeepCaveParams::radius, for the
        /// region and the entrances), once known; 0: none, under water or
        /// out of the regions.
        double region = 0.0;
        double entrance = 0.0;
        bool known = false;
        /// The fields at the lattice's points, shared by the columns near
        /// each other (null: taken anew), and at the corners of the last cube
        /// a cell of the column was in.
        CaveLattice* lattice = nullptr;
        Cube cube{std::numeric_limits<std::int64_t>::min(), 0, 0};
        std::array<Vec3, 8> corners{};
        bool solid_cube = false;  ///< no tunnel anywhere in that cube
        /// The radii of the column well within that cube (a little less
        /// than it holds, so that a point between them is in it, rounded).
        double cube_low = 0.0;
        double cube_high = -1.0;
        Vec3 inverse;  ///< kCaveStepM over each coordinate of the direction (0 for 0)
        bool inverse_known = false;
        /// Makes `at` the cube, and finds where the column towards `dir`
        /// crosses it.
        void cross(const Cube& at, const Vec3& dir);
    };
    /// The ground of a column: its radius, and what lies at its top, found
    /// only when a cell near it needs it. A column's is that of its corners
    /// (column_over()); a corner's is the ground there.
    struct Ground {
        double radius = 0.0;
        double water = 0.0;  ///< radius of the water's surface: the sea's or higher
        std::array<double, 3> corners{};  ///< of a column: the ground's radius at its corners a, b, c
        std::array<double, 3> waters{};   ///< and the water's
        std::array<double, 3> damps{};    ///< and how damp a water near keeps it (DeepWaters::Shape::damp)
        double damp = 0.0;                ///< of a column: the mean of its corners'
        double river = -1.0;              ///< how deep a river is as it is (DeepWaters::Shape::river_m); the most at a column's corners
        double still = 0.0;               ///< of a column all in a lake: its level's radius; else 0
        Vec3 dir;
        Vec3 normal;  ///< of a column: where the plane through its corners' ground faces
        GroundLayers layers;
        bool known = false;
        CaveColumn cave;
    };
    /// The triangles along the last bisection path walked, from its base
    /// triangle: walking a path near it bisects only where they part.
    struct Walk {
        int base = -1;
        int depth = 0;
        std::uint64_t path = 0;
        std::vector<SphericalTri> tris;  ///< at each depth up to `depth`
        DetailCells cells;               ///< of the detail, at the last column
    };
    static const SphericalTri& walk_to(Walk& walk, int base, int depth, std::uint64_t path);
    /// The cell of a level in a chunk's first shell holding the direction
    /// `dir`, found as DeepBall::locate() does, and its column's triangle.
    [[nodiscard]] std::pair<ChunkCell, SphericalTri> column_at(const Vec3& dir, const ChunkKey& like,
                                                               std::uint32_t shell) const;
    /// The ground in a cell's column.
    [[nodiscard]] Ground ground(const ChunkCell& cell, VertexValues& values, Walk& walk) const;
    /// The ground at a corner of a column towards `dir`, at a level with
    /// `octaves` of detail, as elevation() and water_level() give it (`near`:
    /// the waters that may change it): a function of the direction alone,
    /// so the columns and the chunks that share a corner agree on it.
    [[nodiscard]] Ground corner_ground(const Vec3& dir, int level, int octaves, VertexValues& values,
                                       std::span<const std::uint32_t> near, DetailCells* cells = nullptr,
                                       DeepWaters::WarpCells* warp_cells = nullptr) const;
    /// As corner_ground(), with the plates' values there known.
    [[nodiscard]] Ground corner_ground(const Vec3& dir, const PlateValue& plates, int level, int octaves,
                                       std::span<const std::uint32_t> near, DetailCells* cells,
                                       DeepWaters::WarpCells* warp_cells) const;
    /// The plates' values at a direction, in the triangle of tectonic_depth()
    /// walked to from its base triangle: a function of the direction alone.
    [[nodiscard]] PlateValue plates_at(const Vec3& dir, VertexValues& values) const;
    /// The ground of a column from that at its corners: as
    /// high as the highest, so that a cell is of the ground where any of its
    /// corners is under it (its shape lowers the others), its water as low
    /// as the lowest.
    [[nodiscard]] Ground column_over(const SphericalTri& column, const std::array<double, 3>& radius,
                                     const std::array<double, 3>& water, const std::array<double, 3>& damp,
                                     const std::array<double, 3>& river) const;
    /// The level's radius of a lake all of a column's corners are in, from
    /// the water at them; 0 for none.
    [[nodiscard]] double still_over(const std::array<double, 3>& water) const;
    /// The shape of a cell whose middle is at a radius over a column's
    /// ground, holding `holds`: its top lowered at the corners whose ground
    /// is not over its middle, if it is of the ground.
    [[nodiscard]] static CellShape shape_at(double middle, const Ground& ground, DeepMaterial holds);
    [[nodiscard]] std::pair<DeepMaterial, CellShape> value(const ChunkCell& cell, VertexValues& values, Walk& walk,
                                                           CaveLattice& lattice) const;

    [[nodiscard]] ChunkCells generate(const ChunkGeometry& geometry, ChunkHalo* halo) const;
    struct ChunkWork;
    struct ColumnTile;

    /// The bare ground for the cover to look at.
    class Probe;
    /// A piece of the cover in a level's cells, sorted (CoverCell); never
    /// one without cells.
    struct Piece {
        std::vector<CoverCell> cells;
        Vec3 foot;
        double reach2 = 0.0;    ///< its columns' middles are within this of the foot, on the unit sphere, squared
        double highest = 0.0;  ///< its top's radius
    };
    struct PieceKey {
        std::uint64_t path;
        std::uint8_t base, depth, level;
        friend bool operator==(const PieceKey&, const PieceKey&) = default;
    };
    struct PieceHash {
        std::size_t operator()(const PieceKey& k) const noexcept;
    };
    using Pieces = std::vector<std::shared_ptr<const Piece>>;
    /// The piece at a place, grown or as kept; null for none.
    [[nodiscard]] std::shared_ptr<const Piece> piece_at(const CoverPlace& place, int level, Probe& probe) const;
    /// The crown at a corner of the columns of a level of the canopy: how
    /// many cells high, and of what.
    struct Crown {
        std::uint8_t cells = 0;
        DeepMaterial material = DeepMaterial::Air;
    };
    [[nodiscard]] Crown crown_at(const Vec3& corner, double radius, double water, double damp, int level) const;
    /// Does the cover fill a cell over a column's ground: of air, and no
    /// higher over it than it may stand (`limit`: cover_limit())?
    [[nodiscard]] double cover_limit(const Ground& ground) const;
    [[nodiscard]] bool takes_cover(double middle, double thick, Ground& ground, double limit) const;
    /// What the crowns at a column's corners put in a cell of it.
    [[nodiscard]] static std::optional<std::pair<DeepMaterial, CellShape>> under_crowns(
        const std::array<Crown, 3>& crowns, double middle, double thick, const Ground& ground);
    /// Lays the pieces, or the crowns, over a column across a chunk's edge.
    void cover_across(const ChunkGeometry& geometry, const ChunkCell& across, const SphericalTri& tri, Ground& ground,
                      const Pieces& pieces, std::uint8_t* out, CellShape* shapes, double over, double over_m,
                      std::uint8_t* rest) const;
    /// And over the columns of a chunk, and those of its halo over and
    /// under it.
    void cover_chunk(const ChunkGeometry& geometry, const ColumnTile& tile, const Pieces& pieces, ChunkCells& out,
                     ChunkHalo* halo) const;
    /// The ground of a tile's column.
    [[nodiscard]] Ground tile_ground(const ColumnTile& tile, const ChunkTopology& topology, std::uint32_t column) const;
    /// What is in a cell `thick` thick (as it is: by the centre, thinner than
    /// its level's) whose middle is at a radius over a ground: the topmost
    /// cell of ground the top layer, then the one under it, then rock; over
    /// the ground water under the sea level or wholly under a river's or a
    /// lake's, air above.
    /// `caves`: of a level with them.
    [[nodiscard]] DeepMaterial at(double radius, Ground& ground, double thick, bool caves) const {
        // The level of the sea, or in all the cells but the finest the lake's.
        const double level = ground.still > 0.0 && levelled(thick) ? ground.still : sea_radius_;
        // Over a sea floor, the coarse cell under the sea level whose middle
        // is the highest is water, however little of it the sea fills (see
        // the top of this header).
        if (thick >= kSeaCellM && ground.radius < level && radius < level && radius + thick >= level) {
            return DeepMaterial::Water;
        }
        if (radius >= ground.radius) {
            if (radius < level) return DeepMaterial::Water;
            return radius + 0.5 * thick <= ground.water ? DeepMaterial::Water : DeepMaterial::Air;
        }
        const double depth = ground.radius - radius;
        if (caves && depth < params_.caves.depth_m && cave(radius, depth, ground)) return DeepMaterial::Air;
        if (!surface_) return DeepMaterial::Rock;
        if (depth >= thick + max_under_) return DeepMaterial::Rock;
        if (!ground.known) {
            // Under water, how deep (the floor of the sea, a river or a lake).
            // A river's as it is, however deep a coarse cell makes it.
            const double under = ground.river < 0.0 ? ground.radius - ground.water
                                                    : std::max(ground.radius - ground.water, -ground.river);
            ground.layers =
                surface_->layers(ground.dir, ground.radius < ground.water ? under : ground.radius - sea_radius_,
                                  ground.normal);
            ground.known = true;
        }
        if (depth < thick) {
            if (cover_ && thick > DeepCover::kCanopyM && ground.water <= ground.radius) {
                return cover_->far_top(ground.dir, ground.radius - sea_radius_, ground.damp, ground.layers.top);
            }
            return ground.layers.top;
        }
        return depth < thick + ground.layers.under_m ? ground.layers.under : DeepMaterial::Rock;
    }
    /// Whether lakes keep their level in cells `thick` thick, as the sea
    /// does: in all but the finest, which hold only what is wholly under it.
    [[nodiscard]] bool levelled(double thick) const { return thick > 1.5 * ball_.shell_thickness(); }
    /// Whether a point of a column, `depth` under its ground, is in a cave.
    [[nodiscard]] bool cave(double radius, double depth, Ground& ground) const;
    /// Moves a column's cave to another cube: its corners (from the lattice,
    /// if the cube is in its box), and whether it may hold a tunnel.
    void enter_cube(Ground& ground, const Cube& cube) const;
    /// The fields at the corners of a cube: from a lattice whose box holds
    /// it, or taken anew (null).
    void cube_corners(const Cube& cube, CaveLattice* lattice, std::array<Vec3, 8>& corners) const;
    /// Whether a column may have caves (in a region, under dry ground): at()
    /// of a level with them gives the same as without them where it has not.
    [[nodiscard]] bool may_cave(Ground& ground) const;
    /// The caves' fields at a point of their lattice.
    [[nodiscard]] Vec3 cave_fields(std::int64_t i, std::int64_t j, std::int64_t k) const;
    /// The cave regions' field and the entrances' at a direction.
    [[nodiscard]] double cave_region(const Vec3& dir, NoiseCell* cell = nullptr) const;
    [[nodiscard]] double cave_entrance(const Vec3& dir, NoiseCell* cell = nullptr) const;
    /// Thickness of the cells of a level.
    [[nodiscard]] double thickness(int level) const { return std::ldexp(ball_.shell_thickness(), level); }
    /// generate()'s passes: what a column's cells hold and their shapes
    /// (from `out` and `shapes`, `stride` apart), and the halo across the
    /// chunk's edges.
    void column_cells(const ChunkGeometry& geometry, Ground& ground, bool caves, std::uint8_t* out,
                      CellShape* shapes, std::size_t stride) const;
    void halo_across(ChunkWork& work, const ColumnTile& tile, const Pieces& pieces, ChunkHalo& halo) const;
    /// The lakes at a chunk's corners, for its mesh, if it or the cells across
    /// its edges hold any water, in a level that keeps their level.
    void halo_still(const ChunkKey& key, const ColumnTile& tile, const ChunkCells& cells, ChunkHalo& halo) const;
    /// How deep the rivers' beds are drawn at a chunk's corners, for its mesh,
    /// in the same levels.
    void halo_beds(const ChunkGeometry& geometry, const ColumnTile& tile, ChunkHalo& halo) const;
    /// The ground of a column towards `dir`, `elevation_m` high before the
    /// waters in `near` (for a cap holding it) change it, at a level.
    [[nodiscard]] Ground ground_of(const Vec3& dir, double elevation_m, int level,
                                   std::span<const std::uint32_t> near,
                                   DeepWaters::WarpCells* warp_cells = nullptr) const;
    /// The ground of a column towards `dir` at a level, as the waters leave
    /// it: what elevation() and water_level() give.
    [[nodiscard]] Ground plain_ground(const Vec3& dir, int level) const;
    /// The waters that may change a point, at a level.
    [[nodiscard]] std::vector<std::uint32_t> waters_near(const Vec3& dir, int level) const;

    DeepBall ball_;
    DeepTerrainParams params_;
    TectonicPlanet tectonics_;
    GradientNoise noise_;
    GradientNoise cave_x_, cave_y_, cave_z_;  ///< the tunnels' fields, and the chambers'
    GradientNoise cave_regions_;
    GradientNoise regions_;  ///< of the plains, the hills and the massifs
    int cave_level_ = -1;
    double planet_radius_ = 0.0;  ///< m
    double sea_radius_ = 0.0;     ///< m
    /// A boundary of the layers of the chunks at the sea level, of every
    /// level, over it (m): DeepWaters::shape()'s.
    double layers_from_m_ = std::numeric_limits<double>::quiet_NaN();
    std::shared_ptr<const DeepSurface> surface_;
    std::shared_ptr<const DeepWaters> waters_;
    std::vector<double> lake_levels_;  ///< radii of the lakes' surfaces, increasing
    std::shared_ptr<const DeepCover> cover_;
    std::shared_ptr<const DeepValleys> valleys_;
    int piece_level_ = -1;   ///< the coarsest level of the cover's pieces,
    int canopy_level_ = -1;  ///< and of its canopy
    /// The pieces grown last, and those before them: once kPieceCells are
    /// kept (some 100 MB), the older half goes.
    static constexpr std::size_t kPieceCells = 4'000'000;
    static constexpr std::size_t kPiecePlaces = 400'000;
    using PieceMap = std::unordered_map<PieceKey, std::shared_ptr<const Piece>, PieceHash>;
    mutable std::mutex pieces_mutex_;
    mutable PieceMap pieces_, older_pieces_;
    mutable std::size_t piece_cells_ = 0;
    double max_under_ = 0.0;  ///< the surface's max_under_m()
    int tectonic_depth_ = 0;
    std::pair<double, double> tectonic_range_;
    int short_from_ = 0;   ///< the first octave of the detail that is not of the valleys' long waves
    int fine_octave_ = 0;  ///< the first octave of the detail shorter than mountains.fine_wavelength_m
    mutable std::mutex classified_mutex_;
    mutable std::unordered_map<ChunkKey, ChunkFill> classified_;
    /// The ground of the columns of a chunk's footprint (its key with group
    /// 0): the same for every chunk of the stack over it, so made once for
    /// them all (column_tile()). The last kTiles made are kept. With them,
    /// and a chunk over all of its columns' ground and water taken for air
    /// without a cell sampled, a chunk took 3.0 ms rather than 5.4 flying
    /// at 150 m/s, and the workers some 20% less time in all.
    struct ColumnTile {
        std::vector<double> radius, water;  ///< of each column (column_over())
        std::vector<Vec3> dir, normal;
        /// The ground and the water at the columns' corners
        /// (ChunkTopology::corners).
        std::vector<double> corner_radius, corner_water, corner_damp, corner_river;
        double highest = 0.0;  ///< of the radii and the waters' surfaces
        /// The places near it with a piece, or the crowns at its corners, and
        /// the radius of the top of them all (0: none).
        std::vector<CoverPlace> places;
        std::vector<Crown> crowns;
        double cover_highest = 0.0;
    };
    static constexpr std::size_t kTiles = 1024;
    [[nodiscard]] std::shared_ptr<const ColumnTile> column_tile(ChunkWork& work) const;
    mutable std::mutex tiles_mutex_;
    mutable std::unordered_map<ChunkKey, std::shared_ptr<const ColumnTile>> tiles_;
    mutable std::vector<ChunkKey> tile_order_;  ///< a ring: the oldest at tile_next_ once full
    mutable std::size_t tile_next_ = 0;
};

}  // namespace sphorex::terrain
