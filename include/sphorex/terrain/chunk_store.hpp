// Sphorex — the cells of the chunks an eye needs, generated on the threads
// of a WorkPool and kept while there is room.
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
//
// Meshes. With ChunkStoreConfig::meshes, each chunk is meshed as it is
// generated (build_chunk_mesh(), with its halo from the terrain and the
// edits), and take_ready() tells of the meshes instead. An edit changes the
// cells at once and has the meshes it touches made again on the threads,
// before any new chunk: those of the chunks of the cells it changed, and of
// those around them, over their edges and corners too, where those cells are
// on a chunk's edge (chunks_touching()). Until then,
// find_mesh() gives the mesh as it was.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/deep_edits.hpp"
#include "sphorex/terrain/deep_terrain.hpp"
#include "sphorex/work_pool.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sphorex::terrain {

struct ChunkStoreConfig {
    /// The threads that generate the chunks, shared with other work (it
    /// must outlive the store); none: a pool of the store's own, of
    /// `threads` (0 for one fewer than the hardware has, at least one).
    WorkPool* pool = nullptr;
    /// The chunks' priority in the pool (WorkPool::add()).
    int priority = 0;
    std::size_t threads = 0;
    /// Bytes of packed cells, meshes and halos kept, about.
    std::size_t capacity_bytes = std::size_t{512} << 20;
    /// Mesh each chunk, with these kinds of contents and options.
    bool meshes = false;
    ContentKinds kinds = deep_material_kinds();
    ChunkMeshOptions mesh_options{};
    /// Its own pool's threads at a lower priority than the others
    /// (WorkPoolConfig::background).
    bool background = false;
};

/// ChunkMeshOptions::sheltered of a chunk of a terrain, as the store meshes
/// it: under the highest cell of each column that keeps the snow off, water as
/// well as ground but not the plants, all is sheltered. Where that cell is of
/// what lies under the ground, its roof may be in a chunk over this one, and
/// the terrain's elevation tells: so the bottom of a deep pit counts too.
[[nodiscard]] std::vector<std::int32_t> sheltered_layers(const DeepTerrain& terrain, const ChunkGeometry& g,
                                                         const ChunkCells& cells, const ChunkHalo& halo);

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
    [[nodiscard]] std::size_t threads() const noexcept { return pool_->threads(); }
    /// The threads it works on (ChunkStoreConfig::pool, or its own).
    [[nodiscard]] WorkPool& pool() const noexcept { return *pool_; }
    /// The work done so far: jobs (chunks generated or meshed again) and the
    /// seconds the workers took for them in all.
    struct Work {
        std::size_t jobs = 0;
        double seconds = 0.0;
    };
    [[nodiscard]] Work work_done() const;

    /// The chunks wanted now, the most wanted first, in place of those asked
    /// for before. Those held count as wanted the most recently.
    void request(std::span<const ChunkKey> keys);
    /// Makes again those of some chunks that are still wanted but no longer
    /// held: with more wanted than capacity_bytes holds, the first made are
    /// dropped as the last come, and who has not taken them by then says so.
    void make_again(std::span<const ChunkKey> keys);
    /// What stands on the terrain has changed (DeepCover::version()): the
    /// chunks with any of it are made again, those wanted now as they were
    /// asked for, each held as it was until it is; the others are dropped.
    void renew();
    /// The ice on the sea has changed (SeaIce::set()): as renew(), the chunks
    /// that had any, or may have it now.
    void renew_ice();
    /// A chunk's cells, if they are ready, unpacked: they are kept packed
    /// (PackedCells), a few kilobytes for a chunk of the ground.
    [[nodiscard]] Cells find(const ChunkKey& key) const;
    /// What one cell holds, if its chunk is ready (edits
    /// included), without unpacking it.
    [[nodiscard]] std::optional<std::uint8_t> find_cell(const ChunkCell& cell) const;
    /// A chunk's mesh, if it is ready (with ChunkStoreConfig::meshes).
    [[nodiscard]] std::shared_ptr<const ChunkMesh> find_mesh(const ChunkKey& key) const;
    /// find_mesh() of each chunk, locking the store once for all.
    [[nodiscard]] std::vector<std::shared_ptr<const ChunkMesh>> find_meshes(std::span<const ChunkKey> keys) const;
    /// The chunks that became ready, or were changed by set(), since this was
    /// last called, in that order and once each; with meshes, those whose
    /// mesh did.
    [[nodiscard]] std::vector<ChunkKey> take_ready();

    /// Edits what a cell of the ball holds (DeepEdits::set()), and changes the chunks held that hold the cells it changed;
    /// those wanted that were dropped are made again.
    /// Throws std::logic_error without edits, and as DeepEdits::set().
    std::vector<CellChange> set(const DeepCellId& id, std::uint8_t contents);
    /// Several at once, each cell once, and each chunk changed once for all.
    /// Who asks for chunks or cells meanwhile, on other threads, does not wait
    /// for it: they are as they were until all of them change.
    std::vector<CellChange> set(std::span<const CellEdit> edits);

    /// Chunks requested and not ready yet, being generated included.
    [[nodiscard]] std::size_t pending() const;
    /// Waits until pending() is 0.
    void wait_idle() const;
    [[nodiscard]] std::size_t held() const;
    [[nodiscard]] std::size_t held_bytes() const;

private:
    using Packed = std::shared_ptr<const PackedCells>;

    struct Entry {
        Packed cells;
        std::shared_ptr<const ChunkMesh> mesh;
        std::shared_ptr<const ChunkHalo> halo;  ///< of the terrain alone, to mesh again
        std::list<ChunkKey>::iterator use;      ///< in uses_
        std::uint64_t cover = 0;                ///< cover_ as it was made
        std::uint64_t ice = 0;                  ///< ice_ as it was made, or as nothing of it had changed
        bool freezes = false;                   ///< may it have ice, as it was made?

        /// What it counts for in held_bytes().
        [[nodiscard]] std::size_t bytes() const noexcept;
    };

    /// What a worker does next: generate a chunk, or mesh one held again.
    struct Job {
        ChunkKey key;
        std::uint64_t cover = 0;                        ///< cover_ as it began
        std::uint64_t ice = 0;                          ///< and ice_
        bool freezes = false;                           ///< Entry::freezes
        bool again = false;                             ///< meshing a chunk held again, after an edit
        std::shared_ptr<const ChunkHalo> terrain_halo;  ///< of the terrain alone, to mesh with
    };

    /// What the edits make of a job, taken with the store locked.
    struct Edited {
        std::uint64_t version = 0;  ///< version_ then
        ChunkHalo halo;             ///< the terrain's, edited
        Packed cells;               ///< the cells held, to mesh again
    };

    /// Does the next job, if there is one; true if it did (WorkPool::Source).
    bool work();
    /// The next job, if there is one, its chunk marked as being worked on.
    /// Locks the store.
    std::optional<Job> next_job();
    /// The cells of a chunk to generate (none to mesh again), and its halo
    /// in the job when meshing.
    [[nodiscard]] std::shared_ptr<ChunkCells> generate(const ChunkGeometry& geometry, Job& job) const;
    /// Puts the edits in the fresh cells and the halo. Locks the store, but
    /// to copy the halo.
    Edited apply_edits(const Job& job, const ChunkGeometry& geometry, ChunkCells* fresh);
    /// Keeps what a job made, the fresh cells packed (before locking), and
    /// meshes it again if it was edited meanwhile. Locks the store.
    void finish(const Job& job, std::shared_ptr<ChunkCells> fresh, Packed packed, std::shared_ptr<const ChunkMesh> mesh,
                std::uint64_t version);
    /// Makes a chunk ready (generated) or meshed again (only `mesh` given).
    void keep(const ChunkKey& key, Packed cells, std::shared_ptr<const ChunkMesh> mesh,
              std::shared_ptr<const ChunkHalo> halo);
    void mark_ready(const ChunkKey& key);
    /// Has a held chunk meshed again, once.
    void schedule_remesh(const ChunkKey& key);
    /// Has a chunk that is wanted, but was dropped, made again before any
    /// other, once: an edit changed it, and who draws it still has it as it was.
    void queue_changed(const ChunkKey& key);
    void drop_excess();
    /// The next chunk of the queue to generate, if there is any, taken from
    /// it, with the store locked: the first over ground none is being
    /// generated over, within the next few, or else the first.
    [[nodiscard]] std::optional<ChunkKey> next_queued();
    /// pending(), with the store locked.
    [[nodiscard]] std::size_t pending_locked() const;
    /// Is a chunk held, and with what stands on it now (with the store
    /// locked)?
    [[nodiscard]] bool up_to_date(const ChunkKey& key) const;
    /// Queues the chunks wanted that are not up to date and drops the others
    /// that are not, with the store locked.
    void renew_held();
    /// Puts in the queue those of wanted_ that are not, nor being made.
    void queue_wanted();

    const DeepTerrain& terrain_;
    DeepEdits* edits_;
    ChunkStoreConfig config_;

    std::mutex setting_;  ///< held by set() all along, before mutex_
    mutable std::mutex mutex_;
    mutable std::condition_variable idle_;  ///< for wait_idle()
    std::vector<ChunkKey> wanted_;          ///< those last asked for
    std::vector<ChunkKey> queue_;           ///< wanted, not held, in order
    std::uint64_t cover_ = 0;               ///< times renew() was called
    std::uint64_t ice_ = 0;                 ///< and renew_ice()
    std::size_t next_ = 0;                  ///< in queue_
    std::unordered_set<ChunkKey> working_;  ///< being generated
    std::vector<ChunkKey> remesh_;          ///< to mesh again, before any other work
    std::unordered_set<ChunkKey> stale_;    ///< in remesh_
    std::unordered_map<ChunkKey, Entry> held_;
    std::list<ChunkKey> uses_;  ///< the most recently wanted first
    std::size_t bytes_ = 0;
    std::uint64_t version_ = 0;  ///< edits made through set()
    std::vector<ChunkKey> ready_;
    std::unordered_set<ChunkKey> in_ready_;
    bool stop_ = false;
    std::unique_ptr<WorkPool> own_pool_;
    WorkPool* pool_ = nullptr;
    WorkPool::Id source_ = 0;
    std::atomic<std::size_t> jobs_done_{0};
    std::atomic<std::uint64_t> work_ns_{0};
};

}  // namespace sphorex::terrain
