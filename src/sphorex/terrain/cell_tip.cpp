// How a piece that came down turns over: see cell_pieces.hpp.
#include "cell_pieces.hpp"

#include "cell_mechanics.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <utility>

namespace sphorex::terrain::fall {

namespace {

/// The ways a piece may turn over, all around, and how each is tried: by some of its
/// cells, so much at a time (radians). One in which it cannot turn by
/// kLeastTurn is none.
constexpr std::size_t kWays = 12;
constexpr std::size_t kTryCells = 24;
constexpr double kTryTurn = 0.1;
constexpr double kLeastTurn = 0.2;
/// Stopped before this, it tries another: not all its cells were looked at.
constexpr double kBackTurn = 0.06;
/// What it is worth to have room to get going, by this far (radians); to have
/// it for the quarter turn; to go where it leans, for each metre up to one;
/// and away from who watches. It is felled the way it is wanted, against what
/// is there (Blow), if that is not right beside it.
constexpr double kGoingTurn = 0.5;
constexpr double kRoom = 0.1;
constexpr double kLeans = 0.2;
constexpr double kSpares = 1.0;
/// To go where it is out of balance, by from_tipping().
constexpr double kFalls = 2.0;
/// Out of balance by less than this, it stands; and so do fewer firm cells.
constexpr double kOut = 0.02;
constexpr std::size_t kLeastCells = 4;
/// It turns in steps this long at most (s) and this many cells.
constexpr double kTurnStepS = 0.02;
constexpr double kStepCells = 0.5;
/// In cells finer than this (m), one of its cells in each block so large tells
/// whether it meets something, and it turns by steps as of cells so large: all
/// of a tree's, by steps of each, would be thousands of times more.
constexpr double kProbeM = 0.25;
/// What it will hit is worked out from this long before (s).
constexpr double kSoonS = 0.6;
constexpr std::size_t kSoonCells = 512;
/// Upright, it is pushed as if it leaned by this much (radians).
constexpr double kPush = 0.12;
/// What is this near the edge it turns over goes into it (m), or this share of
/// how long it is: there it bears with many times its weight.
constexpr double kByEdgeM = 2.5;
constexpr double kByEdge = 0.2;

/// The foot that is farthest a way.
Vec3 edge_of(const std::vector<Vec3>& feet, const Vec3& ahead) {
    return *std::ranges::max_element(feet, {}, [&](const Vec3& foot) { return dot(foot - feet.front(), ahead); });
}

/// One place in each block of kProbeM, the farthest from the middle.
std::vector<Vec3> probes_of(const std::vector<Vec3>& firm, const Vec3& middle) {
    std::map<std::array<int, 3>, std::pair<double, Vec3>> blocks;
    for (const Vec3& place : firm) {
        const Vec3 from = place - middle;
        const auto block = [](double x) { return static_cast<int>(std::floor(x / kProbeM)); };
        const auto [found, first] = blocks.try_emplace({block(from.x), block(from.y), block(from.z)}, from.length(), place);
        if (!first && from.length() > found->second.first) found->second = {from.length(), place};
    }
    std::vector<Vec3> out;
    out.reserve(blocks.size());
    for (const auto& [block, far] : blocks) out.push_back(far.second);
    return out;
}

/// How far its weight is from over that foot, over how high it is: under 0,
/// it is past it.
double from_tipping(const std::vector<Vec3>& feet, const Vec3& middle, const Vec3& ahead) {
    const Vec3 from = middle - edge_of(feet, ahead);
    return -dot(from, ahead) / std::max(0.5, dot(from, middle.normalized()));
}

}  // namespace

Vec3 Pieces::way_ahead(const FallingPiece::Tipping& t, std::size_t n, std::size_t of) const {
    const Vec3 up = t.middle.normalized();
    Vec3 side = level_way(up);
    if (const std::optional<Vec3>& from = t.away ? t.away : watcher_) {
        const Vec3 away = t.middle - *from;
        const Vec3 level = away - up * dot(away, up);
        if (level.length() > 0.1) side = level.normalized();
    }
    const double around = 2.0 * std::numbers::pi * static_cast<double>(n) / static_cast<double>(of);
    return turned_way(up, side, around);
}

bool Pieces::topples(FallingPiece& piece) const {
    FallingPiece::Tipping& t = *piece.tipping_;
    if (piece.light_ || t.feet.empty() || t.firm.size() < kLeastCells) return false;
    double least = 0.0;
    for (std::size_t n = 0; n < kWays; ++n) {
        const double far = from_tipping(t.corners, t.middle, way_ahead(t, n, kWays));
        least = n == 0 ? far : std::min(least, far);
    }
    double wood = 0.0, firm = 0.0;
    std::uint32_t lowest = 0xFFFFFFFFu, highest = 0;
    Vec3 middle;
    if (piece.body_) {
        lowest = piece.body_->lowest;
        highest = piece.body_->highest;
        for (const Body::Lump& lump : piece.body_->lumps) {
            firm += lump.firm_weight;
            wood += lump.wood_weight;
        }
    }
    for (const FallingPiece::Part& part : piece.body_ ? std::span<const FallingPiece::Part>{} : std::span(piece.parts)) {
        // The crown of a tree counts for how high it is, its wood for how it stands.
        lowest = std::min(lowest, part.cell.shell);
        highest = std::max(highest, part.cell.shell);
        if (!is_firm(part.contents)) continue;
        const double weight = cells_.weight_of(part.contents);
        firm += weight;
        if (is_wood(part.contents)) wood += weight;
    }
    const bool high = (highest + 1 - lowest) * ball_.shell_thickness() >= CellFall::kLeastHighM;
    if (high && 2.0 * wood >= firm) {
        for (const Vec3& place : t.firm) middle += place;
        middle = middle / static_cast<double>(t.firm.size());
        const Vec3 up = middle.normalized();
        double tall = 0.0, wide = 0.0;  // how far spread, squared
        for (const Vec3& place : t.firm) {
            const Vec3 from = place - middle;
            const double over = dot(from, up);
            tall += over * over;
            wide += from.length_squared() - over * over;
        }
        if (tall > wide) {
            t.steady = std::numeric_limits<double>::infinity();
            return true;
        }
    }
    t.steady = least < -kOut ? -kOut : CellFall::kUnsteady;
    return least < -kOut || (high && least < CellFall::kUnsteady);
}

void Pieces::begin_tipping(FallingPiece& piece) const {
    FallingPiece::Tipping t;
    t.away = piece.away_;
    double weight = 0.0;
    if (piece.body_) {
        for (const Body::Lump& lump : piece.body_->lumps) {
            t.middle += come_down(ball_, lump.middle, piece.room) * lump.weight;
            weight += lump.weight;
            if (lump.is_firm()) t.firm.push_back(come_down(ball_, lump.far, piece.room));
        }
        t.tonnes = piece.body_->tonnes;
    }
    for (const FallingPiece::Part& part : piece.body_ ? std::span<const FallingPiece::Part>{} : std::span(piece.parts)) {
        const Vec3 place = cells_.middle_of(FallingPiece::down(part.cell, piece.room));
        const double w = cells_.weight_of(part.contents);
        weight += w;
        t.middle += place * w;
        t.tonnes += cells_.tonnes_of(part.cell, part.contents);
        if (is_firm(part.contents)) t.firm.push_back(place);
    }
    t.middle = t.middle / weight;
    t.probes = !piece.body_ && ball_.shell_thickness() < kProbeM ? probes_of(t.firm, t.middle) : t.firm;
    for (const DeepCellId& sole : piece.soles_) {
        const std::uint32_t down = piece.room + 1;
        if (sole.shell >= down && !is_firm(cells_.known(FallingPiece::down(sole, down)))) continue;
        const DeepCellId stands = FallingPiece::down(sole, piece.room);
        const SphericalQuad quad = cells_.quad(stands);
        for (const Vec3& corner : quad.at) t.corners.push_back(corner * ball_.boundary(stands.shell));
        t.feet.push_back(quad.middle() * ball_.boundary(stands.shell));
    }
    for (const Vec3& foot : t.feet) t.under += foot;
    if (!t.feet.empty()) t.under = t.under / static_cast<double>(t.feet.size());
    piece.tipping_ = std::move(t);
}

template <typename Take>
void Pieces::each_met(const FallingPiece::Tipping& tipping, const std::vector<Vec3>& cells, const Turn& turn,
                      double angle, std::size_t every, const Take& take) const {
    const double by_edge = tipping.reach > 0.0
                               ? std::max(std::min(kByEdgeM, 0.5 * tipping.reach), kByEdge * tipping.reach)
                               : kByEdgeM;
    for (std::size_t i = 0; i < cells.size(); i += every) {
        const Vec3 from = cells[i] - turn.pivot;
        // What is by the edge it turns over goes into it.
        if ((from - turn.axis * dot(from, turn.axis)).length() < by_edge) continue;
        const Vec3 place = turn.turned(cells[i], angle);
        const std::optional<DeepCellId> cell = cells_.firm_at(place);
        // What came to lie where it is by now, as it was turning, lets it out.
        if (cell && (turn.angle == 0.0 || !cells_.firm_at(turn.turned(cells[i], turn.angle)))) {
            if (!take(Contact{*cell, place})) return;
        }
    }
}

std::optional<Pieces::Contact> Pieces::meets(const FallingPiece::Tipping& tipping, const Turn& turn, double angle,
                                             std::size_t every) const {
    std::optional<Contact> first;
    each_met(tipping, tipping.probes, turn, angle, every, [&](const Contact& contact) {
        first = contact;
        return false;
    });
    return first;
}

std::vector<DeepCellId> Pieces::under(const FallingPiece::Tipping& tipping, const Turn& turn, double angle) const {
    std::vector<DeepCellId> out;
    each_met(tipping, tipping.firm, turn, angle, 1, [&](const Contact& contact) {
        out.push_back(contact.cell);
        return true;
    });
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::optional<bool> Pieces::stops(const FallingPiece& piece, const Contact& contact, double angle) {
    std::vector<DeepCellId> below = under(*piece.tipping_, *piece.turn, angle);
    // Once it stands from the side, from over it is being looked at.
    const auto found = blows_.find(piece.number);
    if (found == blows_.end() || !found->second.down || found->second.cells != below) {
        const std::optional<bool> stands_so = stands(piece, hit_beside(piece, contact));
        if (!stands_so || !*stands_so) return stands_so;
    }
    return bears(piece, std::move(below));
}

void Pieces::set_way(FallingPiece& piece, const Turn& way) const {
    FallingPiece::Tipping& t = *piece.tipping_;
    piece.turn = way;
    piece.motion = FallingPiece::Motion::Turns;
    double inertia = 0.0, weight = 0.0;
    const auto add = [&](const Vec3& place, double w) {
        const Vec3 from = place - way.pivot;
        const double away = (from - way.axis * dot(from, way.axis)).length();
        inertia += w * away * away;
        weight += w;
        t.reach = std::max(t.reach, away);
    };
    if (piece.body_) {
        for (const Body::Lump& lump : piece.body_->lumps) add(come_down(ball_, lump.middle, piece.room), lump.weight);
        t.reach += 0.5 * piece.body_->block_m;
    } else {
        for (const FallingPiece::Part& part : piece.parts) {
            add(cells_.middle_of(FallingPiece::down(part.cell, piece.room)), cells_.weight_of(part.contents));
        }
    }
    t.inertia = inertia / weight;
}

bool Pieces::try_way(FallingPiece& piece) const {
    FallingPiece::Tipping& t = *piece.tipping_;
    const Vec3 up = t.middle.normalized();
    if (t.tried == kWays) {
        if (!t.way) return false;
        set_way(piece, *t.way);
        return true;
    }
    if (t.barred.contains(t.tried)) {
        ++t.tried;
        return true;
    }
    const Vec3 ahead = way_ahead(t, t.tried++, kWays);
    const double far = from_tipping(t.corners, t.middle, ahead);
    if (far >= t.steady) return true;
    // Over the edge, that way, of what it stands on.
    const Vec3 edge = edge_of(t.feet, ahead);
    const Turn turn{.pivot = t.under + ahead * dot(edge - t.under, ahead), .axis = cross(up, ahead).normalized()};
    // How far it can go, seen through some of its cells.
    const std::size_t every = std::max<std::size_t>(1, t.probes.size() / kTryCells);
    double free = 0.0;
    while (free < 0.5 * std::numbers::pi && !meets(t, turn, free + kTryTurn, every)) free += kTryTurn;
    if (free < kLeastTurn) return true;
    double worth = std::min(1.0, free / kGoingTurn) + kRoom * free / (0.5 * std::numbers::pi);
    worth += kLeans * std::clamp(dot(t.middle - t.under, ahead), -1.0, 1.0);
    if (t.steady < 0.0) {
        worth -= kFalls * std::max(far, -1.0);  // it falls where it is most out of balance
    } else if (const std::optional<Vec3>& from = t.away ? t.away : watcher_) {
        const Vec3 to = *from - t.under;
        worth -= kSpares * dot((to - up * dot(to, up)).normalized(), ahead);
    }
    if (!t.way || worth > t.best) {
        t.best = worth;
        t.way = turn;
        t.chosen = t.tried - 1;
    }
    return true;
}

bool Pieces::turn_back(FallingPiece& piece) {
    FallingPiece::Tipping& t = *piece.tipping_;
    // What was hit (strike()) goes the way it was, and none other.
    if (t.tried == 0 || piece.turn->angle > kBackTurn || t.barred.size() + 1 >= kWays) return false;
    t.barred.insert(t.chosen);
    t.tried = 0;
    t.best = 0.0;
    t.way.reset();
    t.reach = 0.0;
    piece.turn.reset();
    piece.motion = FallingPiece::Motion::Leans;
    blows_.erase(piece.number);
    return true;
}

bool Pieces::lean(FallingPiece& piece, double seconds) {
    // One each sixtieth of a second, for a frame to stay short.
    const int ways = std::clamp(static_cast<int>(seconds * 60.0), 1, static_cast<int>(kWays) + 1);
    for (int k = 0; piece.motion == FallingPiece::Motion::Leans && k < ways; ++k) {
        if (try_way(piece)) continue;
        put_down(piece);
        return true;
    }
    return false;
}

bool Pieces::tip(FallingPiece& piece, double seconds) {
    const FallingPiece::Tipping& t = *piece.tipping_;
    Turn& turn = *piece.turn;
    const Vec3 up = turn.pivot.normalized();
    const Vec3 ahead = cross(turn.axis, up);
    const double most = kStepCells * std::max(ball_.shell_thickness(), kProbeM) / t.reach;  // a step, for none to go through a cell
    for (double left = seconds; left > 0.0;) {
        const Vec3 from = turn.turned(t.middle, turn.angle) - turn.pivot;
        // Its weight, ahead of the edge; pushed a little until it is.
        const double lever = std::max(dot(from, ahead), kPush * from.length());
        const double gain = CellFall::kGravity * lever / t.inertia;
        double dt = std::min(left, kTurnStepS);
        const double speed = turn.speed + gain * dt;
        if (speed * dt > most) dt = most / speed;
        left -= dt;
        const double angle = turn.angle + speed * dt;
        const std::optional<Contact> contact = meets(t, turn, angle, 1);
        const std::optional<bool> stops = contact ? this->stops(piece, *contact, angle) : std::optional(angle > CellFall::kMostTurn);
        if (!stops) return false;  // it waits against it
        if (*stops) {
            if (contact && turn.angle > kBackTurn && breaks(piece, &*contact)) return false;
            turn.speed = 0.0;
            return true;
        }
        turn.angle = angle;
        turn.speed = speed;
    }
    if (!blows_.contains(piece.number)) {
        // What it is about to hit, not to wait for it then.
        const std::size_t every = std::max<std::size_t>(1, t.probes.size() / kSoonCells);
        const std::optional<Contact> soon = meets(t, turn, turn.angle + turn.speed * kSoonS, every);
        if (soon) look_at_blow(piece, hit_beside(piece, *soon));
    }
    return false;
}

}  // namespace sphorex::terrain::fall
