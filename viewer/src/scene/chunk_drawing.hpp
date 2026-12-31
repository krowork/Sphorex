// Sphorex Viewer — which chunks to draw while others are being made.
//
// What is seen stays, whole, until what takes its place is complete: a chunk
// until all those a level finer in its place are ready, and finer ones until
// the coarser one is. Where that leaves nothing to draw (turning, or with a
// jump of several levels) a coarser chunk fills the gap, one drawn before or
// of the backdrop, cut to it: its cells, up to 32 times as large, would stick
// out of the ground beside it.
// Free of any windowing dependency.
#pragma once

#include <sphorex/deep_ball.hpp>

#include <cstddef>
#include <functional>
#include <span>
#include <unordered_set>
#include <vector>

namespace sphorex::viewer {

/// A part of a chunk that fills a gap: what of it is drawn.
struct ChunkPart {
    ChunkKey key;     ///< the chunk drawn
    ChunkKey within;  ///< over whose quad, from the planet's centre
    /// Only from the inner to the outer radius of `within` too, where other
    /// chunks over or under it are drawn; else at any height.
    bool layer = false;

    friend constexpr auto operator<=>(const ChunkPart&, const ChunkPart&) = default;
};
/// Those of a chunk, of parts sorted: none if it is drawn whole.
[[nodiscard]] std::span<const ChunkPart> parts_of(std::span<const ChunkPart> parts, const ChunkKey& key);

/// A chunk's column: the first of its band over its quad, which stands for
/// all those there of its level.
[[nodiscard]] constexpr ChunkKey column_of(ChunkKey key) {
    key.group = 0;
    return key;
}

struct ChunkDrawing {
    /// The chunks picked that are drawn, in their order, then the others,
    /// sorted.
    std::vector<ChunkKey> chunks;
    /// Of those cut to a gap, the parts to draw, sorted; those with none here
    /// are drawn whole.
    std::vector<ChunkPart> parts;

    friend bool operator==(const ChunkDrawing&, const ChunkDrawing&) = default;
};

struct ChunksWanted {
    std::span<const ChunkKey> picked;  ///< none over another
    /// How many of them, from the first, may be seen: no others hold a chunk
    /// nor leave a gap.
    std::size_t seen = 0;
    const std::unordered_set<ChunkKey>& backdrop;
};

using ChunkTest = std::function<bool(const ChunkKey&)>;

/// What to draw after `before`. `ready`: whether a chunk can be drawn.
[[nodiscard]] ChunkDrawing next_drawing(const DeepBall& ball, const ChunksWanted& wanted, const ChunkDrawing& before,
                                        const ChunkTest& ready);

}  // namespace sphorex::viewer
