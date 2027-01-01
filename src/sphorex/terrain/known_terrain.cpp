#include "known_terrain.hpp"

#include "../parallel.hpp"

#include <algorithm>

namespace sphorex::terrain {

KnownTerrain::Version KnownTerrain::version() const {
    return {terrain_.cover() ? terrain_.cover()->version() : 0, terrain_.sea_ice() ? terrain_.sea_ice()->version() : 0};
}

void KnownTerrain::drop_oldest() {
    if (chunks_.size() <= kMostChunks) return;
    std::vector<std::pair<std::uint64_t, ChunkKey>> by_use;
    by_use.reserve(chunks_.size());
    for (const auto& [key, chunk] : chunks_) by_use.emplace_back(chunk.used, key);
    std::ranges::sort(by_use);
    for (std::size_t i = 0; i < by_use.size() - kMostChunks; ++i) chunks_.erase(by_use[i].second);
}

std::vector<std::uint8_t> KnownTerrain::values(std::span<const ChunkCell> cells) {
    std::vector<std::uint8_t> out(cells.size());
    // By chunks, in the order they are first asked for.
    struct Asked {
        ChunkKey key;
        std::vector<std::size_t> which;  ///< of `cells`; then those not known
        std::shared_ptr<const ChunkCells> made;
    };
    std::vector<Asked> chunks;
    std::unordered_map<ChunkKey, std::size_t> place;
    for (std::size_t i = 0, in = 0; i < cells.size(); ++i) {
        if (chunks.empty() || chunks[in].key != cells[i].key) {
            const auto [found, first] = place.try_emplace(cells[i].key, chunks.size());
            in = found->second;
            if (first) chunks.push_back({cells[i].key, {}, nullptr});
        }
        chunks[in].which.push_back(i);
    }

    std::vector<std::size_t> whole;  // chunks to make
    std::vector<std::size_t> alone;  // cells to work out
    // Before any is worked out: if it changes meanwhile, none is kept.
    const Version now = version();
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (version_ != now) {
            chunks_.clear();
            version_ = now;
        }
        for (std::size_t c = 0; c < chunks.size(); ++c) {
            Asked& asked = chunks[c];
            Chunk& chunk = chunks_[asked.key];
            chunk.used = ++uses_;
            std::erase_if(asked.which, [&](std::size_t i) {
                if (chunk.all) {
                    out[i] = chunk.all->at(cells[i].local);
                    return true;
                }
                const auto found = chunk.some.find(cells[i].local);
                if (found == chunk.some.end()) return false;
                out[i] = found->second;
                return true;
            });
            if (asked.which.empty()) continue;
            if (chunk.some.size() + asked.which.size() >= most_alone(asked.key.level)) {
                whole.push_back(c);
            } else {
                alone.insert(alone.end(), asked.which.begin(), asked.which.end());
            }
        }
        drop_oldest();
    }
    if (whole.empty() && alone.empty()) return out;

    // Unlocked: it may take a while.
    std::vector<ChunkCell> single;
    single.reserve(alone.size());
    for (const std::size_t i : alone) single.push_back(cells[i]);
    const std::vector<DeepMaterial> worked_out = terrain_.materials(single);
    for (std::size_t k = 0; k < alone.size(); ++k) out[alone[k]] = static_cast<std::uint8_t>(worked_out[k]);
    detail::for_each_item(whole.size(), [&](std::size_t k) {
        Asked& asked = chunks[whole[k]];
        asked.made = std::make_shared<const ChunkCells>(terrain_.generate(terrain_.ball().geometry(asked.key)));
    });
    for (const std::size_t c : whole) {
        for (const std::size_t i : chunks[c].which) out[i] = chunks[c].made->at(cells[i].local);
    }

    const std::lock_guard<std::mutex> lock(mutex_);
    if (version_ != now || version() != now) return out;
    for (const std::size_t c : whole) {
        Chunk& chunk = chunks_[chunks[c].key];
        chunk.all = std::move(chunks[c].made);
        chunk.some.clear();
        chunk.used = ++uses_;
    }
    for (const std::size_t i : alone) {
        const auto found = chunks_.find(cells[i].key);
        if (found != chunks_.end() && !found->second.all) found->second.some.emplace(cells[i].local, out[i]);
    }
    drop_oldest();
    return out;
}

}  // namespace sphorex::terrain
