// What nothing holds up: see cell_loose.hpp.
#include "cell_loose.hpp"

#include <algorithm>
#include <utility>

namespace sphorex::terrain::fall {

void Loose::look_at(const DeepCellId& cell, std::uint8_t contents) {
    (is_light(contents) ? leaf_seeds_ : firm_seeds_).insert(cell);
}

void Loose::look_at(Search collapsed) {
    collapsed.from = *collapsed.seen.begin();
    collapsed.collapses = true;
    look_for_strays(collapsed);
    looking_ = std::move(collapsed);
}

std::vector<DeepCellId> Loose::begin_again() {
    let_go();
    std::vector<DeepCellId> weigh;
    if (looking_ && looking_->collapses) {
        // Held, for all that is known: it is weighed again.
        weigh.assign(looking_->seen.begin(), looking_->seen.end());
    } else if (looking_) {
        (looking_->phase == Search::Phase::LeavesAlone ? leaf_seeds_ : firm_seeds_).insert(looking_->from);
    }
    looking_.reset();
    return weigh;
}

std::optional<Loose::Found> Loose::look() {
    if (!looking_) {
        begin_next();
        return std::nullopt;
    }
    Found found;
    if (!look_on(found.cells)) return std::nullopt;
    found.collapses = looking_->collapses;
    looking_.reset();
    if (found.cells.empty()) return std::nullopt;
    return found;
}

bool Loose::look_on(std::vector<DeepCellId>& loose) {
    switch (looking_->phase) {
        case Search::Phase::Firm: return look_firm();
        case Search::Phase::Strays:
        case Search::Phase::Leaves:
            if (!look_with(*looking_, loose)) return false;
            all_go(*looking_, loose);
            return true;
        case Search::Phase::LeavesAlone: break;
    }
    return look_leaves_alone(loose);
}

void Loose::begin_next() {
    // The firm ones first, which take their leaves with them; of them the
    // lowest, which find sooner that they are loose, with those over them.
    Seeds& seeds = firm_seeds_.empty() ? leaf_seeds_ : firm_seeds_;
    const DeepCellId from = *seeds.begin();
    const bool firm = &seeds == &firm_seeds_;
    seeds.erase(seeds.begin());
    const std::uint8_t holds = cells_.known(from);
    if (firm ? !is_firm(holds) || held_.contains(from) : !is_light(holds) || held_leaves_.contains(from)) return;
    looking_.emplace();
    looking_->from = from;
    looking_->phase = firm ? Search::Phase::Firm : Search::Phase::LeavesAlone;
    looking_->seen.insert(from);
    looking_->next.insert(from);
}

bool Loose::look_firm() {
    Search& s = *looking_;
    if (s.next.empty()) {
        // Snow alone, on leaves: it goes or stays as they do.
        if (std::ranges::all_of(s.seen, [&](const DeepCellId& c) { return is_snow(cells_.known(c)); })) {
            for (const DeepCellId& snow : s.seen) {
                for (const auto& [next, holds] : cells_.joined(snow)) {
                    if (!is_light(holds)) continue;
                    leaf_seeds_.insert(next);
                    return true;
                }
            }
        }
        // All of them are loose: now what goes with them.
        look_for_strays(s);
        return false;
    }
    const DeepCellId cell = *s.next.begin();
    s.next.erase(s.next.begin());
    const bool fixed = cells_.known(cell) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
    // Under it another band of cells begins, or the centre is.
    const bool last = cell.shell == 0 || cells_.ball().shell_depth(cell.shell - 1) != cell.depth;
    bool held = fixed || last || cell.shell + CellFall::kDeep <= s.from.shell || s.seen.size() > most_cells_;
    if (!held) {
        for (const auto& [next, holds] : cells_.joined(cell)) {
            if (!is_firm(holds)) continue;
            held = held || held_.contains(next);
            if (s.seen.insert(next).second) s.next.insert(next);
        }
    }
    if (held) held_.merge(s.seen);
    return held;
}

bool Loose::is_carried(Search& s, const DeepCellId& cell, std::uint8_t contents) const {
    if (!is_snow(contents) || s.settled.contains(cell)) return false;
    if (s.carried.contains(cell)) return true;
    std::vector<DeepCellId> with{cell};
    std::unordered_set<DeepCellId> found{cell};
    bool lies = false, held = false;
    for (std::size_t i = 0; i < with.size() && !held; ++i) {
        held = with.size() > most_cells_;
        for (const auto& [next, holds] : cells_.joined(with[i])) {
            if (is_light(holds)) {
                lies = true;
            } else if (!is_snow(holds)) {
                held = true;
            } else if (found.insert(next).second) {
                with.push_back(next);
            }
        }
    }
    const bool carried = lies && !held;
    (carried ? s.carried : s.settled).merge(found);
    return carried;
}

void Loose::look_for_strays(Search& s) {
    s.phase = Search::Phase::Strays;
    s.around.assign(s.seen.begin(), s.seen.end());
    std::ranges::sort(s.around);
}

void Loose::look_strays(Search& s) const {
    if (s.around.empty()) {
        s.phase = Search::Phase::Leaves;
        for (const DeepCellId& cell : s.seen) s.leaves.push({cell, 0});
        return;
    }
    const DeepCellId cell = s.around.back();
    s.around.pop_back();
    for (const DeepCellId& column : cells_.around(cell)) {
        for (int up = -1; up <= 1; ++up) {
            if ((up < 0 && column.shell == 0) || (up > 0 && column.shell + 1 >= cells_.ball().num_shells())) continue;
            DeepCellId near = column;
            near.shell = static_cast<std::uint32_t>(static_cast<int>(near.shell) + up);
            // Where cells of another size begin, it does without.
            if (cells_.ball().shell_depth(near.shell) != near.depth) continue;
            const std::uint8_t there = cells_.known(near);
            if (s.seen.contains(near) || s.stand.contains(near) || !is_firm(there)) continue;
            if (is_carried(s, near, there)) continue;  // it goes with its leaves
            std::vector<DeepCellId> with{near};
            std::unordered_set<DeepCellId> found{near};
            bool stands = false;
            for (std::size_t i = 0; i < with.size() && !stands; ++i) {
                for (const auto& [next, holds] : cells_.joined(with[i])) {
                    if (!is_firm(holds) || s.seen.contains(next)) continue;
                    stands = stands || s.stand.contains(next) || with.size() >= CellFall::kMostStray;
                    if (found.insert(next).second) with.push_back(next);
                }
            }
            if (stands) {
                s.stand.merge(found);
                continue;
            }
            s.around.insert(s.around.end(), with.begin(), with.end());
            s.seen.merge(found);
        }
    }
}

bool Loose::look_with(Search& s, std::vector<DeepCellId>& loose) const {
    if (s.phase != Search::Phase::Strays) return look_leaves(s, loose);
    look_strays(s);
    return false;
}

bool Loose::look_leaves(Search& s, std::vector<DeepCellId>& loose) const {
    // Out from what is loose, twice as far as it may take leaves: so what
    // stands near any of those is found.
    if (!s.leaves.empty()) {
        const auto [cell, away] = s.leaves.front();
        s.leaves.pop();
        if (away >= 2 * leaf_reach_ || s.from_loose.size() > CellFall::kLeavesToFirm * most_cells_) return false;
        for (const auto& [next, holds] : cells_.joined(cell)) {
            if (is_light(holds) || (!s.seen.contains(next) && is_carried(s, next, holds))) {
                if (s.from_loose.try_emplace(next, away + 1).second) s.leaves.push({next, away + 1});
            } else if (away > 0 && is_firm(holds) && !s.seen.contains(next)) {
                if (s.from_standing.try_emplace(cell, 1).second) s.standing.push({cell, 1});
            }
        }
        return false;
    }
    // And back from what stands, through the same leaves.
    if (!s.standing.empty()) {
        const auto [cell, away] = s.standing.front();
        s.standing.pop();
        for (const auto& [next, holds] : cells_.joined(cell)) {
            if (s.from_loose.contains(next) && s.from_standing.try_emplace(next, away + 1).second) {
                s.standing.push({next, away + 1});
            }
        }
        return false;
    }
    loose.assign(s.seen.begin(), s.seen.end());
    for (const auto& [cell, away] : s.from_loose) {
        const auto other = s.from_standing.find(cell);
        if (away <= leaf_reach_ && (other == s.from_standing.end() || away <= other->second)) {
            loose.push_back(cell);
        }
    }
    return true;
}

void Loose::all_go(const Search& s, const std::vector<DeepCellId>& loose) {
    held_leaves_.clear();
    for (const auto& [cell, away] : s.from_loose) {
        // Those no farther than that go too.
        if (away > leaf_reach_ && !s.from_standing.contains(cell)) (s.carried.contains(cell) ? firm_seeds_ : leaf_seeds_).insert(cell);
    }
    for (const DeepCellId& cell : loose) {
        firm_seeds_.erase(cell);
        leaf_seeds_.erase(cell);
    }
}

bool Loose::look_leaves_alone(std::vector<DeepCellId>& loose) {
    Search& s = *looking_;
    if (s.next.empty()) {
        loose.assign(s.seen.begin(), s.seen.end());
        held_leaves_.clear();
        for (const DeepCellId& cell : loose) {
            firm_seeds_.erase(cell);
            leaf_seeds_.erase(cell);
        }
        return true;
    }
    const DeepCellId cell = *s.next.begin();
    s.next.erase(s.next.begin());
    bool held = s.seen.size() > most_cells_;
    for (const auto& [next, holds] : cells_.joined(cell)) {
        const bool goes = is_light(holds) || is_carried(s, next, holds);
        if (is_firm(holds) && !goes && !held) {
            held = held_.contains(next);
            if (!held) {
                // It may stand on nothing but leaves itself, as a trunk cut
                // under them: that first, and then these again.
                firm_seeds_.insert(next);
                leaf_seeds_.insert(s.from);
                return true;
            }
        }
        held = held || (is_light(holds) && held_leaves_.contains(next));
        if (goes && s.seen.insert(next).second) s.next.insert(next);
    }
    if (held) {
        for (const DeepCellId& seen : s.seen) {
            leaf_seeds_.erase(seen);
            if (is_light(cells_.known(seen))) held_leaves_.insert(seen);
        }
    }
    return held;
}

}  // namespace sphorex::terrain::fall
