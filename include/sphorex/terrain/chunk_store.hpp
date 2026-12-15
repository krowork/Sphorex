// Sphorex — the cells of the chunks an eye needs, generated on threads of
// their own and kept while there is room.
//
// Each frame, request() is given the chunks wanted, nearest first (as
// ChunkSelection::update() gives them), and the store's threads generate
// those it does not hold in that order, with the edits put in: a chunk that
// is wanted no more before its turn is not generated. find() gives a chunk
// once it is ready, and take_ready() tells which became ready or changed
// since it was last asked. The chunks are kept up to a number of bytes, and
// those wanted least recently are dropped first.
//
// Edits go through set(), which changes the chunks held at once, at every
// level, and makes them changed for take_ready().
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/terrain/deep_edits.hpp"
#include "sphorex/terrain/deep_terrain.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sphorex::terrain {

struct ChunkStoreConfig {
    /// Threads generating chunks; 0 for one fewer than the hardware has (at
    /// least one).
    std::size_t threads = 0;
    /// Bytes of cells kept, about: 4096 chunks of mixed cells.
    std::size_t capacity_bytes = std::size_t{512} << 20;
};

/// The chunks of a DeepTerrain, with the edits of a DeepEdits; both must
/// outlive it. Its functions may be called from several threads.
class ChunkStore {
public:
    using Cells = std::shared_ptr<const ChunkCells>;

    /// Throws std::invalid_argument if the edits are of another terrain.
    explicit ChunkStore(const DeepTerrain& terrain, DeepEdits* edits = nullptr, const ChunkStoreConfig& config = {});
    ~ChunkStore();

    ChunkStore(const ChunkStore&) = delete;
    ChunkStore& operator=(const ChunkStore&) = delete;

    [[nodiscard]] const DeepTerrain& terrain() const noexcept { return terrain_; }
    [[nodiscard]] DeepEdits* edits() const noexcept { return edits_; }
    [[nodiscard]] std::size_t threads() const noexcept { return workers_.size(); }

    /// The chunks wanted now, the most wanted first, in place of those asked
    /// for before. Those held count as wanted the most recently.
    void request(std::span<const ChunkKey> keys);
    /// A chunk's cells, if they are ready. A chunk held stays valid when it is
    /// dropped or changed: a change makes a new one.
    [[nodiscard]] Cells find(const ChunkKey& key) const;
    /// The chunks that became ready, or were changed by set(), since this was
    /// last called, in that order and once each.
    [[nodiscard]] std::vector<ChunkKey> take_ready();

    /// Edits a cell of the ball (DeepEdits::set()) and changes the chunks
    /// held that hold the cells it changed. Throws std::logic_error without
    /// edits, and as DeepEdits::set().
    std::vector<CellChange> set(const DeepCellId& id, std::uint8_t contents);

    /// Chunks requested and not ready yet, being generated included.
    [[nodiscard]] std::size_t pending() const;
    /// Waits until pending() is 0.
    void wait_idle() const;
    [[nodiscard]] std::size_t held() const;
    [[nodiscard]] std::size_t held_bytes() const;

private:
    struct Entry {
        Cells cells;
        std::list<ChunkKey>::iterator use;  ///< in uses_
    };

    void work();
    void keep(const ChunkKey& key, Cells cells);
    void drop_excess();
    static std::size_t bytes_of(const ChunkCells& cells) noexcept;

    const DeepTerrain& terrain_;
    DeepEdits* edits_;
    ChunkStoreConfig config_;

    mutable std::mutex mutex_;
    std::condition_variable wake_;          ///< for the workers
    mutable std::condition_variable idle_;  ///< for wait_idle()
    std::vector<ChunkKey> queue_;           ///< wanted, not held, in order
    std::size_t next_ = 0;                  ///< in queue_
    std::unordered_set<ChunkKey> working_;  ///< being generated
    std::unordered_map<ChunkKey, Entry> held_;
    std::list<ChunkKey> uses_;  ///< the most recently wanted first
    std::size_t bytes_ = 0;
    std::vector<ChunkKey> ready_;
    std::unordered_set<ChunkKey> in_ready_;
    bool stop_ = false;
    std::vector<std::thread> workers_;
};

}  // namespace sphorex::terrain
