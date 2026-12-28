// Sphorex terrain — the ice on the sea of a DeepTerrain, as cells.
//
// The topmost cell of the sea's water, whose floor is under it, is of
// DeepMaterial::SeaIce where the sea is frozen, in every level: the ice is
// flush with the water and a cell thick, bears who walks on it, and may be
// dug and built on.
//
// How much of the sea is frozen where, its cover, is told from outside
// (set()): it changes with the seasons, as the leaves of the trees do, and
// the chunks with ice are then made again (ChunkStore::renew_ice()).
//
// In cells up to kFloeCellM thick the ice is in floes, some kFloeM across:
// each place belongs to the nearest of a scatter of middles, whose floe
// floats or not by its own chance, with a lead of water between it and the
// next, the narrower the closer the cover. Coarser cells are larger than the
// floes: each is of ice or not by its own chance. Both have as much ice as
// the cover says, on average, so that from far the sea is as white as near.
// The rivers and the lakes have none.
#pragma once

#include "sphorex/types.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

namespace sphorex::terrain {

/// Which of the sea's top is frozen. None is, until set() says otherwise.
/// From several threads.
class SeaIce {
public:
    /// The share of the sea with ice towards a direction: in [0, 1]. It must
    /// not change by itself: chunks made at different times would not meet.
    using Cover = std::function<double(const Vec3& dir)>;
    static constexpr double kFloeM = 32.0;
    static constexpr double kFloeCellM = 8.0;

    /// Null: none.
    void set(Cover cover);
    [[nodiscard]] double cover(const Vec3& dir) const;
    /// Is the cell of a column towards `dir` (unit), `cell_m` thick, whose
    /// top is the sea's (at `sea_radius`), of ice? A function of these to
    /// the bit, so that chunks agree on the columns at their edges.
    [[nodiscard]] bool frozen(const Vec3& dir, double sea_radius, double cell_m) const;
    /// Times set() was called.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_.load(); }

private:
    mutable std::mutex mutex_;
    std::shared_ptr<const Cover> cover_;
    std::atomic<std::uint64_t> version_{0};
};

}  // namespace sphorex::terrain
