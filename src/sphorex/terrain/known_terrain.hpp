// Sphorex — what the terrain holds under the edits, kept by chunks (not part
// of the public headers).
//
// An edit is kept against the terrain, and the levels over it are worked out
// from the terrain's cells too: some 9 of them for each level, which take
// some 20 µs each among trees, one by one. What falls writes the same cells
// and their neighbours again and again, so those asked for are kept; and of a
// chunk asked for most_alone() of them, all are made at once, a few thousand times as quick
// for each.
//
// The terrain's leaves and ice change with the seasons: all is forgotten then
// (DeepCover::version(), SeaIce::version()).
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/terrain/deep_terrain.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::terrain {

/// DeepTerrain::materials(), to the bit, of a terrain that outlives it. From
/// several threads.
class KnownTerrain {
public:
    explicit KnownTerrain(const DeepTerrain& terrain) : terrain_(terrain) {}

    [[nodiscard]] std::vector<std::uint8_t> values(std::span<const ChunkCell> cells);

    /// Cells of a chunk of a level worked out one by one before all of it is
    /// made: as long as that takes, or so, when nothing near it was made
    /// before (9 ms of the finest, and 25 to 60 of the coarser ones, which
    /// hold more trees).
    [[nodiscard]] static constexpr std::size_t most_alone(int level) { return level == 0 ? 256 : 1024; }
    /// Chunks kept, the last used (up to 128 KiB each).
    static constexpr std::size_t kMostChunks = 128;

private:
    struct Chunk {
        std::shared_ptr<const ChunkCells> all;  ///< null: only some
        std::unordered_map<std::uint32_t, std::uint8_t> some;
        std::uint64_t used = 0;
    };
    /// Of the cover and the ice.
    using Version = std::pair<std::uint64_t, std::uint64_t>;
    [[nodiscard]] Version version() const;
    /// Forgets the chunks used longest ago, over kMostChunks.
    void drop_oldest();

    const DeepTerrain& terrain_;
    std::mutex mutex_;
    std::unordered_map<ChunkKey, Chunk> chunks_;
    Version version_{};  ///< that of chunks_
    std::uint64_t uses_ = 0;
};

}  // namespace sphorex::terrain
