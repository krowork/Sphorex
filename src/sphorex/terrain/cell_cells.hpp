// The cells of the ball as the parts of CellFall read and write them (see
// cell_fall.hpp): what each holds, kept while it is looked at from all around;
// what is firm at a place; and how what stops goes into them.
#pragma once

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

/// What cells hold, by cell: far quicker to look in than a map of the standard
/// library's, for what is asked for from all around each of a million of them.
class KnownCells {
public:
    static constexpr std::uint16_t kUnknown = 0x100;
    /// What it holds, or kUnknown: where to write it, until another is asked for.
    [[nodiscard]] std::uint16_t& at(const DeepCellId& cell);
    /// The same, only to be read.
    [[nodiscard]] std::uint16_t find(const DeepCellId& cell) const noexcept {
        return used_ == 0 ? kUnknown : slots_[slot_of(cell)].contents;
    }
    /// It is not known any more.
    void forget(const DeepCellId& cell);
    void clear();
    /// Room for so many more, made once.
    void reserve(std::size_t more);
    [[nodiscard]] std::size_t size() const noexcept { return used_; }

private:
    struct Slot {
        DeepCellId cell;
        std::uint16_t contents = kUnknown;
        bool used = false;
    };
    [[nodiscard]] std::size_t slot_of(const DeepCellId& cell) const noexcept;
    std::vector<Slot> slots_;  ///< a power of two of them
    std::size_t used_ = 0;     ///< those forgotten too
};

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
    void forget(const DeepCellId& cell) { known_.forget(cell); }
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

    [[nodiscard]] std::vector<DeepCellId> beside(const DeepCellId& cell) const;
    /// It and those of its level that share a corner with it.
    [[nodiscard]] std::vector<DeepCellId> around(const DeepCellId& cell) const;
    /// Of those beside it, the ones it is joined to, and what they hold.
    struct Joined {
        DeepCellId cell;
        std::uint8_t contents = 0;
    };
    [[nodiscard]] std::vector<Joined> joined(const DeepCellId& cell) const;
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
    mutable std::unordered_map<DeepCellId, bool> firm_;
    mutable std::unordered_map<DeepCellId, Column> columns_;  ///< by their cell of shell 0
};

}  // namespace sphorex::terrain::fall
