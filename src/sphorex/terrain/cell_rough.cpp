// What is loose and what bears, by blocks: see cell_rough.hpp.
#include "cell_rough.hpp"

#include "cell_mechanics.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>

namespace sphorex::terrain::fall {

namespace {

/// Of more, what the blocks hold is worked out again.
constexpr std::size_t kManyEdits = 50'000;

int finer_of(const DeepBall& ball) {
    int finer = 1;
    while (std::ldexp(ball.shell_thickness(), finer) < Rough::kBlockM) ++finer;
    return finer;
}

}  // namespace

Rough::Rough(Cells& cells)
    : fine_(cells),
      finer_(finer_of(cells.ball())),
      ball_({.radius = cells.ball().radius(), .depth = cells.ball().depth() - 2 * finer_}),
      cells_(ball_, [this](const DeepCellId& block) { return holds(block); },
             [this](std::span<const CellEdit> blocks) { crumble(blocks); }, cells.matters()),
      loose_(cells_),
      bearing_(cells_, loose_) {
    cells_.on_write = [this](std::span<const CellEdit>) { bearing_.begin_again(); };
}

DeepCellId Rough::block_of(const DeepCellId& cell) const noexcept {
    // The tops of both balls are the same; the number of their shells need not
    // be a multiple.
    const std::uint32_t from_top = (fine_.ball().num_shells() - 1 - cell.shell) >> finer_;
    DeepCellId block;
    block.path = cell.path >> (2 * finer_);
    block.shell = from_top < ball_.num_shells() ? ball_.num_shells() - 1 - from_top : 0;
    block.base = cell.base;
    block.depth = static_cast<std::uint8_t>(cell.depth - 2 * finer_);
    return block;
}

template <typename Take>
void Rough::each_in(const DeepCellId& block, const Take& take) const {
    const std::uint64_t columns = std::uint64_t{1} << (2 * finer_);
    const std::uint32_t top = fine_.ball().num_shells() - ((ball_.num_shells() - 1 - block.shell) << finer_);
    DeepCellId cell;
    cell.base = block.base;
    cell.depth = static_cast<std::uint8_t>(block.depth + 2 * finer_);
    for (std::uint64_t c = 0; c < columns; ++c) {
        cell.path = block.path << (2 * finer_) | c;
        for (std::uint32_t n = 1; n <= std::uint32_t{1} << finer_ && n <= top; ++n) {
            cell.shell = top - n;
            if (fine_.ball().shell_depth(cell.shell) == cell.depth) take(cell);
        }
    }
}

std::uint8_t Rough::holds(const DeepCellId& block) const {
    // Most are of one thing through and through, as an eighth of their cells tell.
    if (finer_ > 1) {
        std::optional<std::uint8_t> one;
        bool same = true;
        each_in(block, [&](const DeepCellId& cell) {
            if (!same || (5 * (cell.path & 7) + 3 * (cell.shell & 7)) % 8 != 0) return;
            const std::uint8_t contents = fine_.known(cell);
            same = !is_open(contents) && contents == one.value_or(contents);
            one = contents;
        });
        if (same && one) return *one;
    }
    std::array<std::uint32_t, 256> count{};
    std::uint32_t all = 0, firm = 0;
    each_in(block, [&](const DeepCellId& cell) {
        const std::uint8_t contents = fine_.known(cell);
        ++count[contents];
        ++all;
        if (is_firm(contents)) ++firm;
    });
    const auto most = [&](const auto& of) {
        std::uint8_t best = kAir;
        std::uint32_t n = 0;
        for (std::size_t c = 0; c < count.size(); ++c) {
            if (count[c] > n && of(static_cast<std::uint8_t>(c))) {
                n = count[c];
                best = static_cast<std::uint8_t>(c);
            }
        }
        return best;
    };
    // As the ground, where a band of other cells begins.
    if (all == 0) return static_cast<std::uint8_t>(DeepMaterial::Rock);
    if (2 * firm >= all) return most(is_firm);
    const std::uint8_t leaves = most(is_light);
    if (leaves != kAir) return leaves;
    // Too little of anything firm holds no more than leaves do: it goes with
    // what it is nearest to, and bear() tells whether that is held by it.
    if (firm > 0) return static_cast<std::uint8_t>(DeepMaterial::Leaves);
    return most(is_open);
}

void Rough::crumble(std::span<const CellEdit> blocks) {
    std::vector<CellEdit> edits;
    for (const CellEdit& block : blocks) {
        each_in(block.id, [&](const DeepCellId& cell) {
            if (is_firm(fine_.known(cell))) edits.push_back({cell, kAir});
        });
    }
    for (const CellEdit& edit : edits) crumbled_.push_back(edit.id);
    if (!edits.empty()) fine_.write(edits);
}

void Rough::forget_known() {
    cells_.forget_known();
    cells_.all_written();
}

void Rough::begin_again() {
    for (const DeepCellId& block : loose_.begin_again()) bearing_.bear(block);
    bearing_.begin_again();
}

void Rough::written(std::span<const CellEdit> edits) {
    if (edits.size() > kManyEdits) {
        cells_.forget_known();
        bearing_.begin_again();
        return;
    }
    std::optional<DeepCellId> last;
    for (const CellEdit& edit : edits) {
        const DeepCellId block = block_of(edit.id);
        if (last != block) cells_.forget(block);
        last = block;
    }
    bearing_.begin_again();
}

void Rough::edited(std::span<const DeepCellId> cells) {
    forget_known();
    begin_again();
    std::unordered_set<DeepCellId> blocks;
    for (const DeepCellId& cell : cells) {
        if (cell.depth == fine_.ball().depth()) blocks.insert(block_of(cell));
    }
    for (const DeepCellId& block : blocks) {
        const std::uint8_t contents = cells_.known(block);
        if (is_firm(contents)) {
            bearing_.bear(block);
            continue;
        }
        // What little is left in it holds nothing.
        for (const DeepCellId& next : cells_.beside(block)) {
            const std::uint8_t there = cells_.known(next);
            if (!is_open(there)) loose_.look_at(next, there);
            if (is_firm(there)) bearing_.bear(next);
        }
    }
}

void Rough::hold() { loose_.hold(last_); }

bool Rough::bear(const std::vector<DeepCellId>& joints, const std::vector<DeepCellId>& all) const {
    double tonnes = 0.0;
    Vec3 middle;
    for (const DeepCellId& cell : all) {
        const double its = fine_.tonnes_of(cell, fine_.known(cell));
        tonnes += its;
        middle += fine_.middle_of(cell) * its;
    }
    middle = middle / tonnes;
    Section section;
    for (const DeepCellId& cell : joints) {
        section.add(fine_.middle_of(cell), fine_.area_of(cell), fine_.matters()[fine_.known(cell)]);
    }
    const Vec3 up = middle.normalized(), from = middle - section.middle();
    Vec3 aside = from - up * dot(from, up);
    const bool wood = std::ranges::all_of(joints, [&](const DeepCellId& cell) { return is_wood(fine_.known(cell)); });
    const double lever = std::max(aside.length(), wood ? Bearing::kSway * std::abs(dot(from, up)) : 0.0);
    const Vec3 ahead = aside.length() > 1e-6 ? aside.normalized() : level_way(up);
    const Section::Bent across = section.bent(ahead);
    const double pressed = 1e-3 * CellFall::kGravity * tonnes / section.area();
    const double bent = 1e-3 * CellFall::kGravity * tonnes * lever * across.farthest / across.second;
    return bent + pressed <= section.crush() && bent - pressed <= section.strength();
}

std::optional<std::vector<DeepCellId>> Rough::look(std::vector<DeepCellId>& left) {
    if (loose_.done()) {
        std::vector<DeepCellId> blocks;
        (void)bearing_.look(blocks);
        left.insert(left.end(), crumbled_.begin(), crumbled_.end());
        crumbled_.clear();
        return std::nullopt;
    }
    std::optional<Loose::Found> found = loose_.look();
    if (!found) return std::nullopt;
    last_ = std::move(found->cells);
    const std::unordered_set<DeepCellId> blocks(last_.begin(), last_.end());
    std::vector<DeepCellId> all, joints;
    for (const DeepCellId& block : last_) {
        // Only by its sides may any of it be joined to what stays.
        const bool within = std::ranges::all_of(cells_.beside(block), [&](const DeepCellId& next) {
            return blocks.contains(next) || is_open(cells_.known(next));
        });
        each_in(block, [&](const DeepCellId& cell) {
            const std::uint8_t contents = fine_.known(cell);
            if (is_open(contents)) return;
            all.push_back(cell);
            if (within || !is_firm(contents)) return;
            for (const auto& [next, there] : fine_.joined(cell)) {
                if (!is_firm(there) || blocks.contains(block_of(next))) continue;
                joints.push_back(cell);
                return;
            }
        });
    }
    if (all.empty()) return std::nullopt;
    if (!joints.empty()) {
        if (!found->collapses && bear(joints, all)) {
            hold();
            return std::nullopt;
        }
        std::ranges::sort(joints);
        std::erase_if(all, [&](const DeepCellId& cell) { return std::ranges::binary_search(joints, cell); });
        std::vector<CellEdit> edits;
        for (const DeepCellId& cell : joints) edits.push_back({cell, kAir});
        left.insert(left.end(), joints.begin(), joints.end());
        fine_.write(edits);
        if (all.empty()) return std::nullopt;
    }
    if (found->collapses) bearing_.look_beside(last_);
    return all;
}

}  // namespace sphorex::terrain::fall
