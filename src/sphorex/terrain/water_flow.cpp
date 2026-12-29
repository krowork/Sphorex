#include "sphorex/terrain/water_flow.hpp"

#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <algorithm>
#include <deque>
#include <unordered_set>

namespace sphorex::terrain {

namespace {

constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);

/// Is the side of a cell across from its corner `e` open to water, in part
/// at least?
bool side_open(const WaterFlow::Cell& cell, std::size_t e) {
    if (cell.contents == kAir || cell.contents == kWater) return true;
    if (!is_top_shape(cell.shape)) return false;
    return (collapsed_corners(cell.shape) & ~(1u << e)) != 0;
}

}  // namespace

WaterFlow::WaterFlow(const DeepBall& ball, Read read, Write write)
    : ball_(ball), read_(std::move(read)), write_(std::move(write)) {}

std::optional<DeepCellId> WaterFlow::over(const DeepCellId& cell) const {
    DeepCellId next = cell;
    if (++next.shell >= ball_.num_shells() || ball_.shell_depth(next.shell) != cell.depth) return std::nullopt;
    return next;
}

std::optional<DeepCellId> WaterFlow::under(const DeepCellId& cell) const {
    if (cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth) return std::nullopt;
    DeepCellId next = cell;
    --next.shell;
    return next;
}

std::vector<DeepCellId> WaterFlow::beside(const DeepCellId& cell) const {
    std::vector<DeepCellId> out;
    const Cell own = read_(cell);
    // The first three are across the edges, in order.
    const std::vector<ChunkCell> next = neighbour_cells(ball_, ball_.cell_of(cell));
    for (std::size_t e = 0; e < 3; ++e) {
        if (!side_open(own, e)) continue;
        const DeepCellId id = ball_.first_cell(next[e]);
        const Cell there = read_(id);
        if (there.contents != kAir && there.contents != kWater) {
            if (!is_top_shape(there.shape)) continue;
            // Which of its sides this is.
            const std::vector<ChunkCell> back = neighbour_cells(ball_, next[e]);
            std::size_t side = 0;
            while (side < 3 && ball_.first_cell(back[side]) != cell) ++side;
            if (side == 3 || !side_open(there, side)) continue;
        }
        out.push_back(id);
    }
    return out;
}

namespace {
std::uint8_t bottom_of(const WaterFlow::Cell& c) { return CellFill{c.contents, c.shape, c.rest}.at_bottom(); }
}  // namespace

bool WaterFlow::holds_water(const DeepCellId& cell) const {
    const Cell c = read_(cell);
    if (c.contents == kWater) return true;
    if (c.contents == kAir || !is_top_shape(c.shape) || c.rest != kRestAsBeside) return false;
    const std::optional<DeepCellId> top = over(cell);
    const std::uint8_t holds = top ? bottom_of(read_(*top)) : kAir;
    return holds == kWater || (holds == kAir && is_wet_shape(c.shape));
}

bool WaterFlow::open(const DeepCellId& cell) const {
    const Cell c = read_(cell);
    if (c.contents == kAir) return true;
    if (c.contents == kWater || !is_top_shape(c.shape) || is_wet_shape(c.shape) || c.rest != kRestAsBeside) return false;
    const std::optional<DeepCellId> top = over(cell);
    return !top || bottom_of(read_(*top)) == kAir;
}

void WaterFlow::fill(const DeepCellId& cell) {
    const Cell c = read_(cell);
    if (c.contents == kAir) {
        write_(cell, kWater, CellShape::Normal);
    } else {
        write_(cell, c.contents, wet_shape(c.shape));
    }
}

bool WaterFlow::fed(const DeepCellId& cell) const { return spring_of(cell).has_value(); }

std::optional<DeepCellId> WaterFlow::spring_of(const DeepCellId& cell) const {
    std::deque<DeepCellId> waiting{cell};
    std::unordered_set<DeepCellId> seen{cell};
    for (std::size_t looked = 0; !waiting.empty() && looked < kFedSearch; ++looked) {
        const DeepCellId at = waiting.front();
        waiting.pop_front();
        if (!holds_water(at)) continue;
        // A slope's own water, not that of an edit over it.
        const Cell c = read_(at);
        if (c.natural && (c.contents == kWater || is_wet_shape(c.shape))) return at;
        std::vector<DeepCellId> next = beside(at);
        if (const auto top = over(at)) next.push_back(*top);
        if (const auto bottom = under(at)) next.push_back(*bottom);
        for (const DeepCellId& id : next) {
            if (seen.insert(id).second) waiting.push_back(id);
        }
    }
    return std::nullopt;
}

std::uint32_t WaterFlow::surface_over(DeepCellId cell) const {
    for (std::uint32_t k = 0; k < kMostRise; ++k) {
        const std::optional<DeepCellId> top = over(cell);
        if (!top || !holds_water(*top)) break;
        cell = *top;
    }
    return cell.shell;
}

void WaterFlow::reach(const DeepCellId& cell, int run, const Task& from) {
    const int farther = (from.fed ? kFedRun : kPouredRun) - run;
    const auto [found, first] = reached_.try_emplace(cell, farther);
    if (!first) {
        if (found->second >= farther) return;
        found->second = farther;
    }
    tasks_.push({cell, run, from.fed, from.level, order_++, from.left});
}

void WaterFlow::opened(std::span<const DeepCellId> cells) {
    Task edit;
    edit.left = std::make_shared<std::size_t>(kMostCells);
    for (const DeepCellId& cell : cells) {
        reached_.erase(cell);
        if (!open(cell)) continue;
        std::vector<DeepCellId> from = beside(cell);
        if (const auto top = over(cell); top && bottom_of(read_(*top)) == kWater) from.push_back(*top);
        bool any = false;
        edit.fed = false;
        for (const DeepCellId& id : from) {
            if (!holds_water(id)) continue;
            any = true;
            if (const auto spring = spring_of(id)) {
                edit.fed = true;
                edit.level = std::max(surface_over(id), surface_over(*spring));
                break;
            }
        }
        if (any) reach(cell, 0, edit);
    }
}

void WaterFlow::poured(std::span<const DeepCellId> cells) {
    Task edit;
    edit.left = std::make_shared<std::size_t>(kMostCells);
    for (const DeepCellId& cell : cells) {
        reached_.erase(cell);
        reach(cell, 0, edit);
    }
}

void WaterFlow::spread(const Task& task) {
    const DeepCellId& cell = task.cell;
    bool held = true;  // by what is under it, and so it goes sideways
    if (read_(cell).contents == kWater) {
        if (const auto below = under(cell)) {
            const Cell b = read_(*below);
            if (b.contents == kAir) {
                // Down first; and here again once that is full.
                reach(*below, task.run, task);
                tasks_.push({cell, task.run, task.fed, task.level, order_++, task.left});
                return;
            }
            const bool slope = b.contents != kWater && is_top_shape(b.shape) && b.rest == kRestAsBeside;
            if (slope) reach(*below, task.run, task);  // its open part is full now
            held = task.fed || (b.contents != kWater && !slope);
        }
    }
    if (task.fed && cell.shell < task.level) {
        if (const auto top = over(cell); top && open(*top) && bottom_of(read_(*top)) == kAir) reach(*top, task.run, task);
    }
    if (!held || task.run >= (task.fed ? kFedRun : kPouredRun)) return;
    for (const DeepCellId& next : beside(cell)) {
        if (open(next)) reach(next, task.run + 1, task);
    }
}

std::size_t WaterFlow::step(std::size_t most) {
    std::size_t filled = 0;
    while (filled < most && !tasks_.empty()) {
        const Task task = tasks_.top();
        tasks_.pop();
        if (open(task.cell)) {
            if (*task.left == 0) {
                reached_.erase(task.cell);  // for the water of another edit
                continue;
            }
            --*task.left;
            fill(task.cell);
            ++filled;
        }
        // Unless something was put there meanwhile, or its edit is done.
        if (*task.left > 0 && holds_water(task.cell)) spread(task);
    }
    if (tasks_.empty()) reached_.clear();
    return filled;
}

}  // namespace sphorex::terrain
