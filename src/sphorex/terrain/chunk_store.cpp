#include "sphorex/terrain/chunk_store.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sphorex::terrain {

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

std::size_t ChunkStore::bytes_of(const ChunkCells& cells) noexcept { return sizeof(ChunkCells) + cells.cells.capacity(); }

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
    return found == held_.end() ? nullptr : found->second.cells;
}

std::vector<ChunkKey> ChunkStore::take_ready() {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ChunkKey> out = std::move(ready_);
    ready_.clear();
    in_ready_.clear();
    return out;
}

void ChunkStore::keep(const ChunkKey& key, Cells cells) {
    const std::size_t bytes = bytes_of(*cells);
    const auto found = held_.find(key);
    if (found != held_.end()) {
        bytes_ -= bytes_of(*found->second.cells);
        found->second.cells = std::move(cells);
    } else {
        uses_.push_front(key);
        held_.emplace(key, Entry{std::move(cells), uses_.begin()});
    }
    bytes_ += bytes;
    if (in_ready_.insert(key).second) ready_.push_back(key);
    drop_excess();
}

void ChunkStore::drop_excess() {
    // The most recently wanted stays, even if it is too large alone.
    while (bytes_ > config_.capacity_bytes && uses_.size() > 1) {
        const ChunkKey key = uses_.back();
        uses_.pop_back();
        const auto found = held_.find(key);
        bytes_ -= bytes_of(*found->second.cells);
        held_.erase(found);
    }
}

void ChunkStore::work() {
    for (;;) {
        ChunkKey key;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            for (;;) {
                if (stop_) return;
                while (next_ < queue_.size() && (held_.contains(queue_[next_]) || working_.contains(queue_[next_]))) {
                    ++next_;
                }
                if (next_ < queue_.size()) break;
                wake_.wait(lock);
            }
            key = queue_[next_++];
            working_.insert(key);
        }
        auto cells = std::make_shared<ChunkCells>(terrain_.generate(terrain_.ball().geometry(key)));
        {
            // The edits go in with the store locked, as set() changes them,
            // so that none is missed.
            const std::lock_guard<std::mutex> lock(mutex_);
            if (edits_ != nullptr) edits_->apply(*cells);
            working_.erase(key);
            keep(key, std::move(cells));
        }
        idle_.notify_all();
    }
}

std::vector<CellChange> ChunkStore::set(const DeepCellId& id, std::uint8_t contents) {
    if (edits_ == nullptr) throw std::logic_error("ChunkStore::set: the store has no edits");
    const std::lock_guard<std::mutex> lock(mutex_);
    std::vector<CellChange> changes = edits_->set(id, contents);
    for (const CellChange& change : changes) {
        const auto found = held_.find(change.cell.key);
        if (found == held_.end()) continue;
        ChunkCells cells = *found->second.cells;
        if (cells.at(change.cell.local) == change.contents) continue;
        if (cells.is_uniform()) cells.cells.assign(terrain_.ball().cell_count(cells.key), cells.uniform);
        cells.cells[change.cell.local] = change.contents;
        cells.compact();
        keep(change.cell.key, std::make_shared<const ChunkCells>(std::move(cells)));
    }
    return changes;
}

std::size_t ChunkStore::pending() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = working_.size();
    for (std::size_t i = next_; i < queue_.size(); ++i) {
        if (!held_.contains(queue_[i]) && !working_.contains(queue_[i])) ++count;
    }
    return count;
}

void ChunkStore::wait_idle() const {
    std::unique_lock<std::mutex> lock(mutex_);
    idle_.wait(lock, [this] {
        if (!working_.empty()) return false;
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
