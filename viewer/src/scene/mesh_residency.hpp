// Sphorex Viewer — which meshes of a deep planet's chunks are on the GPU:
// those sent each frame, in which order and how many, and those dropped to
// keep within a number of bytes. Free of any GPU or windowing dependency:
// the renderer sends and drops them as told (DeepRenderer).
#pragma once

#include "scene/flat_key_map.hpp"

#include <sphorex/sphorex.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <unordered_set>
#include <vector>

namespace sphorex::viewer {

class MeshResidency {
public:
    struct Limits {
        /// Meshes sent each frame at most.
        std::size_t uploads_per_frame = 160;
        /// Bytes of meshes kept past those in use.
        std::size_t kept_bytes = std::size_t{384} << 20;
        /// What each mesh kept counts for besides its bytes on the GPU (its
        /// handles, here and there): so the empty ones go too in time.
        std::size_t entry_bytes = 256;
        /// How far past kept_bytes they may go before the oldest are dropped
        /// (down to kept_bytes): not every mesh sorted every frame.
        std::size_t slack_bytes = 0;
    };
    /// Sends a chunk's mesh to the GPU, in the place of the one it has of it
    /// if any, and says how many bytes it takes there.
    using Upload = std::function<std::size_t(const ChunkKey&, const ChunkMesh&)>;
    /// Drops a chunk's mesh from the GPU.
    using Release = std::function<void(const ChunkKey&)>;
    /// The chunks' meshes, null where not made, all at once
    /// (ChunkStore::find_meshes()).
    using Find = std::function<std::vector<std::shared_ptr<const ChunkMesh>>(std::span<const ChunkKey>)>;

    MeshResidency(const Limits& limits, Upload upload, Release release);

    /// One frame: `changed`, the meshes made since the last (ChunkStore::
    /// take_ready()), are sent again if the GPU has them, first, so that
    /// digging shows at once; then those `picked` that it lacks, the
    /// nearest first, then those of the `backdrop`, up to the limit in all.
    /// Only the meshes told of in `changed` are looked for (`find`), with
    /// those dropped from the GPU (all, the first time and after clear()):
    /// not every chunk picked that the GPU lacks, every frame.
    /// Those neither picked, drawn nor of the backdrop are kept while they
    /// fit, the least recently used dropped first.
    /// Drops every mesh from the GPU: those of another world, whose chunks
    /// have the same keys.
    void clear();

    void sync(std::span<const ChunkKey> changed, std::span<const ChunkKey> picked,
              std::span<const ChunkKey> backdrop, std::span<const ChunkKey> drawn, const Find& find);

    /// Those wanted that sync() was told of but no longer found: dropped by
    /// who made them before they could be sent. To be made again
    /// (ChunkStore::make_again()), or they would never be seen.
    [[nodiscard]] const std::vector<ChunkKey>& lost() const noexcept { return lost_; }

    /// Has the GPU the chunk's mesh?
    [[nodiscard]] bool holds(const ChunkKey& key) const { return entries_.contains(key); }
    [[nodiscard]] std::size_t meshes() const noexcept { return entries_.size(); }
    [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
    /// Chunks picked whose meshes are made but not on the GPU yet.
    [[nodiscard]] std::size_t waiting() const noexcept { return waiting_; }

private:
    struct Entry {
        std::size_t bytes = 0;
        std::uint64_t used = 0;  ///< the last frame it was wanted
    };

    void send(const ChunkKey& key, const ChunkMesh& mesh);
    void drop_unused();
    /// What the meshes kept count for, against kept_bytes.
    [[nodiscard]] std::size_t cost() const noexcept { return bytes_ + entries_.size() * limits_.entry_bytes; }

    Limits limits_;
    Upload upload_;
    Release release_;
    FlatKeyMap<Entry> entries_;
    std::unordered_set<ChunkKey> changed_;  ///< on the GPU, made again since
    std::vector<ChunkKey> lost_;            ///< as the last sync() found
    FlatKeyMap<char> made_;                 ///< made, and not on the GPU
    bool find_all_ = true;                  ///< look for all those picked, as nothing was told yet
    /// made_ is checked against the store once this large (those dropped
    /// there and never picked would stay in it), and then twice as large.
    std::size_t check_made_at_ = kCheckMade;
    static constexpr std::size_t kCheckMade = std::size_t{1} << 16;
    std::size_t bytes_ = 0;
    std::size_t waiting_ = 0;
    std::size_t sent_ = 0;  ///< this frame
    std::uint64_t frame_ = 0;
};

}  // namespace sphorex::viewer
