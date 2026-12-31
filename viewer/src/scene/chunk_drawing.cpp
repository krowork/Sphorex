#include "scene/chunk_drawing.hpp"

#include "scene/flat_key_map.hpp"

#include <algorithm>
#include <optional>

namespace sphorex::viewer {

namespace {

/// Chunks of any levels, to look for the one over another.
class ChunkSet {
public:
    explicit ChunkSet(const DeepBall& ball) : ball_(ball) {}

    void insert(const ChunkKey& key) {
        keys_.insert(key);
        top_ = std::max(top_, int{key.level});
    }
    [[nodiscard]] bool contains(const ChunkKey& key) const { return keys_.contains(key); }
    [[nodiscard]] std::optional<ChunkKey> over(ChunkKey key) const {
        while (key.level < top_) {
            key = ball_.parent_chunk(key);
            if (keys_.contains(key)) return key;
        }
        return std::nullopt;
    }

private:
    const DeepBall& ball_;
    FlatKeyMap<char> keys_;
    int top_ = -1;  ///< their coarsest level
};

/// The gaps that the chunks shown leave, and what of a coarser chunk fills each.
class GapFiller {
public:
    GapFiller(const DeepBall& ball, std::span<const ChunkKey> shown) : ball_(ball) {
        columns_.reserve(2 * shown.size());
        for (const ChunkKey& key : shown) {
            ChunkKey column = column_of(key);
            columns_[column] = true;
            while (column.level < kMaxChunkLevel) {
                column = ball.parent_chunk(column);
                if (!columns_.try_emplace(column, false).second) break;
            }
        }
    }

    /// In the place of a chunk missing, with nothing shown under it: as much
    /// of its column as is free, up to the whole filler.
    void fill(const ChunkKey& missing, const ChunkKey& filler) {
        ChunkKey column = column_of(missing);
        if (columns_.contains(column)) {
            parts_.push_back({filler, missing, true});
            return;
        }
        while (column.level < filler.level) {
            const ChunkKey larger = ball_.parent_chunk(column);
            if (const auto found = columns_.find(larger); found != columns_.end()) {
                // Under or over a chunk as large, only its layer.
                parts_.push_back(found->second ? ChunkPart{filler, missing, true} : ChunkPart{filler, column, false});
                return;
            }
            column = larger;
        }
        whole_.push_back(filler);
    }

    /// In the place of a chunk missing, between the finer ones shown under it.
    void fill_between(const ChunkKey& missing, const ChunkKey& filler) { fill_column(column_of(missing), filler); }

    /// Adds the fillers, and the parts of them, to what is shown.
    void add_to(ChunkDrawing& drawing) {
        unique(parts_);
        for (const ChunkPart& part : parts_) whole_.push_back(part.key);
        unique(whole_);
        drawing.chunks.insert(drawing.chunks.end(), whole_.begin(), whole_.end());
        drawing.parts = std::move(parts_);
    }

private:
    template <class T>
    static void unique(std::vector<T>& of) {
        std::ranges::sort(of);
        of.erase(std::unique(of.begin(), of.end()), of.end());
    }

    void fill_column(const ChunkKey& column, const ChunkKey& filler) {
        const auto found = columns_.find(column);
        if (found == columns_.end()) {
            parts_.push_back({filler, column, false});
        } else if (!found->second && column.level > 0) {
            for (const ChunkKey& child : ball_.child_chunks(column)) {
                if (child == column_of(child)) fill_column(child, filler);
            }
        }
    }

    const DeepBall& ball_;
    /// The columns with something shown in them, at any height: true, a chunk
    /// of their level; false, finer ones.
    FlatKeyMap<bool> columns_;
    std::vector<ChunkPart> parts_;
    std::vector<ChunkKey> whole_;
};

}  // namespace

std::span<const ChunkPart> parts_of(std::span<const ChunkPart> parts, const ChunkKey& key) {
    const auto of_key = std::ranges::equal_range(parts, key, {}, &ChunkPart::key);
    return {of_key.begin(), of_key.end()};
}

ChunkDrawing next_drawing(const DeepBall& ball, const ChunksWanted& wanted, const ChunkDrawing& before,
                          const ChunkTest& ready) {
    ChunkDrawing out;
    out.chunks.reserve(wanted.picked.size());
    ChunkSet missing(ball);
    std::vector<ChunkKey> gaps;  // those of them that may be seen
    for (std::size_t i = 0; i < wanted.picked.size(); ++i) {
        const ChunkKey& key = wanted.picked[i];
        if (ready(key)) {
            out.chunks.push_back(key);
        } else {
            missing.insert(key);
            if (i < wanted.seen) gaps.push_back(key);
        }
    }
    if (out.chunks.size() == wanted.picked.size()) return out;

    // What was drawn stays until what takes its place is complete.
    FlatKeyMap<bool> was;  // true: whole
    was.reserve(before.chunks.size());
    for (const ChunkKey& key : before.chunks) was[key] = parts_of(before.parts, key).empty();
    ChunkSet held(ball);
    for (const ChunkKey& key : gaps) {
        if (key.level >= kMaxChunkLevel) continue;
        const ChunkKey over = ball.parent_chunk(key);
        if (const auto found = was.find(over); found != was.end() && found->second && ready(over)) held.insert(over);
    }
    const auto is_held = [&](const ChunkKey& key) { return held.over(key).has_value(); };
    std::erase_if(out.chunks, is_held);
    const auto picked_shown = static_cast<std::ptrdiff_t>(out.chunks.size());
    ChunkSet with_finer(ball);  // of those missing, the ones with finer chunks still there
    for (const auto& [key, whole] : was) {
        if (held.contains(key)) {
            out.chunks.push_back(key);
        } else if (whole && !is_held(key)) {
            const auto over = missing.over(key);
            if (!over || !ready(key)) continue;
            out.chunks.push_back(key);
            with_finer.insert(*over);
        }
    }

    // And the gaps that leaves are filled.
    GapFiller filler(ball, out.chunks);
    for (const ChunkKey& key : gaps) {
        if (is_held(key)) continue;
        for (ChunkKey over = key; over.level < kMaxChunkLevel;) {
            over = ball.parent_chunk(over);
            if ((!was.contains(over) && !wanted.backdrop.contains(over)) || !ready(over)) continue;
            if (with_finer.contains(key)) {
                filler.fill_between(key, over);
            } else {
                filler.fill(key, over);
            }
            break;
        }
    }
    filler.add_to(out);
    std::sort(out.chunks.begin() + picked_shown, out.chunks.end());
    return out;
}

}  // namespace sphorex::viewer
