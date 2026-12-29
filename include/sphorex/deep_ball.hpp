// Sphorex — a ball of cells as thick as they are wide, too fine to hold:
// cells of a metre on a planet, addressed in chunks.
//
// A DeepBall has shells of one thickness, each at its own depth
// (ball_depth_starts(), ball_layout.hpp), down to depth kMaxDeepDepth and with as many shells as that takes: 7.1
// million at depth 45, which gives the Earth cells of 0.9 m. Nothing per
// cell is kept, and its cells are not CellIds (whose paths and shells are too
// short): a DeepCellId has a 64-bit path and a 32-bit shell.
//
// Chunks. The cells are worked on in chunks of the same size at every level
// of detail. At level ℓ a cell is 2^ℓ cells of the ball wide and thick: a
// triangle 2ℓ depths coarser over 2^ℓ shells (no coarser than depth 0, so in
// the core the coarse cells are thicker than they are wide). A chunk holds up to
// kChunkColumns triangles of a level (those of one triangle kChunkColumnDepth
// depths coarser, or a base triangle) over kChunkLayers of its cells
// radially. The shells of each depth (its band) are split into chunks apart
// from the others', from the band's first shell, so a chunk never mixes
// depths; the last chunk of a band, and those of a band thinner than a
// chunk, hold fewer layers. A cell in a chunk is a local index: layer ×
// columns + column.
//
// Precision. At depth 45 a triangle is 1.4e-7 rad across, and the triple
// product a·(b×c) of its unit corners, which areas and the sides of points
// rest on, is 0.6 % off (50 % at depth 52). DeepBall takes it on differences
// instead, a·((b − a)×(c − a)), which is off by 1e-9 at depth 45 and 1e-8 at
// kMaxDeepDepth (fine_triangle_area(), fine_contains()). Positions are kept
// relative to their chunk (ChunkGeometry::local()), to the nanometre on a
// planet, and small enough for floats.
#pragma once

#include "sphorex/ball_layout.hpp"
#include "sphorex/cell_shape.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace sphorex {

/// Depths from a chunk's triangle to its columns: 4096 columns.
inline constexpr int kChunkColumnDepth = 12;
inline constexpr std::uint32_t kChunkColumns = 1u << kChunkColumnDepth;
/// Cells of a chunk radially.
inline constexpr std::uint32_t kChunkLayers = 32;
/// Cells of a chunk: 131072, local indices of 17 bits.
inline constexpr std::uint32_t kChunkCells = kChunkColumns * kChunkLayers;
/// The coarsest level of detail: cells 2^26 cells of the ball across, at
/// depth 0 from depth 52.
inline constexpr int kMaxChunkLevel = kMaxDeepDepth / 2;

/// Area (steradians) of a unit spherical triangle, as
/// spherical_triangle_area(), with the triple product taken on the
/// differences of the corners: as accurate for triangles of 1e-8 rad as for
/// the base triangles.
[[nodiscard]] double fine_triangle_area(const SphericalTri& tri);

/// Does the triangle hold direction `dir` (unit length)? As
/// SphericalTri::contains() with eps = 0, on differences: a point on an edge
/// is in both triangles.
[[nodiscard]] bool fine_contains(const SphericalTri& tri, const Vec3& dir);

/// The unit triangle at the end of a bisection path from a base triangle
/// (0..47): `depth` bits, the first bisection highest, as in CellId. Throws
/// std::invalid_argument unless the base is in range, 0 ≤ depth ≤
/// kMaxDeepDepth and the path has no bits past `depth`.
[[nodiscard]] SphericalTri path_triangle(int base, int depth, std::uint64_t path);

/// A cell of a DeepBall: base triangle (0..47), depth (that of its shell),
/// bisection path (the low `depth` bits, the first bisection highest, as in
/// CellId) and shell.
struct DeepCellId {
    std::uint64_t path = 0;
    std::uint32_t shell = 0;
    std::uint8_t base = 0;
    std::uint8_t depth = 0;

    friend constexpr auto operator<=>(const DeepCellId&, const DeepCellId&) = default;
};

/// A chunk of a DeepBall at a level of detail.
struct ChunkKey {
    std::uint64_t path = 0;  ///< of the chunk's triangle, triangle_depth() bits
    std::uint32_t group = 0;  ///< chunks of its band from the band's first shell
    std::uint8_t base = 0;    ///< base triangle (0..47)
    std::uint8_t depth = 0;   ///< depth of its band (of the ball's cells)
    std::uint8_t level = 0;   ///< level of detail: cells 2^level times as large

    /// Depth of the chunk's cells: depth − 2·level, or 0.
    [[nodiscard]] constexpr int cell_depth() const noexcept {
        return int{depth} > 2 * int{level} ? int{depth} - 2 * int{level} : 0;
    }
    /// Depth of the chunk's triangle: kChunkColumnDepth coarser than its
    /// cells, or 0.
    [[nodiscard]] constexpr int triangle_depth() const noexcept {
        return cell_depth() > kChunkColumnDepth ? cell_depth() - kChunkColumnDepth : 0;
    }
    /// Its columns: 2^(cell_depth() − triangle_depth()).
    [[nodiscard]] constexpr std::uint32_t columns() const noexcept {
        return 1u << (cell_depth() - triangle_depth());
    }

    friend constexpr auto operator<=>(const ChunkKey&, const ChunkKey&) = default;
};

/// A cell of a level of detail: a chunk and a local index in it. At level 0
/// it is a cell of the ball (DeepBall::first_cell()).
struct ChunkCell {
    ChunkKey key;
    std::uint32_t local = 0;

    friend constexpr auto operator<=>(const ChunkCell&, const ChunkCell&) = default;
};

/// What bounds a chunk: its triangle and its shells.
struct ChunkBounds {
    ChunkKey key;
    SphericalTri tri;  ///< unit
    std::uint32_t first_shell = 0;
    std::uint32_t end_shell = 0;  ///< one past its last
    double r_inner = 0.0;
    double r_outer = 0.0;
};

/// Where a chunk is: its triangle, its shells, its columns and the origin of
/// its local positions.
struct ChunkGeometry {
    ChunkKey key;
    SphericalTri tri;  ///< unit
    std::uint32_t first_shell = 0;
    std::uint32_t end_shell = 0;      ///< one past its last
    std::uint32_t cell_shells = 1;    ///< shells of each cell: 2^level
    /// Radii of the boundaries of its layers of cells, from the inner one
    /// (layers() + 1, as DeepBall::boundary(); its last layer may be thinner
    /// than the others).
    std::vector<double> radii;
    /// Its point on the inner sphere towards normalize(a + b + c).
    Vec3 origin;
    /// The triangle of each column (unit), in local-index order.
    std::vector<SphericalTri> columns;

    /// Cells radially (up to kChunkLayers).
    [[nodiscard]] std::uint32_t layers() const noexcept {
        return (end_shell - first_shell + cell_shells - 1) / cell_shells;
    }
    [[nodiscard]] std::uint32_t cell_count() const noexcept {
        return layers() * static_cast<std::uint32_t>(columns.size());
    }
    [[nodiscard]] double r_inner() const { return radii.front(); }
    [[nodiscard]] double r_outer() const { return radii.back(); }
    /// Position relative to the origin of the point at radius r towards a
    /// unit direction.
    [[nodiscard]] Vec3 local(const Vec3& dir, double r) const { return dir * r - origin; }
};

/// The contents of the cells of a chunk, one byte each (what a byte means is
/// the generator's), by local index; or one for all of them. And their
/// shapes (cell_shape.hpp), apart: all Normal, as most are, without them; and
/// what their rests hold of their own, as few do.
struct ChunkCells {
    ChunkKey key;
    std::uint8_t uniform = 0;          ///< the contents of every cell, if `cells` is empty
    std::vector<std::uint8_t> cells;   ///< by local index, or empty
    std::vector<CellShape> shapes;     ///< by local index, or empty for all Normal
    std::vector<std::uint8_t> rests{};  ///< CellFill::rest by local index, or empty for all kRestAsBeside

    [[nodiscard]] bool is_uniform() const noexcept { return cells.empty(); }
    [[nodiscard]] std::uint8_t at(std::uint32_t local) const { return cells.empty() ? uniform : cells[local]; }
    [[nodiscard]] bool has_shapes() const noexcept { return !shapes.empty(); }
    [[nodiscard]] CellShape shape_at(std::uint32_t local) const {
        return shapes.empty() ? CellShape::Normal : shapes[local];
    }
    [[nodiscard]] CellFill fill_at(std::uint32_t local) const {
        return {at(local), shape_at(local), rests.empty() ? kRestAsBeside : rests[local]};
    }
    /// Sets a cell, of `count`.
    void set(std::uint32_t local, const CellFill& fill, std::uint32_t count);
    /// Drops the cells if they all hold the same, the shapes if they are all
    /// Normal, and the rests if none is its own.
    void compact();
};

/// The cells of a chunk in runs of the same contents, by local index: as
/// small as a few runs per layer at the ground, one for a uniform chunk.
struct PackedCells {
    ChunkKey key;
    std::uint32_t count = 0;            ///< cells
    std::vector<std::uint32_t> ends;    ///< one past each run's last cell, increasing to count
    std::vector<std::uint8_t> values;   ///< each run's contents
    /// The shapes in runs of their own, as `ends` and `values`; both empty
    /// for all Normal.
    std::vector<std::uint32_t> shape_ends;
    std::vector<CellShape> shape_values;
    /// And what the rests hold (ChunkCells::rests); empty for none their own.
    std::vector<std::uint32_t> rest_ends;
    std::vector<std::uint8_t> rest_values;

    /// The runs of `count` cells (the chunk's: DeepBall::cell_count()).
    /// Throws std::invalid_argument if the cells are not as many.
    [[nodiscard]] static PackedCells pack(const ChunkCells& cells, std::uint32_t count);
    [[nodiscard]] ChunkCells unpack() const;
    /// The contents of a cell. Throws std::out_of_range past count.
    [[nodiscard]] std::uint8_t at(std::uint32_t local) const;
    /// The shape of a cell. Throws std::out_of_range past count.
    [[nodiscard]] CellShape shape_at(std::uint32_t local) const;
    /// All a cell holds. Throws std::out_of_range past count.
    [[nodiscard]] CellFill fill_at(std::uint32_t local) const;
    [[nodiscard]] std::size_t bytes() const noexcept {
        return sizeof(PackedCells) + (ends.capacity() + shape_ends.capacity() + rest_ends.capacity()) * sizeof(std::uint32_t) +
               values.capacity() + shape_values.capacity() + rest_values.capacity();
    }
};

struct DeepBallConfig {
    double radius = 1.0;  ///< R
    int depth = 0;        ///< depth of the outermost shell (≤ kMaxDeepDepth)

    friend bool operator==(const DeepBallConfig&, const DeepBallConfig&) = default;
};

/// A ball of cells of any depth up to kMaxDeepDepth, by its cells and
/// chunks (see the top of this header).
class DeepBall {
public:
    /// Throws std::invalid_argument if the radius is not positive and finite
    /// or the depth is not in [0, kMaxDeepDepth].
    explicit DeepBall(const DeepBallConfig& config = {});

    [[nodiscard]] const DeepBallConfig& config() const noexcept { return config_; }
    [[nodiscard]] double radius() const noexcept { return config_.radius; }
    [[nodiscard]] int depth() const noexcept { return config_.depth; }
    /// The shells and their depths (ball_layout.hpp).
    [[nodiscard]] const BallShells& shells() const noexcept { return shells_; }
    [[nodiscard]] std::uint32_t num_shells() const noexcept { return shells_.num_shells(); }
    [[nodiscard]] double shell_thickness() const noexcept { return shells_.shell_thickness(); }
    /// Radius of shell boundary k (0..num_shells()): k·h, and R at the top.
    [[nodiscard]] double boundary(std::uint32_t k) const { return shells_.boundary(k); }
    /// Shell holding radius r: shell s is [boundary(s), boundary(s + 1)), the
    /// last includes R (with a relative tolerance of 1e-12). nullopt outside.
    [[nodiscard]] std::optional<std::uint32_t> shell_of(double r) const { return shells_.shell_of(r); }

    /// Depth of a shell's cells. Throws
    /// std::out_of_range if there is no such shell.
    [[nodiscard]] int shell_depth(std::uint32_t shell) const { return shells_.shell_depth(shell); }
    /// The shells at a depth (its band), [first, end): on the Earth depth 45
    /// reaches 1 013 km down, to R/2^¼, where depth 44's edges get nearer by
    /// ratio. Empty for a depth that has none. Throws std::out_of_range unless 0 ≤ depth ≤ depth().
    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> band(int depth) const { return shells_.band(depth); }

    /// Is it a cell of the ball: base and path in range, at its shell's depth?
    [[nodiscard]] bool is_cell(const DeepCellId& id) const noexcept;
    /// The cell holding a point, or nullopt if |p| > R. The centre is in the
    /// core cell towards +X.
    [[nodiscard]] std::optional<DeepCellId> locate(const Vec3& point) const;
    /// The unit triangle of a cell, walked from its base triangle. Throws
    /// std::invalid_argument unless is_cell(id).
    [[nodiscard]] SphericalTri triangle(const DeepCellId& id) const;

    /// Chunks of a band at a level: its shells in runs of kChunkLayers·2^level.
    /// 0 for an empty band. Throws std::out_of_range unless the depth is in
    /// [0, depth()] and the level in [0, kMaxChunkLevel].
    [[nodiscard]] std::uint32_t band_chunks(int depth, int level) const;
    /// Is it a chunk of the ball: base, depth, level, path and group in range?
    [[nodiscard]] bool is_chunk(const ChunkKey& key) const noexcept;
    /// The chunk of a level holding a cell. Throws std::invalid_argument
    /// unless is_cell(id) and 0 ≤ level ≤ kMaxChunkLevel.
    [[nodiscard]] ChunkKey chunk_of(const DeepCellId& id, int level = 0) const;
    /// The local index, in chunk_of(id, level), of the cell of that level
    /// holding `id`. Throws as chunk_of().
    [[nodiscard]] std::uint32_t local_index(const DeepCellId& id, int level = 0) const;
    /// The cell at a local index of a chunk of level 0, the inverse of
    /// local_index(). Throws std::invalid_argument unless is_chunk(key),
    /// its level is 0 and the index is one of its cells.
    [[nodiscard]] DeepCellId cell_at(const ChunkKey& key, std::uint32_t local) const;
    /// Cells in a chunk: its columns over its layers. Throws
    /// std::invalid_argument unless is_chunk(key).
    [[nodiscard]] std::uint32_t cell_count(const ChunkKey& key) const;
    /// Is it a cell of its chunk: a chunk of the ball, and a local index
    /// under cell_count()?
    [[nodiscard]] bool is_chunk_cell(const ChunkCell& cell) const noexcept;
    /// The cell of a level holding a cell of the ball: chunk_of() and
    /// local_index(). Throws as chunk_of().
    [[nodiscard]] ChunkCell cell_of(const DeepCellId& id, int level = 0) const;
    /// The first cell of the ball within a cell of a level: its path made
    /// longer by zero bits, its innermost shell. cell_of() of it at the
    /// cell's level is the cell. Throws std::invalid_argument unless
    /// is_chunk_cell(cell).
    [[nodiscard]] DeepCellId first_cell(const ChunkCell& cell) const;
    /// The shells of a cell of a level, [first, end): 2^level of them from
    /// first_cell()'s, or fewer at the top of its band. Throws
    /// std::invalid_argument unless is_chunk_cell(cell).
    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> cell_shells(const ChunkCell& cell) const;
    /// The cell of the next coarser level holding a cell. Throws
    /// std::invalid_argument unless is_chunk_cell(cell) and its level is under
    /// kMaxChunkLevel.
    [[nodiscard]] ChunkCell parent_cell(const ChunkCell& cell) const;
    /// The cells of the next finer level that make up a cell, in increasing
    /// order: its triangle's descendants at their depth (1, 2 or 4) over its
    /// shells' two halves (or one, at the top of a band): up to 8. Throws
    /// std::invalid_argument unless is_chunk_cell(cell) and its level is over 0.
    [[nodiscard]] std::vector<ChunkCell> child_cells(const ChunkCell& cell) const;
    /// Where a chunk is. Throws std::invalid_argument unless is_chunk(key).
    [[nodiscard]] ChunkGeometry geometry(const ChunkKey& key) const;
    /// What bounds a chunk, without its columns. Throws as geometry().
    [[nodiscard]] ChunkBounds bounds(const ChunkKey& key) const;
    /// As bounds(key), with the chunk's triangle already known, as when
    /// walking down from its parent: it must be path_triangle() of the
    /// chunk's base, triangle depth and path. Throws as geometry().
    [[nodiscard]] ChunkBounds bounds(const ChunkKey& key, const SphericalTri& tri) const;
    /// The chunk of the next coarser level holding a chunk: the same band,
    /// half as many groups, its triangle up to two depths coarser. Throws
    /// std::invalid_argument unless is_chunk(key) and its level is under
    /// kMaxChunkLevel.
    [[nodiscard]] ChunkKey parent_chunk(const ChunkKey& key) const;
    /// The chunks of the next finer level that make up a chunk, in increasing
    /// order: its triangle's descendants at their triangle depth (1, 2 or 4)
    /// over its shells' two halves (or one, at the top of a band). Throws
    /// std::invalid_argument unless is_chunk(key) and its level is over 0.
    [[nodiscard]] std::vector<ChunkKey> child_chunks(const ChunkKey& key) const;

private:
    DeepBallConfig config_;
    BallShells shells_;
};

}  // namespace sphorex

template <>
struct std::hash<sphorex::DeepCellId> {
    std::size_t operator()(const sphorex::DeepCellId& id) const noexcept {
        const std::uint64_t rest = (std::uint64_t{id.shell} << 16) | (std::uint64_t{id.base} << 8) | id.depth;
        return std::hash<std::uint64_t>{}(id.path * 0x9E3779B97F4A7C15ull ^ rest);
    }
};

template <>
struct std::hash<sphorex::ChunkKey> {
    std::size_t operator()(const sphorex::ChunkKey& k) const noexcept {
        const std::uint64_t rest = (std::uint64_t{k.group} << 24) | (std::uint64_t{k.base} << 16) |
                                   (std::uint64_t{k.depth} << 8) | k.level;
        return std::hash<std::uint64_t>{}(k.path * 0x9E3779B97F4A7C15ull ^ rest);
    }
};

template <>
struct std::hash<sphorex::ChunkCell> {
    std::size_t operator()(const sphorex::ChunkCell& c) const noexcept {
        return std::hash<sphorex::ChunkKey>{}(c.key) * 0x9E3779B97F4A7C15ull ^ c.local;
    }
};
