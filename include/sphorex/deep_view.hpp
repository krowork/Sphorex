// Sphorex — the chunks of a DeepBall that an eye needs, frame after frame.
//
// A ChunkSelection keeps the chunks to hold for an eye and gives, on each
// update, those that came in and went out:
//   * It walks the chunks from the coarsest level (kMaxChunkLevel, one per
//     base quad and band), down through child_chunks(): up to the 4 quarters
//     of its quad over the 2 halves of their shells.
//   * A chunk is split while its cells look larger than `pixels` from the
//     eye: the side of a square of their mean outer face, or their
//     thickness, at the nearest the eye gets to the chunk, where a radian of
//     the view takes `pixels_per_radian`. A chunk split last time stays split
//     until its cells look smaller than pixels / (1 + hysteresis), so that a
//     chunk on the edge does not come and go from one frame to the next, nor
//     as it goes out of the view and back into it.
//     Chunks of level 0 are never split.
//   * What is far may look coarser: past `full_m` from the eye the cells may
//     look larger in proportion to the distance, up to `far_coarser` times
//     `pixels` (coarser_at()).
//   * A classifier says which chunks are uniform (all air, all rock, all
//     water…) without generating them: those are passed over, with all
//     their descendants, as nothing in them needs to be drawn. It must be
//     conservative: a chunk whose contents may change within it, or on its
//     faces, is mixed. With none, every chunk is mixed, and the whole volume
//     is selected, as ball_blocks() does.
//   * With a View, the chunks it does not see are passed over too.
// The chunks selected never overlap: a chunk and its descendants are never
// held together.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/types.hpp"
#include "sphorex/view.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_set>
#include <vector>

namespace sphorex {

/// What a classifier says of a chunk.
enum class ChunkFill : std::uint8_t {
    Uniform,  ///< one content throughout, faces included: nothing to draw
    Mixed,    ///< may hold more than one
};

using ChunkClassifier = std::function<ChunkFill(const ChunkBounds&)>;

struct LodSettings {
    double pixels_per_radian = 1000.0;  ///< see pixels_per_radian()
    double pixels = kDetailPixels;      ///< the most a cell may look across
    double hysteresis = 0.25;           ///< see the top of this header
    double far_coarser = 1.0;           ///< far cells may look this many times larger (1: as the near ones)
    double full_m = 0.0;                ///< how far from the eye none may (m)

    friend bool operator==(const LodSettings&, const LodSettings&) = default;
};

/// How many times larger than LodSettings::pixels a cell may look at a
/// distance (m): from 1 to far_coarser.
[[nodiscard]] double coarser_at(const LodSettings& settings, double distance) noexcept;

/// What an update changed.
struct ChunkChanges {
    std::vector<ChunkKey> added;    ///< the nearest to the eye first
    std::vector<ChunkKey> removed;  ///< sorted
};

/// The cone from the centre through a quad: its axis, through its middle, and
/// its half angle (to the farthest corner).
struct Cone {
    Vec3 axis;
    double angle = 0.0;
};
[[nodiscard]] Cone cone_of(const SphericalQuad& quad);
/// What a chunk takes up: its cone between its radii (cone_patch()), for
/// View::sees().
[[nodiscard]] Patch chunk_patch(const ChunkBounds& bounds);

/// A lower bound of how near `eye` gets to a chunk: what nearest_distance()
/// gives for its cone, or for large distances in small chunks (where acos
/// loses its digits) the distance to a sphere that holds the chunk.
[[nodiscard]] double chunk_distance(const Vec3& eye, const ChunkBounds& bounds);

/// Of a chunk selected: where it is, and how near the eye of the update.
struct SelectedChunk {
    ChunkBounds bounds;
    Cone cone;              ///< cone_of(bounds.quad)
    double distance = 0.0;  ///< chunk_distance() from the eye
};

class ChunkSelection {
public:
    explicit ChunkSelection(DeepBall ball, ChunkClassifier classify = {});

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }

    /// Selects the chunks for an eye, and gives what changed since the last
    /// update (everything selected, the first time). Throws
    /// std::invalid_argument unless pixels_per_radian and pixels are
    /// positive, hysteresis and full_m are not negative and far_coarser is at
    /// least 1.
    ChunkChanges update(const Vec3& eye, const LodSettings& settings, const View* view = nullptr);

    /// The chunks selected, sorted.
    [[nodiscard]] const std::vector<ChunkKey>& chunks() const noexcept { return chunks_; }
    /// Of each of chunks(), in its order, what the update found of it: the
    /// same as bounds(), cone_of() and chunk_distance() give, to the bit,
    /// without working it out again.
    [[nodiscard]] const std::vector<SelectedChunk>& selected() const noexcept { return selected_; }
    /// Chunks looked at in the last update (selected, split, uniform or out
    /// of view): what it cost.
    [[nodiscard]] std::size_t visited() const noexcept { return visited_; }

private:
    DeepBall ball_;
    ChunkClassifier classify_;
    std::vector<ChunkKey> chunks_;
    std::vector<SelectedChunk> selected_;
    std::unordered_set<ChunkKey> split_;  ///< chunks split in the last update
    std::size_t visited_ = 0;
};

}  // namespace sphorex
