#include "sphorex/terrain/cell_fall.hpp"

#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sphorex::terrain {

namespace {

constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);

constexpr double kLeavesWeight = 0.3;
constexpr double kWoodWeight = 0.65;
constexpr double kIceWeight = 0.92;
constexpr double kGroundWeight = 2.5;

bool is_open(std::uint8_t contents) { return contents == kAir || contents == kWater; }
bool is_light(std::uint8_t contents) { return is_foliage(static_cast<DeepMaterial>(contents)); }
bool is_firm(std::uint8_t contents) { return !is_open(contents) && !is_light(contents); }
bool is_wood(std::uint8_t contents) {
    const auto material = static_cast<DeepMaterial>(contents);
    return material == DeepMaterial::Bark || material == DeepMaterial::PaleBark;
}

/// The ways a tree may go, all around, and how each is tried: by some of its
/// cells, so much at a time (radians). One in which it cannot turn by
/// kLeastTurn is none.
constexpr std::size_t kWays = 12;
constexpr std::size_t kTryCells = 24;
constexpr double kTryTurn = 0.1;
constexpr double kLeastTurn = 0.2;
/// What it is worth to go to where it leans, for each metre up to one, and
/// away from who watches, against the quarter turn it may have room for.
constexpr double kLeans = 0.2;
constexpr double kSpares = 0.35;
/// It turns in steps this long at most (s) and this many cells.
constexpr double kTurnStepS = 0.02;
constexpr double kStepCells = 0.5;
/// Upright, it is pushed as if it leaned by this much (radians).
constexpr double kPush = 0.12;
/// What is this near the edge it turns over goes into it (m).
constexpr double kByEdgeM = 2.5;

Vec3 middle_of(const DeepBall& ball, const DeepCellId& cell) {
    const SphericalTri t = ball.triangle(cell);
    return (t.a + t.b + t.c).normalized() * (0.5 * (ball.boundary(cell.shell) + ball.boundary(cell.shell + 1)));
}

/// Of a whole cell, how much weighs what is in it, and what share is full.
double weight_of(const CellFill& fill) {
    const double share = volume_share(fill.shape);
    return cell_weight(fill.contents) * share + (fill.own_rest() ? cell_weight(fill.rest) * (1.0 - share) : 0.0);
}
double share_of(const CellFill& fill) {
    return fill.own_rest() && !is_open(fill.rest) ? 1.0 : volume_share(fill.shape);
}

}  // namespace

double cell_weight(std::uint8_t contents) noexcept {
    const auto material = static_cast<DeepMaterial>(contents);
    if (material == DeepMaterial::Air) return 0.0;
    if (material == DeepMaterial::Water) return 1.0;
    if (is_foliage(material)) return kLeavesWeight;
    if (material == DeepMaterial::Bark || material == DeepMaterial::PaleBark) return kWoodWeight;
    if (material == DeepMaterial::Snow || material == DeepMaterial::Ice || material == DeepMaterial::SeaIce) {
        return kIceWeight;
    }
    return kGroundWeight;
}

CellFall::CellFall(const DeepBall& ball, Read read, Write write)
    : ball_(ball), read_(std::move(read)), write_(std::move(write)) {}

std::vector<DeepCellId> CellFall::beside(const DeepCellId& cell) const {
    std::vector<DeepCellId> out;
    for (const ChunkCell& next : neighbour_cells(ball_, ball_.cell_of(cell))) out.push_back(ball_.first_cell(next));
    return out;
}

const CellFill& CellFall::known(const DeepCellId& cell) const {
    const auto found = known_.find(cell);
    return found != known_.end() ? found->second : known_.emplace(cell, read_(cell)).first->second;
}

std::vector<CellFall::Joined> CellFall::joined(const DeepCellId& cell) const {
    std::vector<Joined> out;
    const CellFill& fill = known(cell);
    for (const DeepCellId& next : beside(cell)) {
        const CellFill& there = known(next);
        if (cell_bond(ball_, cell, fill, next, there) != Bond::None) out.push_back({next, firmest(there)});
    }
    return out;
}

void CellFall::edited(std::span<const DeepCellId> cells) {
    // What was found so far may be so no more.
    held_.clear();
    known_.clear();
    if (looking_) {
        (looking_->phase == Phase::LeavesAlone ? leaf_seeds_ : firm_seeds_).insert(looking_->from);
        looking_.reset();
    }
    for (const DeepCellId& cell : cells) {
        const std::uint8_t contents = firmest(known(cell));
        if (!is_open(contents)) {
            // Whole, it touches all it did before, or more.
            if (known(cell).shape == CellShape::Normal) continue;
            (is_light(contents) ? leaf_seeds_ : firm_seeds_).insert(cell);
        }
        for (const DeepCellId& next : beside(cell)) {
            const std::uint8_t holds = firmest(known(next));
            if (!is_open(holds)) (is_light(holds) ? leaf_seeds_ : firm_seeds_).insert(next);
        }
    }
}

void CellFall::begin_next() {
    // The firm ones first, which take their leaves with them; of them the
    // lowest, which find sooner that they are loose, with those over them.
    Seeds& seeds = firm_seeds_.empty() ? leaf_seeds_ : firm_seeds_;
    const DeepCellId from = *seeds.begin();
    const bool firm = &seeds == &firm_seeds_;
    seeds.erase(seeds.begin());
    const std::uint8_t holds = firmest(known(from));
    if (firm ? !is_firm(holds) || held_.contains(from) : !is_light(holds)) return;
    looking_.emplace();
    looking_->from = from;
    looking_->phase = firm ? Phase::Firm : Phase::LeavesAlone;
    looking_->seen.insert(from);
    looking_->next.insert(from);
}

bool CellFall::look_firm() {
    Search& s = *looking_;
    if (s.next.empty()) {
        // All of them are loose: now their leaves.
        s.phase = Phase::Leaves;
        for (const DeepCellId& cell : s.seen) {
            firm_seeds_.erase(cell);
            s.leaves.push({cell, 0});
        }
        return false;
    }
    const DeepCellId cell = *s.next.begin();
    s.next.erase(s.next.begin());
    const bool fixed = firmest(known(cell)) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
    // Under it another band of cells begins, or the centre is.
    const bool last = cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth;
    bool held = fixed || last || cell.shell + kDeep <= s.from.shell || s.seen.size() > kMostCells;
    if (!held) {
        for (const auto& [next, holds] : joined(cell)) {
            if (!is_firm(holds)) continue;
            held = held || held_.contains(next);
            if (s.seen.insert(next).second) s.next.insert(next);
        }
    }
    if (held) held_.merge(s.seen);
    return held;
}

bool CellFall::look_leaves(std::vector<DeepCellId>& loose) {
    Search& s = *looking_;
    // Out from what is loose, twice as far as it may take leaves: so what
    // stands near any of those is found.
    if (!s.leaves.empty()) {
        const auto [cell, away] = s.leaves.front();
        s.leaves.pop();
        if (away >= 2 * kLeafReach || s.from_loose.size() > kMostCells) return false;
        for (const auto& [next, holds] : joined(cell)) {
            if (is_light(holds)) {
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
        for (const auto& [next, holds] : joined(cell)) {
            if (s.from_loose.contains(next) && s.from_standing.try_emplace(next, away + 1).second) {
                s.standing.push({next, away + 1});
            }
        }
        return false;
    }
    loose.assign(s.seen.begin(), s.seen.end());
    for (const auto& [cell, away] : s.from_loose) {
        const auto other = s.from_standing.find(cell);
        if (away <= kLeafReach && (other == s.from_standing.end() || away <= other->second)) {
            loose.push_back(cell);
            leaf_seeds_.erase(cell);
        } else if (other == s.from_standing.end()) {
            leaf_seeds_.insert(cell);  // it may have hung from those that go
        }
    }
    return true;
}

bool CellFall::look_leaves_alone(std::vector<DeepCellId>& loose) {
    Search& s = *looking_;
    if (s.next.empty()) {
        loose.assign(s.seen.begin(), s.seen.end());
        for (const DeepCellId& cell : loose) leaf_seeds_.erase(cell);
        return true;
    }
    const DeepCellId cell = *s.next.begin();
    s.next.erase(s.next.begin());
    bool held = s.seen.size() > kMostCells;
    for (const auto& [next, holds] : joined(cell)) {
        if (is_firm(holds)) held = true;
        if (is_light(holds) && s.seen.insert(next).second) s.next.insert(next);
    }
    if (held) {
        for (const DeepCellId& seen : s.seen) leaf_seeds_.erase(seen);
    }
    return held;
}

bool CellFall::look(std::vector<DeepCellId>& loose) {
    switch (looking_->phase) {
        case Phase::Firm: return look_firm();
        case Phase::Leaves: return look_leaves(loose);
        case Phase::LeavesAlone: break;
    }
    return look_leaves_alone(loose);
}

std::vector<DeepCellId> CellFall::search(std::size_t most) {
    std::vector<DeepCellId> left;
    for (std::size_t looked = 0; looked < most && !searched(); ++looked) {
        if (!looking_) {
            begin_next();
            continue;
        }
        std::vector<DeepCellId> loose;
        if (!look(loose)) continue;
        looking_.reset();
        if (!loose.empty() && !let_loose(loose, left)) {
            // They rest on something as they are.
            held_.insert(loose.begin(), loose.end());
        }
    }
    if (searched()) known_.clear();
    return left;
}

bool CellFall::let_loose(const std::vector<DeepCellId>& cells, std::vector<DeepCellId>& left) {
    FallingPiece piece;
    piece.light_ = true;
    std::unordered_set<DeepCellId> firm;
    for (const DeepCellId& cell : cells) {
        const CellFill& fill = known(cell);
        piece.parts.push_back({cell, fill.contents, dry_shape(fill.shape), fill.rest});
        piece.weight_ += weight_of(fill);
        if (is_firm(firmest(fill))) firm.insert(cell);
    }
    piece.light_ = firm.empty();
    if (piece.light_) firm.insert(cells.begin(), cells.end());
    for (const DeepCellId& cell : firm) {
        if (cell.shell == 0 || !firm.contains(FallingPiece::down(cell, 1))) piece.soles_.push_back(cell);
    }
    if (!has_room(piece, 1) || lies_afloat(piece)) return false;
    piece.number = ++number_;
    piece.room = 1;
    std::ranges::sort(piece.parts, {}, &FallingPiece::Part::cell);
    std::vector<CellEdit> edits;
    for (const FallingPiece::Part& part : piece.parts) edits.push_back({part.cell, kAir, CellShape::Normal});
    write_(edits);
    known_.clear();
    left.insert(left.end(), cells.begin(), cells.end());
    falling_.push_back(std::move(piece));
    return true;
}

bool CellFall::has_room(const FallingPiece& piece, std::uint32_t cells) const {
    return std::ranges::all_of(piece.soles_, [&](const DeepCellId& sole) {
        if (sole.shell < cells || ball_.shell_depth(sole.shell - cells) != sole.depth) return false;
        const std::uint8_t holds = firmest(known(FallingPiece::down(sole, cells)));
        return piece.light_ ? is_open(holds) : !is_firm(holds);
    });
}

CellFall::Afloat CellFall::afloat(const FallingPiece& piece, std::uint32_t cells) const {
    Afloat out;
    out.wet = std::ranges::any_of(piece.soles_, [&](const DeepCellId& sole) {
        return sole.shell > cells && known(FallingPiece::down(sole, cells + 1)).contents == kWater;
    });
    if (!out.wet) return out;
    double under = 0.0;  // the water it takes the place of
    for (const FallingPiece::Part& part : piece.parts) {
        if (part.cell.shell < cells) continue;
        if (known(FallingPiece::down(part.cell, cells)).contents == kWater) under += share_of(part.fill());
    }
    out.floats = under >= piece.weight_;
    return out;
}

bool CellFall::lies_afloat(const FallingPiece& piece) const {
    if (!afloat(piece, 0).wet) return false;
    std::optional<std::uint32_t> surface;  // the highest shell with water beside it
    for (const FallingPiece::Part& part : piece.parts) {
        if (surface && part.cell.shell <= *surface) continue;
        const std::vector<DeepCellId> around = beside(part.cell);
        if (std::ranges::any_of(around, [&](const DeepCellId& id) {
                return id.shell == part.cell.shell && known(id).contents == kWater;
            })) {
            surface = part.cell.shell;
        }
    }
    double under = 0.0;
    for (const FallingPiece::Part& part : piece.parts) {
        if (surface && part.cell.shell <= *surface) under += share_of(part.fill());
    }
    return under >= piece.weight_;
}

void CellFall::put_down(const FallingPiece& piece) {
    std::vector<CellEdit> edits;
    for (const FallingPiece::Part& part : piece.parts) {
        if (part.cell.shell < piece.room) continue;
        const DeepCellId to = FallingPiece::down(part.cell, piece.room);
        if (ball_.shell_depth(to.shell) != to.depth || (!is_firm(firmest(part.fill())) && is_firm(firmest(read_(to))))) continue;
        edits.push_back({to, part.contents, part.shape, part.rest});
    }
    write_(edits);
    known_.clear();
}

bool CellFall::topples(const FallingPiece& piece) const {
    double wood = 0.0, firm = 0.0;
    std::uint32_t lowest = 0xFFFFFFFFu, highest = 0;
    Vec3 middle;
    std::vector<Vec3> places;
    for (const FallingPiece::Part& part : piece.parts) {
        // Its crown counts for how high it is, its wood for how it stands.
        lowest = std::min(lowest, part.cell.shell);
        highest = std::max(highest, part.cell.shell);
        if (!is_firm(firmest(part.fill()))) continue;
        const double weight = weight_of(part.fill());
        firm += weight;
        if (is_wood(firmest(part.fill()))) wood += weight;
        places.push_back(middle_of(ball_, part.cell));
        middle += places.back();
    }
    if (places.empty() || 2.0 * wood < firm || (highest + 1 - lowest) * ball_.shell_thickness() < kTreeM) return false;
    middle = middle / static_cast<double>(places.size());
    const Vec3 up = middle.normalized();
    double tall = 0.0, wide = 0.0;  // how far spread, squared
    for (const Vec3& place : places) {
        const Vec3 from = place - middle;
        const double high = dot(from, up);
        tall += high * high;
        wide += from.length_squared() - high * high;
    }
    return tall > wide;
}

void CellFall::begin_tipping(FallingPiece& piece) const {
    FallingPiece::Tipping t;
    double weight = 0.0;
    for (const FallingPiece::Part& part : piece.parts) {
        const Vec3 place = middle_of(ball_, FallingPiece::down(part.cell, piece.room));
        const double w = weight_of(part.fill());
        weight += w;
        t.middle += place * w;
        if (is_firm(firmest(part.fill()))) t.firm.push_back(place);
    }
    t.middle = t.middle / weight;
    piece.tipping_ = std::move(t);
}

bool CellFall::meets(const FallingPiece::Tipping& tipping, const Turn& turn, double angle, std::size_t every) const {
    for (std::size_t i = 0; i < tipping.firm.size(); i += every) {
        const Vec3 from = tipping.firm[i] - turn.pivot;
        // What is by the edge it turns over goes into it.
        if ((from - turn.axis * dot(from, turn.axis)).length() < kByEdgeM) continue;
        const Vec3 place = turn.turned(tipping.firm[i], angle);
        const std::optional<DeepCellId> cell = ball_.locate(place);
        if (!cell || !is_firm(firmest(known(*cell)))) continue;
        // There is room over a slope.
        const CellShape shape = known(*cell).shape;
        if (!open_rest(*cell) || within_shape(ball_, *cell, shape, place)) return true;
    }
    return false;
}

bool CellFall::try_way(FallingPiece& piece) const {
    FallingPiece::Tipping& t = *piece.tipping_;
    const Vec3 up = t.middle.normalized();
    if (t.tried == kWays) {
        if (!t.way) return false;
        piece.turn = t.way;
        // The rest is of the way it goes.
        double inertia = 0.0, weight = 0.0;
        for (const FallingPiece::Part& part : piece.parts) {
            const Vec3 from = middle_of(ball_, FallingPiece::down(part.cell, piece.room)) - t.way->pivot;
            const double away = (from - t.way->axis * dot(from, t.way->axis)).length();
            const double w = weight_of(part.fill());
            inertia += w * away * away;
            weight += w;
            t.reach = std::max(t.reach, away);
        }
        t.inertia = inertia / weight;
        return true;
    }
    const Vec3 side = cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
    const double around = 2.0 * std::numbers::pi * static_cast<double>(t.tried++) / kWays;
    const Vec3 ahead = side * std::cos(around) + cross(up, side) * std::sin(around);
    // Over the edge, that way, of what it stands on.
    std::optional<Vec3> edge;
    Vec3 under;
    double count = 0.0;
    for (const DeepCellId& sole : piece.soles_) {
        const std::uint32_t down = piece.room + 1;
        if (sole.shell >= down && !is_firm(firmest(known(FallingPiece::down(sole, down))))) continue;
        const DeepCellId stands = FallingPiece::down(sole, piece.room);
        const Vec3 foot = middle_of(ball_, stands).normalized() * ball_.boundary(stands.shell);
        under += foot;
        count += 1.0;
        if (!edge || dot(foot - *edge, ahead) > 0.0) edge = foot;
    }
    if (!edge) return false;
    under = under / count;
    Turn turn{.pivot = under + ahead * dot(*edge - under, ahead), .axis = cross(up, ahead).normalized()};
    // How far it can go, seen through some of its cells.
    const std::size_t every = std::max<std::size_t>(1, t.firm.size() / kTryCells);
    double free = 0.0;
    while (free < 0.5 * std::numbers::pi && !meets(t, turn, free + kTryTurn, every)) free += kTryTurn;
    if (free < kLeastTurn) return true;
    double worth = free / (0.5 * std::numbers::pi);
    worth += kLeans * std::clamp(dot(t.middle - under, ahead), -1.0, 1.0);
    if (watcher_) {
        const Vec3 to = *watcher_ - under;
        worth -= kSpares * dot((to - up * dot(to, up)).normalized(), ahead);
    }
    if (!t.way || worth > t.best) {
        t.best = worth;
        t.way = turn;
    }
    return true;
}

bool CellFall::tip(FallingPiece& piece, double seconds) const {
    const FallingPiece::Tipping& t = *piece.tipping_;
    Turn& turn = *piece.turn;
    const Vec3 up = turn.pivot.normalized();
    const Vec3 ahead = cross(turn.axis, up);
    const double most = kStepCells * ball_.shell_thickness() / t.reach;  // a step, for none to go through a cell
    for (double left = seconds; left > 0.0;) {
        const Vec3 from = turn.turned(t.middle, turn.angle) - turn.pivot;
        // Its weight, ahead of the edge; pushed a little until it is.
        const double lever = std::max(dot(from, ahead), kPush * from.length());
        const double gain = kGravity * lever / t.inertia;
        double dt = std::min(left, kTurnStepS);
        const double speed = turn.speed + gain * dt;
        if (speed * dt > most) dt = most / speed;
        left -= dt;
        const double angle = turn.angle + speed * dt;
        if (angle > kMostTurn || meets(t, turn, angle, 1)) {
            turn.speed = 0.0;
            return true;
        }
        turn.angle = angle;
        turn.speed = speed;
    }
    return false;
}

bool CellFall::open_rest(const DeepCellId& cell) const {
    const CellFill fill = known(cell);
    if (fill.shape == CellShape::Normal) return false;
    if (fill.own_rest()) return is_open(fill.rest);
    const bool top = is_top_shape(fill.shape);
    if (top ? cell.shell + 1 >= ball_.num_shells() : cell.shell == 0) return false;
    DeepCellId next = cell;
    next.shell = top ? cell.shell + 1 : cell.shell - 1;
    if (ball_.shell_depth(next.shell) != next.depth) return false;
    return is_open(top ? known(next).at_bottom() : known(next).at_top());
}

void CellFall::lay_down(FallingPiece& piece) {
    std::vector<CellEdit> edits;
    edited({});  // what is being looked for, again with it there
    for (const FallingPiece::Part& part : turned_cells(ball_, piece, *piece.turn)) {
        const CellFill at = known(part.cell);
        const std::uint8_t there = firmest(at);
        if (is_firm(firmest(part.fill())) && is_firm(there) && open_rest(part.cell) && fills_rest(part.shape, at.shape)) {
            // On a slope: it lies in what the slope leaves of the cell.
            const CellShape shape = dry_shape(at.shape);
            edits.push_back({part.cell, at.contents, shape, part.contents});
            piece.landed.push_back({part.cell, part.contents, *rest(shape)});
            firm_seeds_.insert(part.cell);
            continue;
        }
        if (is_firm(firmest(part.fill())) ? is_firm(there) : !is_open(there)) continue;
        edits.push_back({part.cell, part.contents, part.shape, part.rest});
        piece.landed.push_back(part);
        (is_firm(firmest(part.fill())) ? firm_seeds_ : leaf_seeds_).insert(part.cell);
    }
    write_(edits);
    known_.clear();
}

std::vector<FallingPiece> CellFall::step(double seconds) {
    if (searched()) known_.clear();  // water may have run in since
    std::vector<FallingPiece> stopped;
    const double cell_m = ball_.shell_thickness();
    for (std::size_t i = 0; i < falling_.size();) {
        FallingPiece& piece = falling_[i];
        if (piece.tipping_) {
            if (!piece.turn) {
                // One each sixtieth of a second, for a frame to stay short.
                bool may = true;
                const int ways = std::clamp(static_cast<int>(seconds * 60.0), 1, static_cast<int>(kWays) + 1);
                for (int k = 0; may && !piece.turn && k < ways; ++k) may = try_way(piece);
                if (may) {
                    ++i;
                    continue;
                }
                put_down(piece);
            } else if (tip(piece, seconds)) {
                lay_down(piece);
            } else {
                ++i;
                continue;
            }
            stopped.push_back(std::move(piece));
            falling_.erase(falling_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        bool floats = false;
        piece.speed = std::min(piece.speed + kGravity * seconds, kMostSpeed);
        double left = piece.speed * seconds / cell_m;
        bool stops = false;
        while (!stops && piece.fallen + left >= piece.room) {
            const Afloat water = afloat(piece, piece.room);
            floats = water.floats;
            stops = floats || !has_room(piece, piece.room + 1);
            if (stops) break;
            if (water.wet && piece.speed > kWaterSpeed) {
                // What is left of its way, slower.
                const double past = piece.fallen + left - piece.room;
                left = piece.room - piece.fallen + past * kWaterSpeed / piece.speed;
                piece.speed = kWaterSpeed;
            }
            ++piece.room;
        }
        if (!stops) {
            piece.fallen += left;
            ++i;
            continue;
        }
        piece.fallen = piece.room;
        piece.speed = 0.0;
        if (!floats && topples(piece)) {
            begin_tipping(piece);
            ++i;
            continue;
        }
        put_down(piece);
        stopped.push_back(std::move(piece));
        falling_.erase(falling_.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return stopped;
}

void CellFall::settle() {
    while (!still()) {
        (void)search(kMostCells);
        (void)step(1.0);
    }
}

}  // namespace sphorex::terrain
