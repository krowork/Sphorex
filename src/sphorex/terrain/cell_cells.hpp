// The cells of the ball as the parts of CellFall read and write them (see
// cell_fall.hpp): what each holds, kept while it is looked at from all around;
// what is firm at a place; and how what stops goes into them.
#pragma once

#include "cell_fall_parts.hpp"
#include "sphorex/terrain/cell_fall.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace sphorex::terrain::fall {

class Cells {
public:
    Cells(const DeepBall& ball, CellFall::Read read, CellFall::Write write, const Matters& matters);

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }
    [[nodiscard]] const Matters& matters() const noexcept { return matters_; }

    /// What a cell holds, kept while the search goes on: each is asked for
    /// from all around it, and to work one out of the terrain takes long.
    const CellFill& known(const DeepCellId& cell) const;
    /// Others may have written: all is asked for again.
    void forget_known() { known_.clear(); }
    void forget_firm() { firm_.clear(); }
    /// What was written is where read_() finds it by now.
    void all_written() { written_.clear(); }
    void write(std::span<const CellEdit> edits);
    /// What they hold, asked for now, as parts of a piece.
    [[nodiscard]] std::vector<FallingPiece::Part> held_in(std::span<const DeepCellId> cells) const;
    /// Has what stopped be cells of the ball again, all that does at once: what is
    /// firm goes where nothing firm is, or in what a slope leaves if it fills
    /// that; leaves, where there is nothing or, if they are `over_leaves`, but
    /// leaves. Returns those there are, as they are.
    std::vector<FallingPiece::Part> lie(std::span<const FallingPiece::Part> parts, bool over_leaves);

    [[nodiscard]] std::vector<DeepCellId> beside(const DeepCellId& cell) const;
    /// It and those of its level that share a corner with it.
    [[nodiscard]] std::vector<DeepCellId> around(const DeepCellId& cell) const;
    /// Of those beside it, the ones it is joined to, and what they hold.
    struct Joined {
        DeepCellId cell;
        std::uint8_t contents = 0;
    };
    [[nodiscard]] std::vector<Joined> joined(const DeepCellId& cell) const;
    /// The cell that fills what a shape leaves of one, over it or under it, if
    /// any does.
    [[nodiscard]] std::optional<DeepCellId> beside_rest(const DeepCellId& cell, CellShape shape) const;
    /// Does nothing go on under it?
    [[nodiscard]] bool is_last(const DeepCellId& cell) const;

    /// The cell that has something firm at a place, if any: over a slope there
    /// is room.
    [[nodiscard]] std::optional<DeepCellId> firm_at(const Vec3& place) const;
    /// That and whether there is water, asked for each time: what was read
    /// is kept only while nothing is being written, and what flies goes on
    /// meanwhile.
    [[nodiscard]] bool firm_now(const Vec3& place) const;
    [[nodiscard]] bool wet_now(const Vec3& place) const;

    /// Of a whole cell of water, how much weighs what is in a cell, and how
    /// much water it takes the place of.
    [[nodiscard]] double weight_of(const CellFill& fill) const;
    [[nodiscard]] double share_of(const CellFill& fill) const;
    /// What a cell weighs with that in it (t).
    [[nodiscard]] double tonnes_of(const DeepCellId& cell, const CellFill& fill) const;

    /// Called once something was written: what was being worked out from what
    /// was there is not so any more.
    std::function<void()> on_write;

private:
    /// Has a cell something firm at a place in it, by what `read` tells of each?
    template <typename Look>
    [[nodiscard]] bool firm_in(const DeepCellId& cell, const Vec3& place, const Look& read) const;
    /// Has it a slope, with air or water in what that leaves?
    [[nodiscard]] bool open_rest(const DeepCellId& cell) const;
    template <typename Look>
    [[nodiscard]] bool open_rest(const DeepCellId& cell, const Look& read) const;
    /// Has what the slopes of a piece that lies down leave stay open, where
    /// what was there already, as the ground under it, would fill it.
    void keep_rests_open(std::vector<CellEdit>& edits) const;

    /// What a cell holds, asked for now, or as it was written if it may not be yet.
    [[nodiscard]] CellFill now(const DeepCellId& cell) const;

    const DeepBall& ball_;
    Matters matters_;
    CellFall::Read read_;
    CellFall::Write write_;
    mutable std::unordered_map<DeepCellId, CellFill> known_;
    std::unordered_map<DeepCellId, CellFill> written_;  ///< since the last step()
    /// Which cells are firm, kept from one step to the next too: the water that
    /// runs meanwhile changes none.
    mutable std::unordered_map<DeepCellId, bool> firm_;
};

}  // namespace sphorex::terrain::fall
