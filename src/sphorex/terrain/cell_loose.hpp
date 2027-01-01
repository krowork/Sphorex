// What nothing holds up any more, looked for a cell at a time: "What holds
// what" of cell_fall.hpp.
#pragma once

#include "cell_cells.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <queue>
#include <utility>
#include <vector>

namespace sphorex::terrain::fall {

/// What is being followed from a cell, to tell whether it is loose.
struct Search {
    enum class Phase : std::uint8_t { Firm, Strays, Leaves, LeavesAlone, LeafStrays };
    DeepCellId from;
    Phase phase = Phase::Firm;
    CellSet seen;  ///< all joined to `from`
    Seeds next;
    /// Those loose around which strays are looked for, and what stands there:
    /// what is firm, and once the leaves that go are known, leaves.
    std::vector<DeepCellId> around;
    CellSet stand;
    /// What is firm but stands on leaves alone (snow, a twig that no side joins
    /// to its tree), and what something else holds.
    CellSet carried, settled;
    CellSet held_snow;  ///< snow that lies on something firm, maybe a twig
    /// Of the leaves around what is loose, how many cells away it is, and
    /// how many anything firm that stands: the nearest first.
    CellMap<int> from_loose, from_standing;
    std::queue<std::pair<DeepCellId, int>> leaves, standing;
    /// Of those looked at, the ones with two open sides or more. Two cells that
    /// share an edge or a corner alone have such sides, which most of a crown
    /// has not.
    std::vector<DeepCellId> rim;
    void look_at_sides(const DeepCellId& cell, std::size_t joined) {
        if (joined <= 4) rim.push_back(cell);
    }
    /// All that goes, once the leaves are known, and leaves that touch it by a
    /// corner, too many to follow: to be looked at by themselves.
    CellSet goes;
    std::vector<DeepCellId> apart;
    bool collapses = false;  ///< it was held, but too heavy: others may be now
    [[nodiscard]] bool looked_at(const DeepCellId& cell) const {
        return seen.contains(cell) || stand.contains(cell) || from_loose.contains(cell) || carried.contains(cell) ||
               settled.contains(cell) || held_snow.contains(cell) ||
               goes.contains(cell);
    }
};

class Loose {
public:
    explicit Loose(const Cells& cells)
        : cells_(cells), most_cells_(CellFall::most_cells(cells.ball())), leaf_reach_(CellFall::leaf_reach(cells.ball())) {}

    /// A cell may be loose, of what it holds.
    void look_at(const DeepCellId& cell, std::uint8_t contents);
    /// All seen is: it was held, but too heavy. What goes with it is looked for.
    void look_at(Search collapsed);
    /// These rest on something as they are.
    void hold(const std::vector<DeepCellId>& cells) { held_.insert(cells.begin(), cells.end()); }
    /// What was held may be so no more.
    void let_go() {
        held_.clear();
        held_leaves_.clear();
    }
    /// What was found so far may not be so: from its beginning. Returns what had
    /// collapsed, to be weighed again.
    std::vector<DeepCellId> begin_again();
    [[nodiscard]] bool done() const noexcept { return firm_seeds_.empty() && leaf_seeds_.empty() && !looking_; }
    /// Follows one more cell. Returns what is loose together, once it is known.
    struct Found {
        std::vector<DeepCellId> cells;
        bool collapses = false;  ///< Search::collapses
    };
    std::optional<Found> look();

    // What goes with others, for who follows those by itself (Blow).
    /// All in `seen` is loose: what goes with it.
    static void look_for_strays(Search& search);
    /// The strays, then the leaves, and then theirs. True if it is over.
    bool look_with(Search& search, std::vector<DeepCellId>& loose) const;
    /// All that goes: other leaves may have hung from those.
    void all_go(const Search& search, const std::vector<DeepCellId>& loose);

private:
    void begin_next();
    /// True if it is over, with what is loose in `loose`, if anything.
    bool look_on(std::vector<DeepCellId>& loose);
    bool look_firm();
    void look_strays(Search& search) const;
    /// Is it firm, but stands on leaves alone? That goes with them, and holds
    /// none. All that is joined to it is followed, once.
    bool is_carried(Search& search, const DeepCellId& cell, std::uint8_t contents) const;
    /// Of them, the snow that touches nothing else firm by its sides.
    [[nodiscard]] bool is_carried_snow(Search& search, const DeepCellId& cell) const;
    /// And a few cells of anything that touch nothing else firm at all.
    [[nodiscard]] bool is_carried_twig(Search& search, const DeepCellId& cell) const;
    /// Of those around it, by a side, an edge or a corner, the ones in cells
    /// of its size.
    template <typename Take>
    void each_touching(const DeepCellId& cell, const Take& take) const;
    void look_leaves(Search& search) const;
    /// Leaves that touch those only by an edge or a corner, as the last of a
    /// bough may, joined to nothing that stays.
    static void look_for_leaf_strays(Search& search, const std::vector<DeepCellId>& goes);
    void look_leaf_strays(Search& search) const;
    bool look_leaves_alone();

    const Cells& cells_;
    std::size_t most_cells_;
    int leaf_reach_;
    Seeds firm_seeds_, leaf_seeds_;        ///< to be looked at
    CellSet held_;  ///< firm, and known to be held
    /// Leaves joined to some of those, until any more are let loose: a crown is
    /// followed once, not from each of its leaves.
    CellSet held_leaves_;
    std::optional<Search> looking_;
};

}  // namespace sphorex::terrain::fall
