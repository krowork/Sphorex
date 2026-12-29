// Sphorex — changes to the cells of a DeepTerrain, kept at every level of
// detail and on disk.
//
// An edit sets what a cell of the ball holds (a byte, as DeepMaterial's) and
// its shape (cell_shape.hpp): Normal by default, so that rock put in a cell
// fills it, a slope of the terrain's or not; air and water are always Normal.
// It may set what the rest of the shape holds too (CellFill::rest), for two
// materials to share a cell. Air or water in a shape with something solid in
// its rest is kept the other way round, as that in the rest's shape.
// Only the cells that differ from the terrain in any are kept
// (overrides), so edits back to it cost nothing.
//
// Levels. A cell of level ℓ + 1 is made of up to 8 of level ℓ (DeepBall::
// child_cells()). After an edit each level up is worked out from the one
// below: the cell holds what most of its children hold, ties going to the
// higher byte (rock over water over air), but only where the edits change
// that: where its children's majority with the edits is the same as without
// them, it holds what the terrain gives it, and its shape; where not, it is
// Normal (a slope set in a cell is not seen a level up). So the levels are exactly the
// terrain where nothing was edited, a hole of one cell is not seen from afar,
// and a tunnel is, once it is as wide as the cells (a hollow 7 m wide is
// seen in cells of 2 and 4 m, not of 16 m). It stops at the first level
// that does not change: most edits touch a level or two (digging 10 648
// cells of a tunnel 6 m wide took 0.05 ms each, and 9 392 of them changed
// one level only).
//
// Disk. With a directory, the overrides of each chunk are a file of their
// own (l<level>-d<depth>-b<base>-g<group>-p<path>.edits: the chunk, then its
// cells, contents, shapes and rests; files of the first version, without
// shapes, are read as all Normal, and of the second without rests), read when that chunk is first asked about and written
// by save(), each whole (to a file beside it, then renamed), or removed when
// its edits are all undone. The directory's ball.info holds the ball and the
// terrain it is for (its radius and depth, the plates' seed, count,
// continental fraction and radius, the samples, the detail, the sea level,
// the clamp of the relief, the surface's name and that of the waters, with a
// hash of their shapes: not the rest of the plates' parameters, nor those of
// the climate), and it refuses another. The cells of a
// chunk are ChunkCells, as DeepTerrain::generate() gives them.
#pragma once

#include "sphorex/cell_shape.hpp"
#include "sphorex/deep_ball.hpp"
#include "sphorex/deep_mesh.hpp"
#include "sphorex/deep_view.hpp"
#include "sphorex/terrain/deep_terrain.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::terrain {

/// A cell of a level that an edit changed, and what it holds now.
struct CellChange {
    ChunkCell cell;
    std::uint8_t contents = 0;
    CellShape shape = CellShape::Normal;
    std::uint8_t rest = kRestAsBeside;  ///< CellFill::rest

    [[nodiscard]] CellFill fill() const noexcept { return {contents, shape, rest}; }
    friend bool operator==(const CellChange&, const CellChange&) = default;
};

/// A cell of the ball to edit, and what it is to hold.
struct CellEdit {
    DeepCellId id;
    std::uint8_t contents = 0;
    CellShape shape = CellShape::Normal;
    std::uint8_t rest = kRestAsBeside;  ///< CellFill::rest
};

/// The edits to a DeepTerrain, which must outlive it. All its functions may
/// be called from several threads.
class DeepEdits {
public:
    /// Kept in memory only, without a directory. With one, it is made if
    /// missing and its edits are read as they are asked for; throws
    /// std::runtime_error if it holds edits of another ball or terrain (its
    /// ball.info says which), or cannot be read. A folder without edits is
    /// taken for this one.
    explicit DeepEdits(const DeepTerrain& terrain, std::filesystem::path directory = {});

    DeepEdits(const DeepEdits&) = delete;
    DeepEdits& operator=(const DeepEdits&) = delete;

    [[nodiscard]] const DeepTerrain& terrain() const noexcept { return terrain_; }
    [[nodiscard]] const std::filesystem::path& directory() const noexcept { return directory_; }

    /// What a cell of a level holds, edits included. Throws
    /// std::invalid_argument unless the ball's is_chunk_cell().
    [[nodiscard]] std::uint8_t contents(const ChunkCell& cell) const;
    /// The shape of a cell of a level, edits included. Throws as contents().
    [[nodiscard]] CellShape shape(const ChunkCell& cell) const;
    /// All it holds, sampling the terrain once.
    [[nodiscard]] CellFill fill(const ChunkCell& cell) const;
    /// What the edit of a cell of the ball sets it to hold, if it differs
    /// from the terrain (in what it holds or in its shape).
    [[nodiscard]] std::optional<std::uint8_t> edit(const DeepCellId& id) const;
    /// The shape the edit of a cell of the ball gives it, if it has one.
    [[nodiscard]] std::optional<CellShape> edit_shape(const DeepCellId& id) const;

    /// Sets what a cell of the ball holds, its shape (Normal for air and
    /// water, whatever is asked, unless its rest holds something solid of its
    /// own) and what its rest does, and works out the levels over it. Returns
    /// the cells that changed, finest first; none if it already was so.
    /// Throws std::invalid_argument unless the ball's is_cell(id) and the
    /// shape is one.
    std::vector<CellChange> set(const DeepCellId& id, std::uint8_t contents,
                                CellShape shape = CellShape::Normal, std::uint8_t rest = kRestAsBeside);
    /// Several at once, each cell once: as one after another, but each cell of
    /// the levels over them is worked out once for all. Throws as set() of
    /// one, before any is set.
    std::vector<CellChange> set(std::span<const CellEdit> edits);

    /// Puts the edits of a chunk into its cells and their shapes (those of
    /// the terrain). Throws std::invalid_argument unless they are of a chunk
    /// of the ball.
    void apply(ChunkCells& cells) const;
    /// Puts the edits into the cells around a chunk (DeepTerrain::generate()),
    /// their shapes and what the rests across hold, but over or under it in
    /// a band of another depth. Throws std::invalid_argument if they are not
    /// as many as the chunk's.
    void apply(ChunkHalo& halo, const ChunkGeometry& geometry) const;
    /// Has the chunk an edit within it, at its level or any finer one? The
    /// chunks of the ball over or under the ground are uniform no more.
    [[nodiscard]] bool touches(const ChunkKey& key) const;
    /// classify() of the terrain, but Mixed where touches().
    [[nodiscard]] ChunkClassifier classifier() const;

    /// Cells of the ball edited (those differing from the terrain), of the
    /// chunks read so far.
    [[nodiscard]] std::size_t edit_count() const;
    /// Chunks whose edits are not saved yet.
    [[nodiscard]] std::size_t unsaved() const;
    /// Writes the chunks changed since they were read or saved, each file
    /// whole or not at all. Nothing without a directory. Throws
    /// std::runtime_error if it cannot write.
    void save();

private:
    using Value = CellFill;
    using Overrides = std::unordered_map<std::uint32_t, Value>;

    /// The overrides of a chunk, read from disk the first time.
    const Overrides* find(const ChunkKey& key) const;
    Overrides& get(const ChunkKey& key);
    /// The edit of a cell of a level, if it differs from the terrain.
    [[nodiscard]] std::optional<Value> override_of(const ChunkCell& cell) const;
    /// The terrain's value of a cell.
    [[nodiscard]] Value terrain_value(const ChunkCell& cell) const;
    [[nodiscard]] std::vector<Value> terrain_values(std::span<const ChunkCell> cells) const;
    [[nodiscard]] Value value_locked(const ChunkCell& cell, const Value& terrain) const;
    /// Keeps what a cell holds: an override, unless the terrain gives it.
    void store_locked(const ChunkCell& cell, const Value& value, const Value& terrain);
    /// Counts a chunk of level 0 with edits (+1) or without them now (−1) in
    /// it and the chunks over it.
    void count_touched(const ChunkKey& key, int change);
    [[nodiscard]] std::filesystem::path file_of(const ChunkKey& key) const;
    [[nodiscard]] Overrides read(const ChunkKey& key) const;

    const DeepTerrain& terrain_;
    std::filesystem::path directory_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<ChunkKey, Overrides> loaded_;
    mutable std::unordered_set<ChunkKey> on_disk_;  ///< not read yet
    std::unordered_set<ChunkKey> unsaved_;
    std::unordered_map<ChunkKey, std::uint32_t> touched_;  ///< chunks of level 0 with edits within
};

}  // namespace sphorex::terrain
