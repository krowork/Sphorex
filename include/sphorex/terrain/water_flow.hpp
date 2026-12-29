// Sphorex terrain — the water that runs into the cells opened by an edit.
//
// Cells hold water or not: none is told how much. So water does not run out:
// a sea, a lake or a river fills what is dug beside it and keeps its level,
// and only the cells it gets to are changed (as edits, by who writes them).
//
// Rules. A cell opened (dug, or sloped) with water over it, or beside it
// through a side both have open, takes water. From each cell that takes it
// the water goes on down if the cell under it is open, and sideways if not;
// and up, if it is fed, but never over the water it comes from. The lowest
// cells are filled first, so a pit fills from its bottom. The open part of a slope
// takes water as a cell does (the wet shapes, cell_shape.hpp), and lets it
// through.
//
// Fed or not. Water joined to some of the terrain's own (a sea, a lake or a
// river) is fed by it: it fills a hole up to its level, kFedRun cells
// sideways from where it came in. Water that was poured is not: it falls,
// and spreads kPouredRun cells over what is solid. Each edit moves at most
// kMostCells, so that a sea let into a cave takes a while to stop, and does stop;
// another edit where it did lets it go on.
//
// Only air is open: water goes round plants. An overhang (a bottom shape)
// is as solid.
#pragma once

#include "sphorex/cell_shape.hpp"
#include "sphorex/deep_ball.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <queue>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::terrain {

/// The water on its way after some edits (see the top of this header), over
/// cells that it reads and writes through functions. For one thread.
class WaterFlow {
public:
    /// What a cell of the ball holds, its shape, and whether it is as the
    /// terrain has it, not edited.
    struct Cell {
        std::uint8_t contents = 0;
        CellShape shape = CellShape::Normal;
        bool natural = false;
        /// CellFill::rest: a slope with something of its own there takes none.
        std::uint8_t rest = kRestAsBeside;
    };
    using Read = std::function<Cell(const DeepCellId&)>;
    using Write = std::function<void(const DeepCellId&, std::uint8_t, CellShape)>;

    /// The ball must outlive it.
    WaterFlow(const DeepBall& ball, Read read, Write write);

    /// Cells were dug or sloped: the water beside them runs in.
    void opened(std::span<const DeepCellId> cells);
    /// Water was put in some cells: it falls and spreads.
    void poured(std::span<const DeepCellId> cells);
    /// Fills up to `most` cells. Returns how many it filled: fewer once the
    /// water is still.
    std::size_t step(std::size_t most);
    [[nodiscard]] bool still() const noexcept { return tasks_.empty(); }
    /// Cells the water is about to look at.
    [[nodiscard]] std::size_t waiting() const noexcept { return tasks_.size(); }

    /// Does a cell hold water, or its open part if it is sloped?
    [[nodiscard]] bool holds_water(const DeepCellId& cell) const;
    /// Is its water joined to the terrain's own, within kFedSearch cells?
    [[nodiscard]] bool fed(const DeepCellId& cell) const;

    static constexpr int kFedRun = 48;
    static constexpr int kPouredRun = 4;
    static constexpr std::size_t kMostCells = 8192;
    static constexpr std::size_t kFedSearch = 512;
    /// How far up the surface of the water is looked for, from where it runs in.
    static constexpr std::uint32_t kMostRise = 64;

private:
    /// A cell the water gets to.
    struct Task {
        DeepCellId cell;
        int run = 0;  ///< cells gone sideways
        bool fed = false;
        std::uint32_t level = 0;  ///< the shell of the surface, if fed
        std::uint64_t order = 0;
        std::shared_ptr<std::size_t> left;  ///< cells its edit may still fill
    };
    /// The lowest first, and then in order.
    struct Later {
        bool operator()(const Task& a, const Task& b) const noexcept {
            return a.cell.shell != b.cell.shell ? a.cell.shell > b.cell.shell : a.order > b.order;
        }
    };
    /// The cells across the sides of one that water may go through, both
    /// open there.
    [[nodiscard]] std::vector<DeepCellId> beside(const DeepCellId& cell) const;
    [[nodiscard]] std::optional<DeepCellId> over(const DeepCellId& cell) const;
    [[nodiscard]] std::optional<DeepCellId> under(const DeepCellId& cell) const;
    /// Has it room for water: air, or a slope under air?
    [[nodiscard]] bool open(const DeepCellId& cell) const;
    void fill(const DeepCellId& cell);
    /// A cell of the terrain's own water that a cell's is joined to.
    [[nodiscard]] std::optional<DeepCellId> spring_of(const DeepCellId& cell) const;
    /// The shell of the highest water over a cell that holds it, up to
    /// kMostRise over it.
    [[nodiscard]] std::uint32_t surface_over(DeepCellId cell) const;
    /// Has the water get to a cell, unless it already does from as near.
    void reach(const DeepCellId& cell, int run, const Task& from);
    void spread(const Task& task);

    const DeepBall& ball_;
    Read read_;
    Write write_;
    std::priority_queue<Task, std::vector<Task>, Later> tasks_;
    std::unordered_map<DeepCellId, int> reached_;  ///< and how much farther it may run
    std::uint64_t order_ = 0;
};

}  // namespace sphorex::terrain
