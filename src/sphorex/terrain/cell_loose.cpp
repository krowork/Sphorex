// What nothing holds up: see cell_loose.hpp.
#include "cell_loose.hpp"

#include <algorithm>
#include <utility>

namespace sphorex::terrain::fall {

void Loose::look_at(const DeepCellId& cell, std::uint8_t contents) {
    (is_light(contents) ? leaf_seeds_ : firm_seeds_).insert(cell);
}

void Loose::look_at(Search collapsed) {
    collapsed.from = collapsed.seen.all().front();
    collapsed.collapses = true;
    look_for_strays(collapsed);
    looking_ = std::move(collapsed);
}

std::vector<DeepCellId> Loose::begin_again() {
    let_go();
    std::vector<DeepCellId> weigh;
    if (looking_ && looking_->collapses) {
        // Held, for all that is known: it is weighed again.
        weigh = looking_->seen.all();
    } else if (looking_) {
        look_at(looking_->from, cells_.known(looking_->from));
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
        case Search::Phase::LeafStrays:
            if (!look_with(*looking_, loose)) return false;
            all_go(*looking_, loose);
            return true;
        case Search::Phase::LeavesAlone: break;
    }
    return look_leaves_alone();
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
        const std::vector<DeepCellId> seen = s.seen.all();
        if (std::ranges::all_of(seen, [&](const DeepCellId& c) { return is_snow(cells_.known(c)); })) {
            for (const DeepCellId& snow : seen) {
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
            if (s.seen.insert(next)) s.next.insert(next);
        }
    }
    if (held) held_.insert_all(s.seen);
    return held;
}

template <typename Take>
void Loose::each_touching(const DeepCellId& cell, const Take& take) const {
    for (const DeepCellId& column : cells_.around(cell)) {
        for (int up = -1; up <= 1; ++up) {
            if ((up < 0 && column.shell == 0) || (up > 0 && column.shell + 1 >= cells_.ball().num_shells())) continue;
            DeepCellId near = column;
            near.shell = static_cast<std::uint32_t>(static_cast<int>(near.shell) + up);
            // Where cells of another size begin, it does without.
            if (cells_.ball().shell_depth(near.shell) == near.depth) take(near);
        }
    }
}

bool Loose::is_carried(Search& s, const DeepCellId& cell, std::uint8_t contents) const {
    if (!is_firm(contents) || s.settled.contains(cell)) return false;
    return (is_snow(contents) && is_carried_snow(s, cell)) || s.carried.contains(cell) || is_carried_twig(s, cell);
}

bool Loose::is_carried_snow(Search& s, const DeepCellId& cell) const {
    if (s.held_snow.contains(cell)) return false;
    if (s.carried.contains(cell)) return true;
    std::vector<DeepCellId> with{cell};
    CellSet found;
    found.insert(cell);
    bool lies = false, held = false;
    for (std::size_t i = 0; i < with.size() && !held; ++i) {
        held = with.size() > most_cells_;
        for (const auto& [next, holds] : cells_.joined(with[i])) {
            if (is_light(holds)) {
                lies = true;
            } else if (!is_snow(holds)) {
                held = true;
            } else if (found.insert(next)) {
                with.push_back(next);
            }
        }
    }
    const bool carried = lies && !held;
    (carried ? s.carried : s.held_snow).insert_all(found);
    return carried;
}

bool Loose::is_carried_twig(Search& s, const DeepCellId& cell) const {
    // By corners too: a branch of a tree that stands may be joined to it so.
    std::vector<DeepCellId> with{cell};
    CellSet found;
    found.insert(cell);
    bool held = false;
    for (std::size_t i = 0; i < with.size() && !held; ++i) {
        each_touching(with[i], [&](const DeepCellId& near) {
            if (held || s.seen.contains(near) || !is_firm(cells_.known(near))) return;
            held = s.settled.contains(near) || held_.contains(near) || with.size() >= CellFall::kMostStray;
            if (found.insert(near)) with.push_back(near);
        });
    }
    (held ? s.settled : s.carried).insert_all(found);
    return !held;
}

void Loose::look_for_strays(Search& s) {
    s.phase = Search::Phase::Strays;
    s.around = s.seen.all();
    std::ranges::sort(s.around);
}

void Loose::look_strays(Search& s) const {
    if (s.around.empty()) {
        s.phase = Search::Phase::Leaves;
        s.seen.each([&](const DeepCellId& cell) { s.leaves.push({cell, 0}); });
        return;
    }
    const DeepCellId cell = s.around.back();
    s.around.pop_back();
    each_touching(cell, [&](const DeepCellId& near) {
        const std::uint8_t there = cells_.known(near);
        if (s.seen.contains(near) || s.stand.contains(near) || !is_firm(there)) return;
        if (is_snow(there) && is_carried_snow(s, near)) return;  // it goes with its leaves
        std::vector<DeepCellId> with{near};
        CellSet found;
        found.insert(near);
        bool stands = false;
        for (std::size_t i = 0; i < with.size() && !stands; ++i) {
            for (const auto& [next, holds] : cells_.joined(with[i])) {
                if (!is_firm(holds) || s.seen.contains(next)) continue;
                stands = stands || s.stand.contains(next) || with.size() >= CellFall::kMostStray;
                if (found.insert(next)) with.push_back(next);
            }
        }
        if (stands) {
            s.stand.insert_all(found);
            return;
        }
        s.around.insert(s.around.end(), with.begin(), with.end());
        s.seen.insert_all(found);
    });
}

bool Loose::look_with(Search& s, std::vector<DeepCellId>& loose) const {
    if (s.phase == Search::Phase::Strays) {
        look_strays(s);
    } else if (s.phase == Search::Phase::Leaves) {
        look_leaves(s);
    } else if (!s.around.empty()) {
        look_leaf_strays(s);
    } else {
        loose = s.goes.all();
        return true;
    }
    return false;
}

void Loose::look_leaves(Search& s) const {
    // Out from what is loose, twice as far as it may take leaves: so what
    // stands near any of those is found.
    if (!s.leaves.empty()) {
        const auto [cell, away] = s.leaves.front();
        s.leaves.pop();
        if (away >= 2 * leaf_reach_ || s.from_loose.size() > CellFall::kLeavesToFirm * most_cells_) return;
        const auto joined = cells_.joined(cell);
        s.look_at_sides(cell, joined.count);
        for (const auto& [next, holds] : joined) {
            if (is_light(holds) || (!s.seen.contains(next) && is_carried(s, next, holds))) {
                if (s.from_loose.try_emplace(next, away + 1).second) s.leaves.push({next, away + 1});
            } else if (away > 0 && is_firm(holds) && !s.seen.contains(next)) {
                if (s.from_standing.try_emplace(cell, 1).second) s.standing.push({cell, 1});
            }
        }
        return;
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
        return;
    }
    std::vector<DeepCellId> goes = s.seen.all();
    s.from_loose.each([&](const DeepCellId& cell, int away) {
        const int* other = s.from_standing.find(cell);
        if (away <= leaf_reach_ && (other == nullptr || away <= *other)) goes.push_back(cell);
    });
    look_for_leaf_strays(s, goes);
}

void Loose::look_for_leaf_strays(Search& s, const std::vector<DeepCellId>& goes) {
    s.phase = Search::Phase::LeafStrays;
    s.goes.insert(goes.begin(), goes.end());
    s.around = std::move(s.rim);
    std::erase_if(s.around, [&](const DeepCellId& cell) { return !s.goes.contains(cell); });
    s.stand.clear();
}

void Loose::look_leaf_strays(Search& s) const {
    const DeepCellId cell = s.around.back();
    s.around.pop_back();
    const auto known = [&](const DeepCellId& leaf) { return s.goes.contains(leaf) || s.stand.contains(leaf) || s.from_loose.contains(leaf); };
    each_touching(cell, [&](const DeepCellId& near) {
        if (!is_light(cells_.known(near)) || known(near)) return;
        std::vector<DeepCellId> with{near};
        CellSet found;
        found.insert(near);
        bool stands = false, many = false;
        for (std::size_t i = 0; i < with.size() && !stands && !many; ++i) {
            for (const auto& [next, holds] : cells_.joined(with[i])) {
                if (s.goes.contains(next)) continue;
                stands = stands || known(next) || (is_firm(holds) && !is_carried(s, next, holds));
                if (found.insert(next)) with.push_back(next);
            }
            many = with.size() > CellFall::kMostStray;
        }
        if (stands || many) {
            s.stand.insert_all(found);
            if (!stands) s.apart.push_back(near);
            return;
        }
        s.goes.insert_all(found);
        s.around.insert(s.around.end(), with.begin(), with.end());
    });
}

void Loose::all_go(const Search& s, const std::vector<DeepCellId>& loose) {
    held_leaves_.clear();
    s.from_loose.each([&](const DeepCellId& cell, int away) {
        // Those no farther than that go too.
        if (away > leaf_reach_ && !s.from_standing.contains(cell)) (s.carried.contains(cell) ? firm_seeds_ : leaf_seeds_).insert(cell);
    });
    leaf_seeds_.insert(s.apart.begin(), s.apart.end());
    for (const DeepCellId& cell : loose) {
        firm_seeds_.erase(cell);
        leaf_seeds_.erase(cell);
    }
}

bool Loose::look_leaves_alone() {
    Search& s = *looking_;
    if (s.next.empty()) {
        look_for_leaf_strays(s, s.seen.all());
        return false;
    }
    const DeepCellId cell = *s.next.begin();
    s.next.erase(s.next.begin());
    bool held = s.seen.size() > most_cells_;
    const auto joined = cells_.joined(cell);
    s.look_at_sides(cell, joined.count);
    for (const auto& [next, holds] : joined) {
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
        if (goes && s.seen.insert(next)) s.next.insert(next);
    }
    if (held) {
        s.seen.each([&](const DeepCellId& seen) {
            leaf_seeds_.erase(seen);
            if (is_light(cells_.known(seen))) held_leaves_.insert(seen);
        });
    }
    return held;
}

}  // namespace sphorex::terrain::fall
