#include "sphorex/terrain/chunk_store.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sphorex::terrain {

namespace {

std::size_t bytes_of(const ChunkHalo& halo) noexcept {
    return sizeof(ChunkHalo) + halo.above.capacity() + halo.below.capacity() + halo.sides.capacity() +
           halo.across.capacity() * sizeof(ChunkCell);
}

}  // namespace

ChunkStore::ChunkStore(const DeepTerrain& terrain, DeepEdits* edits, const ChunkStoreConfig& config)
    : terrain_(terrain), edits_(edits), config_(config) {
    if (edits_ != nullptr && &edits_->terrain() != &terrain_) {
        throw std::invalid_argument("ChunkStore: the edits are of another terrain");
    }
    std::size_t threads = config_.threads;
    if (threads == 0) threads = std::max<std::size_t>(1, detail::max_threads() - 1);
    workers_.reserve(threads);
    for (std::size_t i = 0; i < threads; ++i) workers_.emplace_back([this] { work(); });
}

ChunkStore::~ChunkStore() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    for (std::thread& worker : workers_) worker.join();
}

void ChunkStore::request(std::span<const ChunkKey> keys) {
    const DeepBall& ball = terrain_.ball();
    for (const ChunkKey& key : keys) {
        if (!ball.is_chunk(key)) throw std::invalid_argument("ChunkStore::request: not a chunk of the ball");
    }
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        queue_.clear();
        next_ = 0;
        // The first wanted ends up the most recently used.
        for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
            const auto found = held_.find(*it);
            if (found != held_.end()) uses_.splice(uses_.begin(), uses_, found->second.use);
        }
        for (const ChunkKey& key : keys) {
            if (!held_.contains(key) && !working_.contains(key)) queue_.push_back(key);
        }
    }
    wake_.notify_all();
    idle_.notify_all();
}

ChunkStore::Cells ChunkStore::find(const ChunkKey& key) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto found = held_.find(key);
    if (found == held_.end()) return nullptr;
    return std::make_shared<const ChunkCells>(found->second.cells->unpack());
}

std::shared_ptr<const ChunkMesh> ChunkStore::find_mesh(const ChunkKey& key) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto found = held_.find(key);
    return found == held_.end() ? nullptr : found->second.mesh;
}

std::vector<ChunkKey> ChunkStore::take_ready() {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ChunkKey> out = std::move(ready_);
    ready_.clear();
    in_ready_.clear();
    return out;
}

void ChunkStore::mark_ready(const ChunkKey& key) {
    if (in_ready_.insert(key).second) ready_.push_back(key);
}

void ChunkStore::keep(const ChunkKey& key, Packed cells, std::shared_ptr<const ChunkMesh> mesh,
                      std::shared_ptr<const ChunkHalo> halo) {
    const auto size = [](const Entry& e) {
        return (e.cells ? e.cells->bytes() : 0) + (e.mesh ? e.mesh->bytes() : 0) +
               (e.halo ? terrain::bytes_of(*e.halo) : 0);
    };
    auto found = held_.find(key);
    if (found == held_.end()) {
        if (!cells) return;  // meshed again, but dropped meanwhile
        uses_.push_front(key);
        found = held_.emplace(key, Entry{nullptr, nullptr, nullptr, uses_.begin()}).first;
    }
    Entry& entry = found->second;
    bytes_ -= size(entry);
    if (cells) entry.cells = std::move(cells);
    if (mesh) entry.mesh = std::move(mesh);
    if (halo) entry.halo = std::move(halo);
    bytes_ += size(entry);
    drop_excess();
}

void ChunkStore::drop_excess() {
    // The most recently wanted stays, even if it is too large alone.
    while (bytes_ > config_.capacity_bytes && uses_.size() > 1) {
        const ChunkKey key = uses_.back();
        uses_.pop_back();
        const auto found = held_.find(key);
        const Entry& entry = found->second;
        bytes_ -= entry.cells->bytes() + (entry.mesh ? entry.mesh->bytes() : 0) +
                  (entry.halo ? terrain::bytes_of(*entry.halo) : 0);
        held_.erase(found);
    }
}

void ChunkStore::work() {
    const DeepBall& ball = terrain_.ball();
    for (;;) {
        ChunkKey key;
        bool again = false;  // meshing a chunk held again, after an edit
        Packed cells;
        std::shared_ptr<const ChunkHalo> terrain_halo;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            for (;;) {
                if (stop_) return;
                // A mesh made again first, unless it is being made already.
                const auto stale = std::find_if(remesh_.begin(), remesh_.end(),
                                                [&](const ChunkKey& k) { return !working_.contains(k); });
                if (stale != remesh_.end()) {
                    key = *stale;
                    remesh_.erase(stale);
                    stale_.erase(key);
                    const auto found = held_.find(key);
                    if (found == held_.end() || !found->second.halo) {
                        idle_.notify_all();
                        continue;
                    }
                    cells = found->second.cells;
                    terrain_halo = found->second.halo;
                    again = true;
                    break;
                }
                while (next_ < queue_.size() && (held_.contains(queue_[next_]) || working_.contains(queue_[next_]))) {
                    ++next_;
                }
                if (next_ < queue_.size()) {
                    key = queue_[next_++];
                    break;
                }
                wake_.wait(lock);
            }
            working_.insert(key);
        }

        const ChunkGeometry geometry = ball.geometry(key);
        std::shared_ptr<ChunkCells> fresh;
        if (!again) {
            if (config_.meshes) {
                auto halo = std::make_shared<ChunkHalo>();
                fresh = std::make_shared<ChunkCells>(terrain_.generate(geometry, *halo));
                terrain_halo = std::move(halo);
            } else {
                fresh = std::make_shared<ChunkCells>(terrain_.generate(geometry));
            }
        }
        std::uint64_t version = 0;
        ChunkHalo halo;
        {
            // The edits go in with the store locked, as set() changes them.
            const std::lock_guard<std::mutex> lock(mutex_);
            version = version_;
            if (edits_ != nullptr && fresh) edits_->apply(*fresh);
            if (terrain_halo) {
                halo = *terrain_halo;
                if (edits_ != nullptr) edits_->apply(halo, geometry);
            }
            if (again) cells = held_.contains(key) ? held_.at(key).cells : nullptr;
        }
        std::shared_ptr<const ChunkMesh> mesh;
        if (config_.meshes && (fresh || cells)) {
            mesh = std::make_shared<const ChunkMesh>(build_chunk_mesh(geometry, fresh ? *fresh : cells->unpack(), halo,
                                                                      config_.kinds, config_.mesh_options));
        }
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            working_.erase(key);
            if (version != version_) {
                // Edited meanwhile: the cells again, and the mesh after.
                if (edits_ != nullptr && fresh) edits_->apply(*fresh);
                if (config_.meshes && stale_.insert(key).second) remesh_.push_back(key);
            }
            if (fresh || held_.contains(key)) {
                Packed packed;
                if (fresh) packed = std::make_shared<const PackedCells>(PackedCells::pack(*fresh, ball.cell_count(key)));
                keep(key, std::move(packed), mesh, again ? nullptr : terrain_halo);
                mark_ready(key);
            }
        }
        wake_.notify_all();
        idle_.notify_all();
    }
}

std::vector<CellChange> ChunkStore::set(const DeepCellId& id, std::uint8_t contents) {
    if (edits_ == nullptr) throw std::logic_error("ChunkStore::set: the store has no edits");
    const DeepBall& ball = terrain_.ball();
    std::vector<CellChange> changes;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        changes = edits_->set(id, contents);
        if (changes.empty()) return changes;
        ++version_;
        std::vector<ChunkKey> touched;
        for (const CellChange& change : changes) {
            touched.push_back(change.cell.key);
            if (config_.meshes) {
                // A neighbour's halo holds the cells on its edge.
                for (const ChunkCell& next : neighbour_cells(ball, change.cell)) {
                    if (next.key != change.cell.key) touched.push_back(next.key);
                }
            }
            const auto found = held_.find(change.cell.key);
            if (found == held_.end()) continue;
            const PackedCells& packed = *found->second.cells;
            if (packed.at(change.cell.local) == change.contents) continue;
            ChunkCells cells = packed.unpack();
            if (cells.is_uniform()) cells.cells.assign(packed.count, cells.uniform);
            cells.cells[change.cell.local] = change.contents;
            keep(change.cell.key, std::make_shared<const PackedCells>(PackedCells::pack(cells, packed.count)), nullptr,
                 nullptr);
            if (!config_.meshes) mark_ready(change.cell.key);
        }
        if (config_.meshes) {
            for (const ChunkKey& key : touched) {
                if (held_.contains(key) && stale_.insert(key).second) remesh_.push_back(key);
            }
        }
    }
    wake_.notify_all();
    return changes;
}

std::size_t ChunkStore::pending() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = working_.size() + remesh_.size();
    for (std::size_t i = next_; i < queue_.size(); ++i) {
        if (!held_.contains(queue_[i]) && !working_.contains(queue_[i])) ++count;
    }
    return count;
}

void ChunkStore::wait_idle() const {
    std::unique_lock<std::mutex> lock(mutex_);
    idle_.wait(lock, [this] {
        if (!working_.empty() || !remesh_.empty()) return false;
        for (std::size_t i = next_; i < queue_.size(); ++i) {
            if (!held_.contains(queue_[i])) return false;
        }
        return true;
    });
}

std::size_t ChunkStore::held() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return held_.size();
}

std::size_t ChunkStore::held_bytes() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return bytes_;
}

}  // namespace sphorex::terrain
