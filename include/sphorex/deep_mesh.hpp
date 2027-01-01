// Sphorex — the faces of a chunk of a DeepBall: only those between cells of
// different contents, relative to the chunk, ready for the GPU.
//
// What a byte of contents is to the eye is a ContentKind: empty (air),
// translucent (water) or opaque (rock). A face stands between two cells whose contents differ, unless both
// are empty or both opaque (as rock under soil: nothing would
// see it), and belongs to the stronger one (opaque over
// translucent over empty, then the higher byte): it faces
// the other cell and carries the stronger one's contents. Opaque faces and
// translucent ones are in separate lists, as translucent ones are drawn
// after the others, from both sides, blended.
//
// Halo. A chunk is meshed alone, from its cells and those around it of the
// same level (ChunkHalo): the cells over and under each column and the
// columns across its edges. On the chunk's boundary a face is made by the
// chunk of the stronger cell, and, when it is opaque, also by the other's:
// a chunk that is not drawn as it is all one content (ChunkFill::Uniform)
// leaves no hole in its neighbours. Translucent faces are made by their own
// chunk only, so that none is blended twice.
//
// Skirts. Next to a chunk of another level the ground may lie a little
// higher or lower: along the edges of the chunk, under each opaque cell of
// the ground (opaque, under one that is not) that has an opaque cell across,
// a wall goes down skirt_cells cells, and covers the gap. It is of the top
// cell's contents and its normals point straight up, as the top's do: seen
// aslant it looks as that ground, not as a wall along the chunk's edge. The
// normal of each of its vertices is 1 / (1 + k) long, k cells under the top
// (ChunkVertex), for what is drawn by the height to
// go by the top's.
//
// Leaves. A crown is no ground: a skirt under its leaves, lit as a top, shines
// in its shade. Theirs (ChunkMeshOptions::leaves) have none; where a chunk's
// edge cuts through them it closes itself with a face as any other, though
// the cell across is opaque: the crown of another level may be hollow there.
//
// Steps. Where translucent cells (clouds) of chunks of different levels meet
// at other heights, the walls of the step between them (ChunkHalo::steps)
// are lit as tops too, their normals straight up and of unit length: seen
// from over the layer they look as it does, not as a line along the edge.
//
// The sea. Its top lies on the boundary of the layers nearest to its level,
// half a cell over or under it at most: in chunks of different levels, at
// different heights, and the eye would see through the step between them
// the floor, as a dark line along the limb from orbit.
// Given the sea's radius (ChunkMeshOptions), the vertices of the
// translucent faces within half a cell of it are moved onto its top
// (sea_top, or the radius itself), in chunks of cells at least sea_cell_m
// thick. With sea_top the boundary of the finest cells where their sea
// keeps its top, chunks of all levels put it there, the finest as they
// are: next to each other none shows the floor through a step, as a line
// of the floor's colour along their edge, which is seen from metres up.
// So do the tops of the cells of its ice (ChunkMeshOptions::sea_ice).
// A lake's top does the same: the halo says which corners of the columns are
// of standing water, at what level and where its top goes (StillWater).
// So does a river's, corner by corner, as it falls: else, where chunks of two
// levels meet, the tops overlap in a strip whose water is drawn twice, a dark
// line across the river (or, seen from the other side, leave a gap).
//
// Rivers' beds. A coarse level makes a river's bed two of its cells deep, for
// its water to fill some. Drawn there it would look the darker the farther,
// the water taking more of the light, with a line across it where the level
// changes. So its faces are drawn as deep as the river is (RiverBed), facing
// up; the skirts along the chunk's edges stay as they are.
//
// Rivers' flow. The normals of the tops of a river's water, else straight up,
// lean down the river, by kFlowLean for each metre a second it runs
// (RiverFlow), so that who draws them can have the water run.
//
// Order. In each list the faces over the cells (caps whose fronts face away
// from the planet's centre) go first, then those under them, then the
// walls (ChunkMesh::Caps): an eye under all of a chunk's vertices sees none
// of those over, one over all of them none of those under, and a renderer
// may leave them out by ranges of indices. The opaque walls go in groups by
// the way they face (ChunkMesh::opaque_walls), so that it may leave out
// those that face away from the eye too; the translucent ones, blended in
// their order, stay as they were made. Each kind (and group) keeps the
// order the faces were made in.
//
// Shelter. Who meshes a chunk may say how high something stands over the
// ground of each column (ChunkMeshOptions::sheltered): the solid faces under
// it that look up, and the skirts that hang from them, carry their contents
// plus kShelteredMark, for the snow not to be drawn where it does not fall. In
// such a mesh, contents from kShelteredMark on, which would be taken for marked
// ones, are the last under it that is the same to the eye (ContentKind), or
// kShelteredMark - 1 if none is.
//
// Occlusion. In the corners of the ground less of the sky's light comes in.
// Each vertex of an opaque face tells how much of what is around it there is
// solid (ChunkVertex::occlusion()): of the other three cells that meet at its
// corner on the side the face looks to, how many, and all three if the two
// next to the face's own are, whatever lies behind them. So it is the same for
// all the faces in a plane around a corner, which share the vertex, and for
// those of the next chunk, whose halo holds the same cells (sides_above,
// sides_below and beyond, for those at the chunk's edges; without them what is
// there is taken as open). A skirt's are those of the top it hangs from. A
// face's two triangles part along the diagonal whose ends are the less
// occluded: else a dark corner would spread over it one way or the other by
// how it lies. The faces that only close the leaves at a chunk's edge, and
// the rivers' beds drawn over their cells, have none.
//
// Vertices. A wall's corner the same to the bit as another wall's (the
// next along the edge, or over or under it) is shared with it.
//
// Positions are floats relative to the chunk's origin (ChunkGeometry::
// origin), so that an eye anywhere on a planet draws them as they are, from
// the origin less its own place, taken in doubles.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <span>
#include <utility>
#include <vector>

namespace sphorex {

enum class ContentKind : std::uint8_t {
    Empty,
    Translucent,
    Opaque,
};
/// Has it faces among the opaque ones?
[[nodiscard]] constexpr bool is_solid(ContentKind kind) noexcept { return kind == ContentKind::Opaque; }

/// What each byte of contents is to the eye.
using ContentKinds = std::array<ContentKind, 256>;

/// What the contents of a sheltered face are marked with (see Shelter at the
/// top of this header), and how many contents, from 0, may be marked: so many
/// that the marked ones end at 255. The others are not.
inline constexpr std::uint8_t kShelteredMark = 168;
inline constexpr std::uint8_t kShelteredContents = 88;
static_assert(kShelteredMark + kShelteredContents == 256);

/// How the columns of a chunk meet, the same for every chunk whose columns
/// are as many depths finer than its quad (0 to kChunkColumnDepth, even).
struct ChunkTopology {
    /// The column across each edge of each column (the order of
    /// SphericalQuad::edge()), or -1 across the chunk's edge.
    std::vector<std::array<std::int32_t, 4>> neighbours;
    /// The columns' edges on the chunk's edge: (column, edge), in order (256
    /// of them for a chunk of 4 096 columns).
    std::vector<std::pair<std::uint32_t, std::uint8_t>> borders;
    /// The edges between two columns, once each: (column, edge, the other
    /// column), in order.
    std::vector<std::tuple<std::uint32_t, std::uint8_t, std::uint32_t>> inner;
    /// The corners of the columns, each once: the index of each column's
    /// four corners among them (4 225 of them for 4 096 columns).
    std::vector<std::array<std::uint32_t, 4>> corners;
    std::uint32_t corner_count = 0;
    /// The columns around each of those corners, in turn, as the chunk's
    /// columns lie: the one that has it as its corner 0, then 1, 2 and 3. One
    /// outside the chunk is columns + its border, or, if it only touches the
    /// chunk's corner k, columns + borders + k.
    std::vector<std::array<std::uint32_t, 4>> around;
};

/// The topology of a chunk with 2^column_depths columns. All are made at
/// the first call and kept.
/// Throws std::invalid_argument unless 0 ≤ column_depths ≤ kChunkColumnDepth
/// and it is even.
[[nodiscard]] const ChunkTopology& chunk_topology(int column_depths);

/// The cell of the same level across an edge of a column of a chunk, in its
/// first layer (the same shells as the chunk's first layer). Throws
/// std::invalid_argument unless the column and edge are in range.
[[nodiscard]] ChunkCell cell_across(const DeepBall& ball, const ChunkGeometry& geometry, std::uint32_t column,
                                    int edge);

/// The cell of the same level that only touches a chunk at its corner k (of
/// its quad), in its first layer; none where three chunks meet. Throws
/// std::invalid_argument unless 0 <= corner < 4.
[[nodiscard]] std::optional<ChunkCell> cell_beyond(const DeepBall& ball, const ChunkKey& key, int corner);

/// The chunks of the same level whose mesh depends on a cell: its own, first,
/// and those it touches, by a side, an edge or a corner (their halos hold it).
[[nodiscard]] std::vector<ChunkKey> chunks_touching(const DeepBall& ball, const ChunkCell& cell);

/// The cells of the same level next to a cell: across its four edges, in
/// their order, and,
/// where there is one, over and under it in its band.
[[nodiscard]] std::vector<ChunkCell> neighbour_cells(const DeepBall& ball, const ChunkCell& cell);

/// Water over the sea at some of the corners of a chunk's columns, a lake's
/// or a river's: the translucent faces there within half a cell of its level
/// are moved onto its top, as the sea's (see the top of this header).
struct StillWater {
    double level = 0.0;                  ///< radius of the water's surface
    double top = 0.0;                    ///< radius the chunks of all levels draw it at
    std::vector<std::uint16_t> corners;  ///< of chunk_topology(), increasing; empty for all of them
    /// Radius of its surface in the lowest of the columns around the corner,
    /// if under `level` (a river's, where it goes down a step): the faces
    /// from there up are moved. 0 for `level`.
    double lowest = 0.0;
};

/// A corner of a chunk's columns in a river whose bed the cells make deeper
/// than it is, so that it holds water: the ground there is drawn as deep as
/// it is.
struct RiverBed {
    std::uint16_t corner = 0;  ///< of chunk_topology()
    double lowest = 0.0;       ///< radius over which the ground there is of the bed
    double bed = 0.0;          ///< radius it is drawn at, if it is lower
};

/// How the water runs at a corner of a chunk's columns in a river.
struct RiverFlow {
    std::uint16_t corner = 0;  ///< of chunk_topology()
    Vec3 flow;                 ///< along the ground (m/s)
};
/// The tangent of how far the normal of a river's top leans for each m/s.
inline constexpr double kFlowLean = 1.0 / 3.0;

/// The contents of the cells around a chunk.
struct ChunkHalo {
    /// Over each column's last layer, by column; empty for nothing (no face).
    std::vector<std::uint8_t> above;
    /// Under each column's first layer, by column; empty for nothing.
    std::vector<std::uint8_t> below;
    /// The cell across each of chunk_topology()'s borders, in its first layer.
    std::vector<ChunkCell> across;
    /// Their contents: border × layers + layer.
    std::vector<std::uint8_t> sides;
    /// As sides, not 0 where a wall on the edge is a step between levels,
    /// lit as a top (see the top of this header); empty for none.
    std::vector<std::uint8_t> steps;
    /// The standing waters, none at a corner of another; empty for none.
    std::vector<StillWater> still{};
    /// The beds of rivers to draw higher than their cells; empty for none.
    std::vector<RiverBed> beds{};
    /// How the rivers run; empty for none.
    std::vector<RiverFlow> flows{};
    /// Over the last layer and under the first of each of `across`, for the
    /// occlusion (see the top of this header): by border; 0 where that is in a
    /// band of another depth. Empty for nothing.
    std::vector<std::uint8_t> sides_above{};
    std::vector<std::uint8_t> sides_below{};
    /// The columns that only touch the chunk at a corner.
    struct Beyond {
        std::uint8_t corner = 0;  ///< of the chunk's quad
        ChunkCell cell;           ///< cell_beyond()
        /// Under its first layer, its layers', and over the last.
        std::vector<std::uint8_t> contents;

        friend bool operator==(const Beyond&, const Beyond&) = default;
    };
    std::vector<Beyond> beyond{};
};

/// 16 bytes: a position and, packed in 32 bits, a normal, an occlusion and
/// contents.
struct ChunkVertex {
    std::array<float, 3> position;  ///< relative to the chunk's origin
    /// From the lowest bit: the normal's direction, 10 bits each for its x
    /// and y on the octahedron folded flat (within 0.2 degrees); 2 for k, as it is of
    /// unit length, but a skirt's (see the top of this header): 1 / (1 + k)
    /// at k cells under the top of the ground; 2 for the occlusion; and 8 for the
    /// contents. A river's top leans downstream (kFlowLean). deep.vert unpacks it.
    std::uint32_t packed = 0;

    [[nodiscard]] static std::uint32_t pack(const Vec3& normal, std::uint8_t contents,
                                            std::uint8_t occlusion = 0) noexcept;
    /// From 0, open, to kMostOcclusion (see Occlusion at the top of this header).
    [[nodiscard]] std::uint8_t occlusion() const noexcept { return static_cast<std::uint8_t>(packed >> 22 & 3u); }
    [[nodiscard]] Vec3 normal() const noexcept;  ///< about as long as said
    [[nodiscard]] std::uint8_t contents() const noexcept { return static_cast<std::uint8_t>(packed >> 24); }
};

inline constexpr std::uint8_t kMostOcclusion = 3;
/// The most cells a skirt goes down: what a vertex can tell.
inline constexpr int kMostSkirtCells = 3;

struct ChunkMesh {
    /// Of a list of indices (see Order at the top of this header): how many
    /// are of the caps over the cells, from the first, and then of those
    /// under them; and the sine of the largest angle between a cap's plane
    /// and the sphere at its corners (their cells' angular size, about), so
    /// that each faces within it of straight up, or down. The sea's
    /// leveling may tilt the translucent caps (ChunkMeshOptions): it sets
    /// their tilt to 1 if it moves a vertex.
    struct Caps {
        std::size_t over = 0;
        std::size_t under = 0;
        double tilt = 0.0;
    };

    /// The walls of the opaque faces, after their caps, in kWallGroups
    /// groups by the way they face (all are upright: around the up at the
    /// chunk, in order), and of each where they face: within an angle of
    /// `axis` (unit), of this cosine and sine. A renderer may leave out a
    /// group facing away from the eye from all of the mesh
    /// (walls_facing_away()). In floats, few bytes, for it reads them for
    /// each chunk in view each frame.
    struct WallGroup {
        std::array<float, 3> axis{};
        float cos_spread = 1.0f, sin_spread = 0.0f;
        std::uint32_t count = 0;  ///< indices
    };
    static constexpr std::size_t kWallGroups = 8;

    ChunkKey key;
    Vec3 origin;  ///< ChunkGeometry::origin
    /// The vertices of the faces. The faces under and over the cells
    /// share theirs, with the normal of the sphere there (the cells are flat
    /// to a part in 10^7 on the Earth); each wall has 4 of its own, with its
    /// plane's normal.
    std::vector<ChunkVertex> vertices;
    std::vector<std::uint32_t> opaque;       ///< 3 per triangle, counter-clockwise from the front
    std::vector<std::uint32_t> translucent;  ///< 3 per triangle
    Caps opaque_caps, translucent_caps;
    std::array<WallGroup, kWallGroups> opaque_walls{};
    /// How far the top of its ground stands over the true ground, on
    /// average (m): cells kilometres thick put it as much over or under.
    /// build_chunk_mesh() leaves it 0; who knows the ground sets it
    /// (terrain::ChunkStore), for what is drawn by it to go by the ground's
    /// true height (the air between it and the eye).
    double ground_over_m = 0.0;
    /// The farthest its vertices are from `origin`, and the least and the
    /// most any is from the ball's centre (m; 0 without vertices): set by
    /// build_chunk_mesh(), on the threads that mesh, so that who draws it
    /// need not go through its vertices again.
    double reach_m = 0.0, lowest_m = 0.0, highest_m = 0.0;

    [[nodiscard]] bool empty() const noexcept { return opaque.empty() && translucent.empty(); }
    [[nodiscard]] std::size_t triangle_count() const noexcept { return (opaque.size() + translucent.size()) / 3; }
    [[nodiscard]] std::size_t bytes() const noexcept {
        return sizeof(ChunkMesh) + vertices.capacity() * sizeof(ChunkVertex) +
               (opaque.capacity() + translucent.capacity()) * sizeof(std::uint32_t);
    }
};

struct ChunkMeshOptions {
    /// Cells of the chunk's level the skirts go down (0 for none, at most
    /// kMostSkirtCells).
    int skirt_cells = 2;
    /// Over 0: the sea's radius, which its top keeps in chunks of cells at
    /// least sea_cell_m thick (see the top of this header).
    double sea_radius = 0.0;
    double sea_cell_m = 0.0;
    /// Over 0: where those chunks put the sea's top instead of on
    /// sea_radius, within half a cell of the finest of it.
    double sea_top = 0.0;
    /// What the rivers' water is (terrain::DeepMaterial::Water), whose tops
    /// lean as it runs.
    std::uint8_t water = 1;
    /// What the ice on the sea is of (terrain::DeepMaterial::SeaIce), whose top
    /// goes with the sea's; 0 for none.
    std::uint8_t sea_ice = 0;
    /// Of each column, the layer under which its cells are sheltered: the
    /// tops of the cells of lower layers are marked (kShelteredMark). Empty
    /// for none.
    std::span<const std::int32_t> sheltered{};
    /// The contents that are leaves (see the top of this header).
    std::array<bool, 256> leaves{};
};

/// Of a mesh's groups of walls (ChunkMesh::opaque_walls), those of which
/// all face away from the eye wherever they are in the mesh (within `reach`
/// of `origin`; ChunkMesh::reach_m), by bit (1 << k for group k): those a
/// GPU would leave out as their backs are towards it, with a margin for
/// those seen edge on, whose corners are floats: about a third of the
/// ground's walls, left out before they are drawn.
[[nodiscard]] unsigned walls_facing_away(const std::array<ChunkMesh::WallGroup, ChunkMesh::kWallGroups>& groups,
                                         const Vec3& origin, double reach, const Vec3& eye) noexcept;

/// The faces of a chunk. Throws std::invalid_argument if the cells or the
/// halo are not as many as the chunk's.
[[nodiscard]] ChunkMesh build_chunk_mesh(const ChunkGeometry& geometry, const ChunkCells& cells, const ChunkHalo& halo,
                                         const ContentKinds& kinds, const ChunkMeshOptions& options = {});

}  // namespace sphorex
