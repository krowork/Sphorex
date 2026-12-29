// What a piece turning over hits, and whether it gives way: see cell_fall.hpp.
#include "sphorex/terrain/cell_fall.hpp"

#include "cell_fall_parts.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sphorex::terrain {

namespace {

using namespace fall;

/// The second moment of a triangle about its middle, over its area squared.
constexpr double kOwnMoment = 0.0962;

/// Where something may break: the cells right over it, and how it holds.
struct Section {
    std::vector<std::uint32_t> soles;
    double modulus = 0.0;   ///< m³
    double depth = 0.0;     ///< how thick it is along the blow (m)
    double strength = 0.0;  ///< MPa, the mean
    double bend = 0.0;      ///< radians, likewise
};

}  // namespace

CellFall::Sideways CellFall::sideways(const Turn& turn, const Vec3& place) {
    // Its velocity there, at a radian a second.
    const Vec3 way = cross(turn.axis, place - turn.pivot);
    const Vec3 up = place.normalized();
    const Vec3 level = way - up * dot(way, up);
    const double high = level.length(), all = way.length();
    // Under the axis, it goes back.
    if (high <= 0.0 || dot(level, cross(turn.axis, up)) <= 0.0) return {};
    return {.high = high, .share = high * high / (all * all), .ahead = level / high};
}

void CellFall::look_at_blow(const FallingPiece& piece, const Contact& contact) {
    Blow blow;
    blow.at = contact;
    const Sideways side = sideways(*piece.turn, contact.place);
    blow.ahead = side.ahead;
    blow.cells.push_back(contact.cell);
    blow.joined.emplace_back();
    blow.index.emplace(contact.cell, 0);
    if (side.high > 0.0) {
        blow.next.insert(contact.cell);
    } else {
        blow.stage = Blow::Stage::Known;
    }
    blows_.insert_or_assign(piece.number, std::move(blow));
}

std::optional<bool> CellFall::stands(const FallingPiece& piece, const Contact& contact) {
    const auto found = blows_.find(piece.number);
    if (found != blows_.end()) {
        Blow& blow = found->second;
        if (blow.stage != Blow::Stage::Known) return std::nullopt;
        const bool same = blow.piece ? blow.search.seen.contains(contact.cell) : blow.index.contains(contact.cell);
        if (same) {
            if (!blow.piece || falling_.size() >= kMostFalling) return true;
            const double energy = 0.5 * piece.tipping_->tonnes * piece.tipping_->inertia * piece.turn->speed *
                                  piece.turn->speed * sideways(*piece.turn, contact.place).share;
            if (energy <= blow.takes) return true;
            blow.at = contact;
            blow.stage = Blow::Stage::Goes;
            return std::nullopt;
        }
    }
    look_at_blow(piece, contact);
    if (blows_.at(piece.number).stage == Blow::Stage::Known) return true;
    return std::nullopt;
}

bool CellFall::look_blows(std::vector<DeepCellId>& left) {
    const auto found = std::ranges::find_if(blows_, [](const auto& b) { return b.second.stage != Blow::Stage::Known; });
    if (found == blows_.end()) return false;
    Blow& blow = found->second;
    if (blow.stage != Blow::Stage::Goes) {
        follow(blow);
        return true;
    }
    const std::uint64_t by = found->first;
    Blow goes = std::move(blow);
    blows_.erase(found);
    strike(by, std::move(goes), left);
    return true;
}

void CellFall::follow(Blow& blow) const {
    if (blow.stage == Blow::Stage::Follows) follow_blow(blow);
    if (blow.stage != Blow::Stage::Leaves) return;
    std::vector<DeepCellId> loose;
    if (!look_with(blow.search, loose)) return;
    blow.piece = gather(loose);
    blow.piece->soles_ = blow.soles;
    begin_tipping(*blow.piece);
    set_way(*blow.piece, blow.way);
    blow.stage = Blow::Stage::Known;
}

void CellFall::follow_blow(Blow& blow) const {
    if (blow.next.empty()) {
        // It ends without a ground under it: it is left as it is.
        blow.stage = Blow::Stage::Known;
        return;
    }
    // The highest first: once it is too wide, or this deep, all under is held.
    const DeepCellId cell = *blow.next.begin();
    const bool last = cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth ||
                      firmest(known(cell)) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
    if (last || ++blow.in_shell[cell.shell] > kWidest || blow.cells.size() > kMostStruck ||
        cell.shell + kDeep <= blow.at.cell.shell) {
        find_weakest(blow);
        return;
    }
    blow.next.erase(blow.next.begin());
    const std::uint32_t here = blow.index.at(cell);
    for (const auto& [next, holds] : joined(cell)) {
        if (!is_firm(holds)) continue;
        const auto [there, first] = blow.index.try_emplace(next, static_cast<std::uint32_t>(blow.cells.size()));
        if (first) {
            blow.cells.push_back(next);
            blow.joined.emplace_back();
            blow.next.insert(next);
        }
        blow.joined[here].push_back(there->second);
    }
}

void CellFall::find_weakest(Blow& blow) const {
    const std::uint32_t base = blow.next.begin()->shell;
    const std::size_t count = blow.cells.size();
    const double reach = blow.at.place.length();
    std::vector<std::uint32_t> next;
    std::vector<char> held, over;
    // All joined to some, but for those that `stop`.
    const auto spread = [&](std::vector<char>& in, const auto& stop) {
        while (!next.empty()) {
            const std::uint32_t cell = next.back();
            next.pop_back();
            for (const std::uint32_t to : blow.joined[cell]) {
                if (in[to] || stop(to)) continue;
                in[to] = 1;
                next.push_back(to);
            }
        }
    };
    std::vector<char> best_over;
    std::optional<Section> best;
    double least = 0.0;
    for (std::uint32_t shell = blow.at.cell.shell; shell > base; --shell) {
        // What stands under this level, and all that would go with what is hit:
        // over it, and what hangs from that.
        held.assign(count, 0);
        for (std::uint32_t i = 0; i < count; ++i) {
            if (blow.cells[i].shell > base) continue;
            held[i] = 1;
            next.push_back(i);
        }
        // Those at the base were not followed: from over it.
        for (std::uint32_t i = 0; i < count; ++i) {
            if (held[i] || blow.cells[i].shell >= shell) continue;
            if (std::ranges::any_of(blow.joined[i], [&](std::uint32_t to) { return blow.cells[to].shell <= base; })) {
                held[i] = 1;
                next.push_back(i);
            }
        }
        spread(held, [&](std::uint32_t to) { return blow.cells[to].shell >= shell; });
        over.assign(count, 0);
        over[0] = 1;
        next.push_back(0);
        spread(over, [&](std::uint32_t to) { return held[to] != 0; });

        Section section;
        std::vector<std::pair<Vec3, double>> parts;
        double area = 0.0;
        Vec3 middle;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!over[i]) continue;
            for (const std::uint32_t to : blow.joined[i]) {
                if (!held[to]) continue;
                const double its = area_of(ball_, blow.cells[i]);
                const Vec3 place = middle_of(ball_, blow.cells[i]);
                section.soles.push_back(i);
                // Of what stands, not of what is under it: a tree has roots.
                const Matter& matter = matters_[firmest(known(blow.cells[i]))];
                section.strength += its * matter.strength;
                section.bend += its * matter.bend;
                area += its;
                middle += place * its;
                parts.emplace_back(place, its);
                break;
            }
        }
        if (parts.empty()) continue;
        middle = middle / area;
        section.strength /= area;
        section.bend /= area;
        double moment = 0.0, farthest = 0.0;
        for (const auto& [place, its] : parts) {
            const double away = dot(place - middle, blow.ahead);
            moment += its * away * away + kOwnMoment * its * its;
            farthest = std::max(farthest, std::abs(away) + 0.5 * std::sqrt(its));
        }
        section.modulus = moment / farthest;
        section.depth = 2.0 * farthest;
        const double high = reach - ball_.boundary(shell);
        // Lower than it is thick, it would be pushed along, not bent.
        if (high < section.depth) continue;
        const double holds = section.strength * section.modulus / high;
        if (best && holds >= least) continue;
        least = holds;
        blow.high = high;
        best = std::move(section);
        best_over = over;
    }
    if (!best) {
        blow.stage = Blow::Stage::Known;
        return;
    }
    blow.takes = 1000.0 * best->strength * best->modulus * best->bend;  // MJ to kJ
    // Over the edge, that way, of where it breaks.
    Vec3 under, up;
    double farthest = 0.0;
    for (const std::uint32_t i : best->soles) under += middle_of(ball_, blow.cells[i]);
    up = under.normalized();
    under = up * ball_.boundary(blow.cells[best->soles.front()].shell);
    for (const std::uint32_t i : best->soles) {
        blow.soles.push_back(blow.cells[i]);
        farthest = std::max(farthest, dot(middle_of(ball_, blow.cells[i]) - under, blow.ahead));
    }
    blow.way = {.pivot = under + blow.ahead * farthest, .axis = cross(up, blow.ahead).normalized()};
    for (std::uint32_t i = 0; i < count; ++i) {
        if (best_over[i]) blow.search.seen.insert(blow.cells[i]);
    }
    look_for_strays(blow.search);
    blow.stage = Blow::Stage::Leaves;
}

void CellFall::strike(std::uint64_t by, Blow blow, std::vector<DeepCellId>& left) {
    const auto found = std::ranges::find(falling_, by, &FallingPiece::number);
    if (found == falling_.end() || !found->turn) return;
    // What is left of its energy is shared by what each weighs where they
    // meet, which goes on as fast in both.
    const Sideways side = sideways(*found->turn, blow.at.place);
    const FallingPiece::Tipping &one = *found->tipping_, &other = *blow.piece->tipping_;
    const double speed = found->turn->speed;
    const double energy = 0.5 * one.tonnes * one.inertia * speed * speed * side.share;
    const double first = one.tonnes * one.inertia / (side.high * side.high);
    const double second = other.tonnes * other.inertia / (blow.high * blow.high);
    const double after = side.high * speed * std::sqrt(std::max(0.0, 1.0 - blow.takes / energy)) * first / (first + second);
    found->turn->speed = after / side.high;
    blow.piece->turn->speed = after / blow.high;
    break_off(std::move(blow), left);
}

void CellFall::break_off(Blow blow, std::vector<DeepCellId>& left) {
    std::vector<DeepCellId> loose;
    for (const FallingPiece::Part& part : blow.piece->parts) loose.push_back(part.cell);
    take_out(*blow.piece, left);
    all_go(blow.search, loose);
    falling_.push_back(std::move(*blow.piece));
}

}  // namespace sphorex::terrain
