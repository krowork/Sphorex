// What a piece hits, and whether it gives way: see cell_pieces.hpp.
#include "cell_pieces.hpp"

#include "cell_mechanics.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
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

/// Of the 149 places within 3.5 m of it, half a metre apart, a wall has fewer
/// than this firm: it is some 2 m thick at most. The edge of the ground has a
/// half. So many cells down it is one too: a mound, lower than it is thick, is not.
constexpr std::uint32_t kWallHigh = 2;
constexpr int kWallFirm = 60;
constexpr int kAroundSteps = 7;
constexpr double kAroundStepM = 0.5;
/// How fast what is knocked off one goes at most (m/s), and turns (radians a second).
constexpr double kFlungMost = 6.0;
constexpr double kFlungSpin = 2.0;
/// Of more written at once than this, none is asked for which blows it has to do with.
constexpr std::size_t kManyWritten = 4096;

}  // namespace

double Pieces::tonnes_of(const FallingPiece& piece) const {
    if (piece.body_) return piece.body_->tonnes;
    double tonnes = 0.0;
    for (const FallingPiece::Part& part : piece.parts) tonnes += cells_.tonnes_of(part.cell, part.contents);
    return tonnes;
}

Pieces::Hit Pieces::hit_that_way(const FallingPiece& piece, const Contact& at, const Vec3& ahead) const {
    Hit hit;
    hit.at = at;
    if (piece.motion != FallingPiece::Motion::Turns) {
        hit.ahead = ahead;
        hit.speed = piece.flight ? dot(piece.flight->velocity, ahead) : -piece.speed * dot(at.place.normalized(), ahead);
        hit.tonnes = tonnes_of(piece);
        hit.energy = 0.5 * hit.tonnes * hit.speed * hit.speed;
        return hit;
    }
    // Its velocity there, at a radian a second.
    const FallingPiece::Tipping& t = *piece.tipping_;
    const Vec3 way = cross(piece.turn->axis, at.place - piece.turn->pivot);
    const double high = dot(way, ahead);
    if (high <= 0.0) return hit;
    hit.ahead = ahead;
    hit.high = high;
    hit.speed = high * piece.turn->speed;
    hit.tonnes = t.moment() / (high * high);
    hit.energy = t.energy(piece.turn->speed) * (high * high / way.length_squared());
    return hit;
}

Pieces::Hit Pieces::hit_beside(const FallingPiece& piece, const Contact& at) const {
    const Vec3 up = at.place.normalized();
    const Vec3 way = piece.flight ? piece.flight->velocity : cross(piece.turn->axis, at.place - piece.turn->pivot);
    const Vec3 level = way - up * dot(way, up);
    const double most = level.length();
    // Under the axis, what turns goes back.
    if (most <= 0.0 || (!piece.flight && dot(level, cross(piece.turn->axis, up)) <= 0.0)) {
        Hit none;
        none.at = at;
        return none;
    }
    return hit_that_way(piece, at, level / most);
}

Pieces::Hit Pieces::hit_under(const FallingPiece& piece, std::vector<DeepCellId> under, bool on_wall) const {
    // At the middle of them.
    Vec3 middle;
    for (const DeepCellId& cell : under) middle += cells_.middle_of(cell);
    middle = middle / static_cast<double>(under.size());
    Hit hit = hit_that_way(piece, {under.front(), middle}, -middle.normalized());
    if (on_wall && piece.motion == FallingPiece::Motion::Falls) {
        // Only what is right over a wall presses on it: what sticks out bends.
        std::unordered_set<DeepCellId> columns;
        const auto column = [](DeepCellId cell) {
            cell.shell = 0;
            return cell;
        };
        for (const DeepCellId& cell : under) columns.insert(column(cell));
        double over = 0.0;
        for (const FallingPiece::Part& part : piece.parts) {
            if (columns.contains(column(part.cell))) over += cells_.tonnes_of(part.cell, part.contents);
        }
        hit.energy *= over / hit.tonnes;
        hit.tonnes = over;
    }
    hit.under = std::move(under);
    return hit;
}

Pieces::Bears Pieces::what_bears(const DeepCellId& cell, bool now) const {
    // While what flies goes on, others may be writing: it is asked for again.
    const auto holds = [&](const DeepCellId& id) { return now ? cells_.now(id) : cells_.known(id); };
    DeepCellId under = cell;
    for (std::uint32_t n = 0; n < CellFall::kFooted; ++n) {
        if (under.shell == 0 || ball_.shell_depth(under.shell - 1) != under.depth ||
            holds(under) == static_cast<std::uint8_t>(DeepMaterial::SeaIce)) {
            break;
        }
        under = FallingPiece::down(under, 1);
        if (!is_firm(holds(under))) return Bears::Floor;
    }
    // From right under it, for a roof may go on from its top; all around, for
    // it may be hit along it or at a corner.
    const Vec3 up = cells_.middle_of(cell).normalized();
    const Vec3 side = level_way(up);
    const Vec3 other = cross(up, side);
    for (const std::uint32_t down : {1u, kWallHigh}) {
        if (cell.shell < down || ball_.shell_depth(cell.shell - down) != cell.depth) return Bears::Ground;
        const Vec3 middle = cells_.middle_of(FallingPiece::down(cell, down));
        int firm = 0;
        for (int x = -kAroundSteps; x <= kAroundSteps; ++x) {
            for (int y = -kAroundSteps; y <= kAroundSteps; ++y) {
                if (x * x + y * y > kAroundSteps * kAroundSteps) continue;
                const Vec3 place = middle + (side * x + other * y) * kAroundStepM;
                firm += now ? cells_.firm_now(place) : cells_.firm_at(place).has_value();
                if (firm >= kWallFirm) return Bears::Ground;
            }
        }
    }
    return Bears::Wall;
}

std::optional<bool> Pieces::bears(const FallingPiece& piece, std::vector<DeepCellId> under) {
    if (under.empty() || piece.light_) return true;
    const bool now = piece.flight.has_value();
    bool on_wall = false;
    for (const DeepCellId& cell : under) {
        const Bears its = what_bears(cell, now);
        if (its == Bears::Ground) return true;
        on_wall = on_wall || its == Bears::Wall;
    }
    return stands(piece, hit_under(piece, std::move(under), on_wall));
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
    Blow blow(hit.at, hit.ahead);
    if (!hit.under.empty()) {
        blow.down = true;
        blow.cells = hit.under;
        if (piece.motion == FallingPiece::Motion::Turns) blow.level = cross(piece.turn->axis, piece.turn->pivot.normalized());
    }
    if (hit.ahead.length_squared() == 0.0) blow.stage = Blow::Stage::Known;
    blows_.insert_or_assign(piece.number, std::move(blow));
}

bool Pieces::is_same(const Blow& blow, const Hit& hit) {
    if (blow.down || !hit.under.empty()) return blow.down && blow.cells == hit.under;
    return blow.piece ? blow.search.seen.contains(hit.at.cell) : blow.index.contains(hit.at.cell);
}

std::optional<bool> Pieces::stands(const FallingPiece& piece, const Hit& hit) {
    const auto found = blows_.find(piece.number);
    if (found != blows_.end()) {
        Blow& blow = found->second;
        if (blow.stage != Blow::Stage::Known) return std::nullopt;
        if (is_same(blow, hit)) {
            if (!blow.piece || crowded() || hit.energy <= blow.takes) return true;
            blow.given = hit;
            blow.stage = Blow::Stage::Goes;
            return std::nullopt;
        }
    }
    look_at_blow(piece, hit);
    if (blows_.at(piece.number).stage == Blow::Stage::Known) return true;
    return std::nullopt;
}

void Pieces::forget_blows(std::span<const CellEdit> edits) {
    if (edits.size() > kManyWritten) blows_.clear();
    // One on a roof or a floor is told from some way around it too.
    if (std::ranges::any_of(edits, [](const CellEdit& edit) { return is_open(edit.contents); })) {
        std::erase_if(blows_, [](const auto& its) { return its.second.down; });
    }
    for (const CellEdit& edit : edits) {
        if (blows_.empty()) return;
        std::erase_if(blows_, [&](const auto& its) { return its.second.looked_at(edit.id); });
        // What comes to lie beside what it looked at only holds it better.
        if (!is_open(edit.contents)) continue;
        for (DeepCellId near : cells_.around(edit.id)) {
            const std::uint32_t first = near.shell > 0 ? near.shell - 1 : 0, last = near.shell + 1;
            for (near.shell = first; near.shell <= last; ++near.shell) {
                std::erase_if(blows_, [&](const auto& its) { return its.second.looked_at(near); });
            }
        }
    }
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
                      cells_.known(cell) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
    if (last || ++blow.in_shell[cell.shell] > CellFall::kWidest || blow.cells.size() > CellFall::kMostStruck ||
        cell.shell + CellFall::kDeep <= blow.at.cell.shell) {
        find_weakest(blow);
        return;
    }
    blow.next.erase(blow.next.begin());
    const std::uint32_t here = *blow.index.find(cell);
    for (const auto& [next, holds] : cells_.joined(cell)) {
        if (!is_firm(holds)) continue;
        const auto [there, first] = blow.index.try_emplace(next, static_cast<std::uint32_t>(blow.cells.size()));
        if (first) {
            blow.cells.push_back(next);
            blow.joined.emplace_back();
            blow.next.insert(next);
        }
        blow.joined[here].push_back(*there);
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
            section.add(cells_.middle_of(blow.cells[i]), cells_.area_of(blow.cells[i]),
                        matters_[cells_.known(blow.cells[i])]);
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
    for (const std::uint32_t i : best->soles) under += cells_.middle_of(blow.cells[i]);
    up = under.normalized();
    under = up * ball_.boundary(blow.cells[best->soles.front()].shell);
    for (const std::uint32_t i : best->soles) {
        blow.soles.push_back(blow.cells[i]);
        farthest = std::max(farthest, dot(cells_.middle_of(blow.cells[i]) - under, blow.ahead));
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
    for (DeepCellId cell : blow.cells) {
        if (what_bears(cell, false) != Bears::Floor) {
            goes.push_back(cell);
            blow.rims.push_back(cell);
            continue;
        }
        for (; is_firm(cells_.known(cell)); cell = FallingPiece::down(cell, 1)) {
            goes.push_back(cell);
            if (goes.size() > CellFall::kMostStruck || cells_.is_last(cell)) return;
        }
    }
    std::ranges::sort(goes);
    std::ranges::sort(blow.rims);
    // All around them it is sheared: over how thick it is, the whole of each
    // side bears, not the sixth of it that does bent. Only a wall hit from
    // right over it is crushed, against what it stands on.
    const bool crushes = !blow.across();
    const double cell_m = ball_.shell_thickness();
    for (const DeepCellId& cell : goes) {
        const Matter& its = matters_[cells_.known(cell)];
        const double side = side_of(cells_.area_of(cell)) * cell_m;
        const bool crushed = crushes && std::ranges::binary_search(blow.rims, cell);
        if (crushed) blow.takes += 1000.0 * its.crush * cells_.area_of(cell) * its.bend * cell_m;
        for (const auto& [next, holds] : cells_.joined(cell)) {
            if (!is_firm(holds) || std::ranges::binary_search(goes, next)) continue;
            if (crushed && next.shell != cell.shell) continue;
            const Matter& other = matters_[holds];
            const double wide = next.shell == cell.shell ? side : cells_.area_of(cell);
            blow.takes += 1000.0 * std::min(its.strength, other.strength) * wide * std::min(its.bend, other.bend) * cell_m;
        }
    }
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
    const Hit& hit = blow.given;
    // What is crushed does not.
    double tonnes = 0.0;
    if (blow.down) {
        for (const FallingPiece::Part& part : blow.piece->parts) {
            if (blow.across() || !std::ranges::binary_search(blow.rims, part.cell)) tonnes += cells_.tonnes_of(part.cell, part.contents);
        }
    } else {
        tonnes = blow.piece->tipping_->moment() / (blow.high * blow.high);
    }
    const double after = hit.speed * std::sqrt(1.0 - blow.takes / hit.energy) * hit.tonnes / (hit.tonnes + tonnes);
    slow(*found, hit, after);
    if (blow.down) {
        blow.piece->speed = after;
    } else {
        blow.piece->turn->speed = after / blow.high;
    }
    break_off(std::move(blow), left);
}

void Pieces::fling(const FallingPiece& rims, const Vec3& ahead, double speed) {
    for (const FallingPiece::Part& part : rims.parts) {
        if (flying() >= CellFall::kMostFlying) return;  // to dust
        const Vec3 middle = cells_.middle_of(part.cell);
        let_fly({part}, ahead * std::min(speed, kFlungMost), cross(middle.normalized(), ahead).normalized(), kFlungSpin);
    }
}

Pieces::Blow Pieces::blow_through(std::vector<DeepCellId> tops, const Vec3& place) {
    Blow blow({tops.front(), place}, -place.normalized());
    blow.down = true;
    blow.cells = std::move(tops);
    return blow;
}

void Pieces::take_off(Blow& blow, std::vector<DeepCellId>& left) {
    std::vector<DeepCellId> loose;
    for (const FallingPiece::Part& part : blow.piece->parts) loose.push_back(part.cell);
    take_out(*blow.piece, left);
    loose_.all_go(blow.search, loose);
    // What is left around a hole hangs from less.
    if (blow.down) bearing_.look_beside(loose);
}

void Pieces::let_drop(std::vector<FallingPiece::Part> parts, double speed) {
    if (parts.empty()) return;
    FallingPiece piece;
    piece.number = next_number();
    piece.parts = std::move(parts);
    piece.room = 1;
    piece.speed = speed;
    find_soles(piece);
    falling_.push_back(std::move(piece));
}

void Pieces::break_off(Blow blow, std::vector<DeepCellId>& left) {
    take_off(blow, left);
    if (blow.rims.empty()) {
        falling_.push_back(std::move(*blow.piece));
        return;
    }
    // What was over a wall flies, or is dust; the rest, over nothing, falls.
    FallingPiece rims;
    std::vector<FallingPiece::Part> rest;
    for (const FallingPiece::Part& part : blow.piece->parts) {
        (std::ranges::binary_search(blow.rims, part.cell) ? rims.parts : rest).push_back(part);
    }
    if (blow.across()) fling(rims, blow.level, blow.piece->speed);
    let_drop(std::move(rest), blow.piece->speed);
}

}  // namespace sphorex::terrain::fall
