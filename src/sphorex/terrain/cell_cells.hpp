// The cells of the ball as the parts of CellFall read and write them (see
// cell_fall.hpp): what each holds, kept while it is looked at from all around;
// what is firm at a place; and how what stops goes into them.
#pragma once

#include "cell_blocks.hpp"
#include "cell_fall_parts.hpp"
#include "cell_locator.hpp"
#include "sphorex/terrain/cell_fall.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace sphorex::terrain::fall {

/// What cells hold, by cell.
using KnownCells = CellMap<std::uint8_t>;

class Cells {
public:
    Cells(const DeepBall& ball, CellFall::Read read, CellFall::Write write, const Matters& matters);

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }
    [[nodiscard]] const Matters& matters() const noexcept { return matters_; }

    /// What a cell holds, kept while the search goes on: each is asked for
    /// from all around it, and to work one out of the terrain takes long.
    std::uint8_t known(const DeepCellId& cell) const;
    /// What it holds, asked for now, or as it was written if it may not be yet.
    [[nodiscard]] std::uint8_t now(const DeepCellId& cell) const;
    /// Others may have written: all is asked for again.
    void forget_known() { known_.clear(); }
    void forget(const DeepCellId& cell) { known_.erase(cell); }
    void forget_firm() { firm_.clear(); }
    /// What was written is where read_() finds it by now.
    void all_written() {
        written_.clear();
        written_before_.clear();
    }
    void write(std::span<const CellEdit> edits);
    /// The same for very many, with what they are as another thread has it by cell.
    void write(std::span<const CellEdit> edits, KnownCells as_written);
    /// What they hold, asked for now, as parts of a piece.
    [[nodiscard]] std::vector<FallingPiece::Part> held_in(std::span<const DeepCellId> cells) const;
    /// Has what stopped be cells of the ball again, all that does at once: what is
    /// firm goes where nothing firm is; leaves, where there is nothing or, if they are `over_leaves`, but
    /// leaves. Returns those there are, as they are.
    std::vector<FallingPiece::Part> lie(std::span<const FallingPiece::Part> parts, bool over_leaves);

    /// As those of cell_fall_parts.hpp and DeepBall's, for one thread: the cells
    /// over each other share a quad, which is worked out from the top of the
    /// ball, and what is near each other is in the same larger one.
    [[nodiscard]] const SphericalQuad& quad(const DeepCellId& cell) const { return column(cell).quad; }
    [[nodiscard]] Vec3 middle_of(const DeepCellId& cell) const;
    [[nodiscard]] double area_of(const DeepCellId& cell) const;
    [[nodiscard]] std::optional<DeepCellId> locate(const Vec3& place) const { return locator_.locate(place); }
    /// All is still: they are let go.
    void forget_columns();

    [[nodiscard]] BySide<DeepCellId> beside(const DeepCellId& cell) const { return cells_beside(ball_, cell); }
    /// It and those of its level that share a corner with it.
    [[nodiscard]] std::vector<DeepCellId> around(const DeepCellId& cell) const;
    /// Of those beside it, the ones it is joined to, and what they hold.
    struct Joined {
        DeepCellId cell;
        std::uint8_t contents = 0;
    };
    [[nodiscard]] BySide<Joined> joined(const DeepCellId& cell) const;
    /// Does nothing go on under it?
    [[nodiscard]] bool is_last(const DeepCellId& cell) const;

    /// The cell that has something firm at a place, if any.
    [[nodiscard]] std::optional<DeepCellId> firm_at(const Vec3& place) const;
    /// That and whether there is water, asked for each time: what was read
    /// is kept only while nothing is being written, and what flies goes on
    /// meanwhile.
    [[nodiscard]] bool firm_now(const Vec3& place) const;
    [[nodiscard]] bool wet_now(const Vec3& place) const;

    /// Of a whole cell of water, how much weighs what is in a cell, and how
    /// much water it takes the place of.
    [[nodiscard]] double weight_of(std::uint8_t contents) const;
    [[nodiscard]] double share_of(std::uint8_t contents) const;
    /// What a cell weighs with that in it (t).
    [[nodiscard]] double tonnes_of(const DeepCellId& cell, std::uint8_t contents) const;

    /// Called once something was written: what was being worked out from what
    /// was there is not so any more.
    std::function<void(std::span<const CellEdit>)> on_write;

private:
    /// The cells over each other.
    struct Column {
        SphericalQuad quad;
        Vec3 middle;        ///< unit
        double area = 0.0;  ///< on the unit sphere
        std::vector<DeepCellId> around;  ///< around(), of any shell, once asked for
    };
    /// Those of a larger quad, worked out together from it: one takes nearly as
    /// long, from the top of the ball.
    static constexpr int kQuarterings = 3;
    using Columns = std::vector<Column>;
    Column& column(const DeepCellId& cell) const;

    const DeepBall& ball_;
    mutable Locator locator_;
    Matters matters_;
    CellFall::Read read_;
    CellFall::Write write_;
    mutable KnownCells known_;
    KnownCells written_;  ///< until all_written()
    std::vector<KnownCells> written_before_;  ///< and before those, the last at the end
    /// Which cells are firm, kept from one step to the next too: the water that
    /// runs meanwhile changes none.
    mutable CellMap<bool> firm_;
    mutable std::unordered_map<DeepCellId, Columns> columns_;  ///< by the larger quad, of shell 0
    mutable DeepCellId last_quad_;           ///< the last asked for, and
    mutable Columns* last_columns_ = nullptr;  ///< its columns, if any
};

}  // namespace sphorex::terrain::fall
