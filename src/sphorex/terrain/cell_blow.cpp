// What a piece hits, and whether it gives way: see cell_pieces.hpp.
#include "cell_pieces.hpp"

#include "cell_mechanics.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sphorex::terrain::fall {

namespace {

/// Where something may break, and how that holds.
struct Weakest {
    std::vector<std::uint32_t> soles;  ///< the cells right over it
    double modulus = 0.0;              ///< m³
    double strength = 0.0;             ///< MPa, the mean
    double bend = 0.0;                 ///< radians, likewise
};

/// What goes on this far behind where it is hit is not looked at for what is
/// thrown, a few cells: most of what they hit is the ground (m).
constexpr double kThickM = 6.0;
constexpr double kThickStepM = 0.5;

/// A wall has less than this share firm of what is within 3.5 m: it is some 2 m
/// thick at most. The edge of the ground has a half. So many cells down it is
/// one too: a mound, lower than it is thick, is not.
constexpr std::uint32_t kWallHigh = 2;
constexpr double kWallShare = 0.4;
constexpr int kAroundSteps = 7;
constexpr double kAroundStepM = 0.5;
/// How fast what is knocked off one goes at most (m/s), and turns (radians a second).
constexpr double kFlungMost = 6.0;
constexpr double kFlungSpin = 2.0;

}  // namespace

Pieces::Hit Pieces::hit_of(const FallingPiece& piece, const Contact& contact) const {
    Hit hit;
    hit.at = contact;
    const Vec3 up = contact.place.normalized();
    if (piece.flight) {
        const Vec3 level = piece.flight->velocity - up * dot(piece.flight->velocity, up);
        hit.speed = level.length();
        if (hit.speed <= 0.0) return hit;
        hit.ahead = level / hit.speed;
        for (const FallingPiece::Part& part : piece.parts) hit.tonnes += cells_.tonnes_of(part.cell, part.fill());
        hit.energy = 0.5 * hit.tonnes * hit.speed * hit.speed;
        return hit;
    }
    // Its velocity there, at a radian a second.
    const Turn& turn = *piece.turn;
    const FallingPiece::Tipping& t = *piece.tipping_;
    const Vec3 way = cross(turn.axis, contact.place - turn.pivot);
    const Vec3 level = way - up * dot(way, up);
    const double high = level.length(), all = way.length();
    // Under the axis, it goes back.
    if (high <= 0.0 || dot(level, cross(turn.axis, up)) <= 0.0) return hit;
    hit.ahead = level / high;
    hit.high = high;
    hit.speed = high * turn.speed;
    hit.tonnes = t.moment() / (high * high);
    hit.energy = t.energy(turn.speed) * (high * high / (all * all));
    return hit;
}

Pieces::Hit Pieces::landing_of(const FallingPiece& piece, std::vector<DeepCellId> under) const {
    Hit hit;
    hit.at = {under.front(), middle_of(ball_, under.front())};
    const Vec3 up = hit.at.place.normalized();
    hit.ahead = -up;
    if (piece.motion == FallingPiece::Motion::Turns) {
        // By how far over them it is from the axis, at the middle of them.
        Vec3 middle;
        for (const DeepCellId& cell : under) middle += middle_of(ball_, cell);
        const Turn& turn = *piece.turn;
        const FallingPiece::Tipping& t = *piece.tipping_;
        const Vec3 way = cross(turn.axis, middle / static_cast<double>(under.size()) - turn.pivot);
        const double lever = -dot(way, up);
        hit.under = std::move(under);
        if (lever <= 0.0) {
            hit.ahead = {};
            return hit;
        }
        hit.high = lever;
        hit.speed = lever * turn.speed;
        hit.tonnes = t.moment() / (lever * lever);
        hit.energy = t.energy(turn.speed) * (lever * lever / way.length_squared());
        return hit;
    }
    hit.speed = piece.flight ? -dot(piece.flight->velocity, up) : piece.speed;
    for (const FallingPiece::Part& part : piece.parts) hit.tonnes += cells_.tonnes_of(part.cell, part.fill());
    hit.energy = 0.5 * hit.tonnes * hit.speed * hit.speed;
    hit.under = std::move(under);
    return hit;
}

template <typename Look>
bool Pieces::is_footed(DeepCellId cell, const Look& read) const {
    for (std::uint32_t n = 0; n < CellFall::kFooted; ++n) {
        if (cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth ||
            firmest(read(cell)) == static_cast<std::uint8_t>(DeepMaterial::SeaIce)) {
            return true;
        }
        cell = FallingPiece::down(cell, 1);
        if (!is_firm(firmest(read(cell)))) return false;
    }
    return true;
}

bool Pieces::is_rim(const DeepCellId& cell) const {
    // From right under it, for a roof may go on from its top; all around, for
    // it may be hit along it or at a corner.
    const Vec3 up = middle_of(ball_, cell).normalized();
    const Vec3 side = cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
    const Vec3 other = cross(up, side);
    for (const std::uint32_t under : {1u, kWallHigh}) {
        if (cell.shell < under || ball_.shell_depth(cell.shell - under) != cell.depth) return false;
        const Vec3 middle = middle_of(ball_, FallingPiece::down(cell, under));
        int all = 0, firm = 0;
        for (int x = -kAroundSteps; x <= kAroundSteps; ++x) {
            for (int y = -kAroundSteps; y <= kAroundSteps; ++y) {
                if (x * x + y * y > kAroundSteps * kAroundSteps) continue;
                ++all;
                firm += cells_.firm_at(middle + (side * x + other * y) * kAroundStepM).has_value();
            }
        }
        if (firm >= kWallShare * all) return false;
    }
    return true;
}

std::optional<bool> Pieces::bears(const FallingPiece& piece, std::vector<DeepCellId> under) {
    // While what flies goes on, others may be writing.
    const auto footed = [&](const DeepCellId& cell) {
        return piece.flight ? is_footed(cell, [&](const DeepCellId& id) { return cells_.now(id); })
                            : is_footed(cell, [&](const DeepCellId& id) { return cells_.known(id); });
    };
    if (under.empty() || piece.light_) return true;
    const bool turns = piece.motion == FallingPiece::Motion::Turns;
    if (std::ranges::any_of(under, [&](const DeepCellId& cell) { return footed(cell) && !(turns && is_rim(cell)); })) {
        return true;
    }
    return stands(piece, landing_of(piece, std::move(under)));
}

void Pieces::slow(FallingPiece& piece, const Hit& hit, double speed) {
    if (piece.flight) {
        piece.flight->velocity += hit.ahead * (speed - hit.speed);
    } else if (!piece.turn) {
        piece.speed = speed;
    } else {
        piece.turn->speed = speed / hit.high;
    }
}

bool Pieces::is_thick(const Contact& contact, const Vec3& ahead) const {
    for (double m = kThickStepM; m <= kThickM; m += kThickStepM) {
        if (!cells_.firm_now(contact.place + ahead * m)) return false;
    }
    return true;
}

void Pieces::look_at_blow(const FallingPiece& piece, const Hit& hit) {
    Blow blow;
    blow.at = hit.at;
    blow.ahead = hit.ahead;
    blow.down = !hit.under.empty();
    blow.cells = blow.down ? hit.under : std::vector{hit.at.cell};
    blow.joined.emplace_back();
    blow.index.emplace(hit.at.cell, 0);
    if (hit.ahead.length_squared() > 0.0) {
        blow.next.insert(hit.at.cell);
    } else {
        blow.stage = Blow::Stage::Known;
    }
    blows_.insert_or_assign(piece.number, std::move(blow));
}

std::optional<bool> Pieces::stands(const FallingPiece& piece, const Hit& hit) {
    const auto found = blows_.find(piece.number);
    if (found != blows_.end()) {
        Blow& blow = found->second;
        if (blow.stage != Blow::Stage::Known) return std::nullopt;
        const bool same = blow.down || !hit.under.empty() ? blow.down && blow.cells == hit.under : blow.piece ? blow.search.seen.contains(hit.at.cell) : blow.index.contains(hit.at.cell);
        if (same) {
            if (!blow.piece || crowded() || hit.energy <= blow.takes) return true;
            blow.at = hit.at;
            blow.stage = Blow::Stage::Goes;
            return std::nullopt;
        }
    }
    look_at_blow(piece, hit);
    if (blows_.at(piece.number).stage == Blow::Stage::Known) return true;
    return std::nullopt;
}

bool Pieces::look_blows(std::vector<DeepCellId>& left) {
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

void Pieces::follow(Blow& blow) const {
    if (blow.down) {
        follow_down(blow);
        return;
    }
    if (blow.stage == Blow::Stage::Follows) follow_blow(blow);
    if (blow.stage != Blow::Stage::Leaves) return;
    std::vector<DeepCellId> loose;
    if (!loose_.look_with(blow.search, loose)) return;
    blow.piece = gather(loose);
    blow.piece->soles_ = blow.soles;
    begin_tipping(*blow.piece);
    set_way(*blow.piece, blow.way);
    blow.stage = Blow::Stage::Known;
}

void Pieces::follow_blow(Blow& blow) const {
    if (blow.next.empty()) {
        // It ends without a ground under it: it is left as it is.
        blow.stage = Blow::Stage::Known;
        return;
    }
    // The highest first: once it is too wide, or this deep, all under is held.
    const DeepCellId cell = *blow.next.begin();
    const bool last = cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth ||
                      firmest(cells_.known(cell)) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
    if (last || ++blow.in_shell[cell.shell] > CellFall::kWidest || blow.cells.size() > CellFall::kMostStruck ||
        cell.shell + CellFall::kDeep <= blow.at.cell.shell) {
        find_weakest(blow);
        return;
    }
    blow.next.erase(blow.next.begin());
    const std::uint32_t here = blow.index.at(cell);
    for (const auto& [next, holds] : cells_.joined(cell)) {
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

void Pieces::find_weakest(Blow& blow) const {
    const std::uint32_t base = blow.next.begin()->shell;
    const std::size_t count = blow.cells.size();
    const double reach = blow.at.place.length();
    std::vector<char> held, over;
    std::vector<char> best_over;
    std::optional<Weakest> best;
    double least = 0.0;
    for (std::uint32_t shell = blow.at.cell.shell; shell > base; --shell) {
        // What stands under this level, and all that would go with what is hit:
        // over it, and what hangs from that.
        std::vector<std::uint32_t> from;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (blow.cells[i].shell <= base) from.push_back(i);
        }
        // Those at the base were not followed: from over it.
        for (std::uint32_t i = 0; i < count; ++i) {
            if (blow.cells[i].shell <= base || blow.cells[i].shell >= shell) continue;
            if (std::ranges::any_of(blow.joined[i], [&](std::uint32_t to) { return blow.cells[to].shell <= base; })) {
                from.push_back(i);
            }
        }
        held.assign(count, 0);
        spread(blow.joined, std::move(from), held, [&](std::uint32_t to) { return blow.cells[to].shell >= shell; });
        over.assign(count, 0);
        spread(blow.joined, {0}, over, [&](std::uint32_t to) { return held[to] != 0; });

        Section section;
        std::vector<std::uint32_t> soles;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!over[i] || !std::ranges::any_of(blow.joined[i], [&](std::uint32_t to) { return held[to] != 0; })) continue;
            soles.push_back(i);
            // Of what stands, not of what is under it: a tree has roots.
            section.add(middle_of(ball_, blow.cells[i]), area_of(ball_, blow.cells[i]),
                        matters_[firmest(cells_.known(blow.cells[i]))]);
        }
        if (section.empty()) continue;
        const Section::Bent bent = section.bent(blow.ahead);
        const double high = reach - ball_.boundary(shell);
        // Lower than it is thick, it would be pushed along, not bent.
        if (high < 2.0 * bent.farthest) continue;
        const double holds = section.strength() * bent.modulus() / high;
        if (best && holds >= least) continue;
        least = holds;
        blow.high = high;
        best = Weakest{std::move(soles), bent.modulus(), section.strength(), section.bend()};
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
    Loose::look_for_strays(blow.search);
    blow.stage = Blow::Stage::Leaves;
}

void Pieces::follow_down(Blow& blow) const {
    blow.stage = Blow::Stage::Known;
    std::vector<DeepCellId> goes;
    const auto known = [&](const DeepCellId& id) { return cells_.known(id); };
    for (DeepCellId cell : blow.cells) {
        if (is_footed(cell, known)) {
            goes.push_back(cell);
            blow.rims.push_back(cell);
            continue;
        }
        for (; is_firm(firmest(cells_.known(cell))); cell = FallingPiece::down(cell, 1)) {
            goes.push_back(cell);
            if (goes.size() > CellFall::kMostStruck || cells_.is_last(cell)) return;
        }
    }
    std::ranges::sort(goes);
    // All around them it is sheared: over how thick it is, the whole of each
    // side bears, not the sixth of it that does bent.
    const double cell_m = ball_.shell_thickness();
    for (const DeepCellId& cell : goes) {
        const Matter& its = matters_[firmest(cells_.known(cell))];
        const double side = side_of(area_of(ball_, cell)) * cell_m;
        for (const auto& [next, holds] : cells_.joined(cell)) {
            if (!is_firm(holds) || std::ranges::binary_search(goes, next)) continue;
            const Matter& other = matters_[holds];
            const double wide = next.shell == cell.shell ? side : area_of(ball_, cell);
            blow.takes += 1000.0 * std::min(its.strength, other.strength) * wide * std::min(its.bend, other.bend) * cell_m;
        }
    }
    std::ranges::sort(blow.rims);
    if (goes.empty()) return;
    FallingPiece piece = gather(goes);
    if (blow.rims.empty() && !has_room(piece, 1)) return;
    piece.room = 1;
    blow.piece = std::move(piece);
}

void Pieces::strike(std::uint64_t by, Blow blow, std::vector<DeepCellId>& left) {
    const auto found = std::ranges::find(falling_, by, &FallingPiece::number);
    if (found == falling_.end()) return;
    // What is left of its energy is shared by what each weighs where they
    // meet, which goes on as fast in both.
    const Hit hit = blow.down ? landing_of(*found, blow.cells) : hit_of(*found, blow.at);
    if (hit.energy <= blow.takes) return;
    double tonnes = 0.0;
    if (blow.down) {
        for (const FallingPiece::Part& part : blow.piece->parts) tonnes += cells_.tonnes_of(part.cell, part.fill());
    } else {
        tonnes = blow.piece->tipping_->moment() / (blow.high * blow.high);
    }
    const double after = hit.speed * std::sqrt(1.0 - blow.takes / hit.energy) * hit.tonnes / (hit.tonnes + tonnes);
    slow(*found, hit, after);
    if (blow.down) {
        blow.piece->speed = after;
        if (found->turn) blow.level = cross(found->turn->axis, found->turn->pivot.normalized());
    } else {
        blow.piece->turn->speed = after / blow.high;
    }
    break_off(std::move(blow), left);
}

void Pieces::fling(const FallingPiece& rims, const Vec3& ahead, double speed) {
    for (const FallingPiece::Part& part : rims.parts) {
        if (flying() >= CellFall::kMostFlying) return;  // to dust
        const Vec3 middle = middle_of(ball_, part.cell);
        FallingPiece piece;
        piece.number = next_number();
        piece.parts.push_back(part);
        piece.weight_ = cells_.weight_of(part.fill());
        piece.turn = Turn{.pivot = middle, .axis = cross(middle.normalized(), ahead).normalized(), .angle = 0.0, .speed = kFlungSpin};
        piece.flight = FallingPiece::Flight{.flown = {}, .velocity = ahead * std::min(speed, kFlungMost)};
        piece.motion = FallingPiece::Motion::Flies;
        falling_.push_back(std::move(piece));
    }
}

void Pieces::break_off(Blow blow, std::vector<DeepCellId>& left) {
    std::vector<DeepCellId> loose;
    for (const FallingPiece::Part& part : blow.piece->parts) loose.push_back(part.cell);
    take_out(*blow.piece, left);
    loose_.all_go(blow.search, loose);
    // What is left around a hole hangs from less.
    if (blow.down) bearing_.look_beside(loose);
    if (!blow.rims.empty()) {
        // What was over a wall flies; the rest, over nothing, falls.
        FallingPiece rims, rest;
        for (const FallingPiece::Part& part : blow.piece->parts) {
            (std::ranges::binary_search(blow.rims, part.cell) ? rims : rest).parts.push_back(part);
        }
        fling(rims, blow.level, blow.piece->speed);
        if (rest.parts.empty()) return;
        rest.number = blow.piece->number;
        rest.room = 1;
        rest.speed = blow.piece->speed;
        find_soles(rest);
        blow.piece = std::move(rest);
    }
    falling_.push_back(std::move(*blow.piece));
}

}  // namespace sphorex::terrain::fall
