// What an explosion takes away, and what it pushes over: see cell_fall.hpp.
#include "sphorex/terrain/cell_fall.hpp"

#include "cell_fall_parts.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <queue>
#include <utility>

namespace sphorex::terrain {

namespace {

using namespace fall;

/// How far a kilogram of TNT digs through something that bears 1 MPa bent (m),
/// and how that goes with its strength: 0.8 m through soil, 0.4 through rock.
/// As the craters of real ones, it goes with the cube root of the charge.
constexpr double kDigsM = 0.53;
constexpr double kDigsBy = -0.116;
/// And through air, water and leaves: not to dig from far.
constexpr double kOpenM = 1.5;

/// How far it pushes, by the cube root of the charge (m), at most so far.
constexpr double kPushesM = 8.0;
constexpr double kPushesMostM = 40.0;
/// What a surface facing it gets, a kilogram at a metre (Pa·s): it goes with the
/// charge to the two thirds, over how far it is.
constexpr double kImpulse = 500.0;
/// Of a cell of leaves, how much faces it.
constexpr double kLeafFaces = 0.1;
/// The fastest it has anything turn (radians a second).
constexpr double kMostPush = 3.0;
/// It looks for what stands along so many ways around, at so many heights, a
/// part of a cell at a time, so many of those a step.
constexpr std::size_t kAround = 64;
constexpr std::array<double, 6> kHeights{2.0, 10.0, 20.0, 32.0, 46.0, 62.0};  // degrees
constexpr double kRayCells = 0.4;
constexpr int kRaySteps = 8;
/// From over what is right under it.
constexpr double kRayOverM = 1.0;

}  // namespace

std::vector<DeepCellId> CellFall::crater(const Vec3& place, double tnt_kg) const {
    const std::optional<DeepCellId> from = ball_.locate(place);
    if (!from || !(tnt_kg > 0.0)) return {};
    const double size = std::cbrt(std::min(tnt_kg, kMostKg));
    const auto spent_a_metre = [&](const DeepCellId& cell) {
        const std::uint8_t holds = firmest(known(cell));
        const double strength = is_firm(holds) ? matters_[holds].strength : 0.0;
        const double digs = strength > 0.0 ? std::min(kOpenM, kDigsM * std::pow(strength, kDigsBy)) : kOpenM;
        return 1.0 / (digs * size);
    };
    const double step = 0.5 * ball_.shell_thickness();
    const auto away = [&](const DeepCellId& cell) { return (middle_of(ball_, cell) - place).length(); };
    // How much is spent on the way to the middle of each: 1 is all of it. The
    // nearest first, so that what is between is known.
    std::unordered_map<DeepCellId, double> spent{{*from, 0.0}};
    std::unordered_set<DeepCellId> found{*from};
    using Far = std::pair<double, DeepCellId>;
    std::priority_queue<Far, std::vector<Far>, std::greater<>> next;
    next.push({0.0, *from});
    std::vector<DeepCellId> out;
    while (!next.empty()) {
        const auto [far, cell] = next.top();
        next.pop();
        if (cell != *from) {
            // As much as in the cell before it, straight from the place.
            const Vec3 middle = middle_of(ball_, cell), way = (middle - place) / far;
            double before = 0.0, from_there = 0.0;
            for (double back = step; back < far; back += step) {
                const std::optional<DeepCellId> on = ball_.locate(middle - way * back);
                const auto its = on ? spent.find(*on) : spent.end();
                if (its == spent.end() || *on == cell) continue;
                before = its->second;
                from_there = *on == *from ? 0.0 : std::min(far, away(*on));
                break;
            }
            const double all = before + (far - from_there) * spent_a_metre(cell);
            spent.emplace(cell, all);
            if (all > 1.0) continue;
        }
        // The last of all has nothing under it.
        if (cell.shell > 0 && !is_open(firmest(known(cell)))) out.push_back(cell);
        for (const DeepCellId& to : beside(cell)) {
            if (found.insert(to).second) next.push({away(to), to});
        }
    }
    std::ranges::sort(out);
    return out;
}

void CellFall::exploded(const Vec3& place, double tnt_kg, std::span<const FallingPiece::Part> crater) {
    std::vector<DeepCellId> cells;
    for (const FallingPiece::Part& part : crater) cells.push_back(part.cell);
    edited(cells);
    if (!(tnt_kg > 0.0)) return;
    throw_out(place, std::min(tnt_kg, kMostKg), crater);
    Gust gust;
    gust.kg = std::min(tnt_kg, kMostKg);
    gust.reach = std::min(kPushesMostM, kPushesM * std::cbrt(gust.kg));
    gust.place = place;
    blast_ = Blast{place, gust.reach};
    gusts_.push_back(std::move(gust));
}

std::vector<DeepCellId> CellFall::explode(const Vec3& place, double tnt_kg) {
    const std::vector<DeepCellId> cells = crater(place, tnt_kg);
    const std::vector<FallingPiece::Part> held = held_in(cells);
    std::vector<CellEdit> edits;
    for (const DeepCellId& cell : cells) edits.push_back({cell, kAir, CellShape::Normal});
    write(edits);
    exploded(place, tnt_kg, held);
    return cells;
}

void CellFall::follow_ray(Gust& gust) const {
    const Vec3 up = gust.place.normalized();
    const Vec3 side = cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
    const std::size_t height = gust.ray / kAround;
    // Those of each height between those of the one under it.
    const double around = 2.0 * std::numbers::pi *
                          (static_cast<double>(gust.ray % kAround) + 0.5 * static_cast<double>(height % 2)) /
                          static_cast<double>(kAround);
    const double rises = kHeights[height] * std::numbers::pi / 180.0;
    const Vec3 way = (side * std::cos(around) + cross(up, side) * std::sin(around)) * std::cos(rises) + up * std::sin(rises);
    const Vec3 from = gust.place + up * kRayOverM;
    for (int i = 0; i < kRaySteps; ++i) {
        gust.along += kRayCells * ball_.shell_thickness();
        const std::optional<DeepCellId> cell = firm_at(from + way * gust.along);
        if (cell) gust.met.emplace_back((middle_of(ball_, *cell) - gust.place).length(), *cell);
        if (cell || gust.along >= gust.reach) {
            ++gust.ray;
            gust.along = 0.0;
            return;
        }
    }
}

bool CellFall::push_next(Gust& gust) const {
    if (gust.met.empty()) return false;
    const DeepCellId hit = gust.met.back().second;
    if (gust.seen.contains(hit) || !is_firm(firmest(known(hit)))) {
        gust.met.pop_back();
        return true;
    }
    // From the top of what is over it: it is pushed all the way up.
    DeepCellId top = hit;
    for (std::uint32_t n = 0; n < kDeep && top.shell + 1 < ball_.num_shells(); ++n) {
        DeepCellId over = top;
        ++over.shell;
        if (ball_.shell_depth(over.shell) != over.depth || !is_firm(firmest(known(over)))) break;
        top = over;
    }
    const Vec3 middle = middle_of(ball_, top), up = middle.normalized(), from = middle_of(ball_, hit) - gust.place;
    const Vec3 level = from - up * dot(from, up);
    if (level.length() < 1e-3) {
        gust.met.pop_back();
        return true;
    }
    Blow blow;
    blow.at = {top, middle};
    blow.ahead = level.normalized();
    blow.cells.push_back(top);
    blow.joined.emplace_back();
    blow.index.emplace(top, 0);
    blow.next.insert(top);
    gust.blow = std::move(blow);
    return true;
}

std::optional<double> CellFall::pushed(const Gust& gust, const Blow& blow) const {
    const FallingPiece::Tipping& t = *blow.piece->tipping_;
    const double most = kImpulse * std::cbrt(gust.kg * gust.kg), cell_m = ball_.shell_thickness();
    double turns = 0.0;  // N·m·s about the edge
    for (const FallingPiece::Part& part : blow.piece->parts) {
        const Vec3 middle = middle_of(ball_, part.cell);
        const Vec3 from = middle - gust.place;
        const double far = std::max(1.0, from.length());
        const Vec3 way = from / far;
        const double wide = std::sqrt(area_of(ball_, part.cell) * 4.0 / std::sqrt(3.0));
        double faces = wide * cell_m;
        if (is_firm(firmest(part.fill()))) {
            // Not what is behind others of its own.
            const std::optional<DeepCellId> before = ball_.locate(middle - way * wide);
            if (before && blow.search.seen.contains(*before)) continue;
        } else {
            faces *= kLeafFaces;
        }
        turns += dot(blow.way.axis, cross(middle - blow.way.pivot, way)) * faces * most / far;
    }
    if (turns <= 0.0) return std::nullopt;
    const double inertia = t.tonnes * t.inertia;                       // t·m²
    const double energy = 0.5 * turns * turns * 1e-6 / inertia;        // kJ
    if (energy <= blow.takes) return std::nullopt;
    return std::min(kMostPush, std::sqrt(2.0 * (energy - blow.takes) / inertia));
}

bool CellFall::look_gusts(std::vector<DeepCellId>& left) {
    if (gusts_.empty()) return false;
    Gust& gust = gusts_.front();
    if (gust.ray < kAround * kHeights.size()) {
        follow_ray(gust);
        return true;
    }
    if (!gust.sorted) {
        std::ranges::sort(gust.met, std::greater<>{});
        gust.sorted = true;
    }
    if (!gust.blow) {
        if (!push_next(gust)) gusts_.erase(gusts_.begin());
        return true;
    }
    if (gust.blow->stage != Blow::Stage::Known) {
        follow(*gust.blow);
        return true;
    }
    Blow blow = std::move(*gust.blow);
    gust.blow.reset();
    gust.met.pop_back();
    gust.seen.insert(blow.cells.begin(), blow.cells.end());
    if (!blow.piece || falling_.size() >= kMostFalling) return true;
    const std::optional<double> speed = pushed(gust, blow);
    if (!speed) return true;
    blow.piece->turn->speed = *speed;
    blow.piece->away_ = gust.place;
    break_off(std::move(blow), left);
    return true;
}

}  // namespace sphorex::terrain
