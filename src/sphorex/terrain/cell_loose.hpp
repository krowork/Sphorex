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
    enum class Phase : std::uint8_t { Firm, Strays, Leaves, LeavesAlone };
    DeepCellId from;
    Phase phase = Phase::Firm;
    CellSet seen;  ///< all joined to `from`
    Seeds next;
    /// Those loose around which strays are looked for, and what stands there.
    std::vector<DeepCellId> around;
    CellSet stand;
    /// Snow that lies on leaves alone, and that which something firm holds.
    CellSet carried, settled;
    /// Of the leaves around what is loose, how many cells away it is, and
    /// how many anything firm that stands: the nearest first.
    CellMap<int> from_loose, from_standing;
    std::queue<std::pair<DeepCellId, int>> leaves, standing;
    bool collapses = false;  ///< it was held, but too heavy: others may be now
    [[nodiscard]] bool looked_at(const DeepCellId& cell) const {
        return seen.contains(cell) || stand.contains(cell) || from_loose.contains(cell) || carried.contains(cell) ||
               settled.contains(cell);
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
    /// The strays and then the leaves. True if it is over.
    bool look_with(Search& search, std::vector<DeepCellId>& loose) const;
    /// All that goes: other leaves may have hung from those.
    void all_go(const Search& search, const std::vector<DeepCellId>& loose);

private:
    void begin_next();
    /// True if it is over, with what is loose in `loose`, if anything.
    bool look_on(std::vector<DeepCellId>& loose);
    bool look_firm();
    void look_strays(Search& search) const;
    /// Does it hold snow that lies on leaves alone? That goes with them, and
    /// holds none. All the snow joined to it is followed, once.
    bool is_carried(Search& search, const DeepCellId& cell, std::uint8_t contents) const;
    bool look_leaves(Search& search, std::vector<DeepCellId>& loose) const;
    bool look_leaves_alone(std::vector<DeepCellId>& loose);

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
