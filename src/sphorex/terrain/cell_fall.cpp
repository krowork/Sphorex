#include "sphorex/terrain/cell_fall.hpp"

#include "sphorex/deep_mesh.hpp"
#include "cell_fall_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <utility>

namespace sphorex::terrain {

namespace {

using namespace fall;

/// How dense leaves and twigs themselves are, without the gaps between them.
constexpr double kTwigs = 0.5;

bool is_wood(std::uint8_t contents) {
    const auto material = static_cast<DeepMaterial>(contents);
    return material == DeepMaterial::Bark || material == DeepMaterial::PaleBark;
}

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
/// What it will hit is worked out from this long before (s).
constexpr double kSoonS = 0.6;
constexpr std::size_t kSoonCells = 512;
/// Of those it will lie in, so many are looked at a step.
constexpr std::size_t kLayCells = 384;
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

/// How far its weight is from over that foot, over how high it is: under 0,
/// it is past it.
double from_tipping(const std::vector<Vec3>& feet, const Vec3& middle, const Vec3& ahead) {
    const Vec3 from = middle - edge_of(feet, ahead);
    return -dot(from, ahead) / std::max(0.5, dot(from, middle.normalized()));
}

}  // namespace

double CellFall::weight_of(const CellFill& fill) const {
    const double share = volume_share(fill.shape);
    return matters_[fill.contents].density * share +
           (fill.own_rest() ? matters_[fill.rest].density * (1.0 - share) : 0.0);
}

double CellFall::share_of(const CellFill& fill) const {
    const auto full = [&](std::uint8_t contents) {
        return is_light(contents) ? std::min(1.0, matters_[contents].density / kTwigs) : is_open(contents) ? 0.0 : 1.0;
    };
    const double share = volume_share(fill.shape);
    return full(fill.contents) * share + (fill.own_rest() ? full(fill.rest) * (1.0 - share) : 0.0);
}

double CellFall::tonnes_of(const DeepCellId& cell, const CellFill& fill) const {
    return weight_of(fill) * area_of(ball_, cell) * ball_.shell_thickness();
}

CellFall::CellFall(const DeepBall& ball, Read read, Write write, const Matters& matters)
    : ball_(ball), read_(std::move(read)), write_(std::move(write)), matters_(matters) {}

bool CellFall::searched() const noexcept {
    return gusts_.empty() && firm_seeds_.empty() && leaf_seeds_.empty() && !looking_ && hang_seeds_.empty() && stand_seeds_.empty() &&
           !hanging_ && !standing_ &&
           std::ranges::all_of(blows_, [](const auto& b) { return b.second.stage == Blow::Stage::Known; });
}

void CellFall::write(std::span<const CellEdit> edits) {
    write_(edits);
    // The rest is as it was: to read it all again would take far longer than all
    // else. Who writes may take a while to: they are as if they were already.
    for (const CellEdit& edit : edits) {
        for (const DeepCellId& next : beside(edit.id)) known_.erase(next);
    }
    for (const CellEdit& edit : edits) known_[edit.id] = {edit.contents, edit.shape, edit.rest};
    firm_.clear();
    blows_.clear();
    if (!gusts_.empty()) gusts_.front().blow.reset();
    bear_again();
}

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
    firm_.clear();
    blows_.clear();
    if (!gusts_.empty()) gusts_.front().blow.reset();
    bear_again();
    if (looking_ && looking_->collapses) {
        // Held, for all that is known: it is weighed again.
        for (const DeepCellId& cell : looking_->seen) bear(cell);
        looking_.reset();
    }
    if (looking_) {
        (looking_->phase == Phase::LeavesAlone ? leaf_seeds_ : firm_seeds_).insert(looking_->from);
        looking_.reset();
    }
    for (const DeepCellId& cell : cells) {
        const std::uint8_t contents = firmest(known(cell));
        if (!is_open(contents)) {
            // Whole, it touches all it did before, or more.
            if (is_firm(contents)) bear(cell);
            if (known(cell).shape == CellShape::Normal) continue;
            (is_light(contents) ? leaf_seeds_ : firm_seeds_).insert(cell);
        }
        for (const DeepCellId& next : beside(cell)) {
            const std::uint8_t holds = firmest(known(next));
            if (!is_open(holds)) (is_light(holds) ? leaf_seeds_ : firm_seeds_).insert(next);
            if (is_firm(holds)) bear(next);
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
        // All of them are loose: now what goes with them.
        look_for_strays(s);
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

void CellFall::look_for_strays(Search& s) {
    s.phase = Phase::Strays;
    s.around.assign(s.seen.begin(), s.seen.end());
    std::ranges::sort(s.around);
}

std::vector<DeepCellId> CellFall::around(const DeepCellId& cell) const {
    const auto corners = [&](const DeepCellId& id) {
        const SphericalTri t = ball_.triangle(id);
        return std::array<Vec3, 3>{t.a, t.b, t.c};
    };
    const std::array<Vec3, 3> its = corners(cell);
    const double same = 0.1 * (its[0] - its[1]).length();
    std::vector<DeepCellId> out{cell};
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (const DeepCellId& next : beside(out[i])) {
            if (next.shell != cell.shell || std::ranges::find(out, next) != out.end()) continue;
            const std::array<Vec3, 3> of = corners(next);
            const bool shares = std::ranges::any_of(its, [&](const Vec3& a) {
                return std::ranges::any_of(of, [&](const Vec3& b) { return (a - b).length() < same; });
            });
            if (shares) out.push_back(next);
        }
    }
    return out;
}

void CellFall::look_strays(Search& s) const {
    if (s.around.empty()) {
        s.phase = Phase::Leaves;
        for (const DeepCellId& cell : s.seen) s.leaves.push({cell, 0});
        return;
    }
    const DeepCellId cell = s.around.back();
    s.around.pop_back();
    for (const DeepCellId& column : around(cell)) {
        for (int up = -1; up <= 1; ++up) {
            if ((up < 0 && column.shell == 0) || (up > 0 && column.shell + 1 >= ball_.num_shells())) continue;
            DeepCellId near = column;
            near.shell = static_cast<std::uint32_t>(static_cast<int>(near.shell) + up);
            // Where cells of another size begin, it does without.
            if (ball_.shell_depth(near.shell) != near.depth) continue;
            if (s.seen.contains(near) || s.stand.contains(near) || !is_firm(firmest(known(near)))) continue;
            std::vector<DeepCellId> with{near};
            std::unordered_set<DeepCellId> found{near};
            bool stands = false;
            for (std::size_t i = 0; i < with.size() && !stands; ++i) {
                for (const auto& [next, holds] : joined(with[i])) {
                    if (!is_firm(holds) || s.seen.contains(next)) continue;
                    stands = stands || s.stand.contains(next) || with.size() >= kMostStray;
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

bool CellFall::look_with(Search& s, std::vector<DeepCellId>& loose) const {
    if (s.phase != Phase::Strays) return look_leaves(s, loose);
    look_strays(s);
    return false;
}

bool CellFall::look_leaves(Search& s, std::vector<DeepCellId>& loose) const {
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
        }
    }
    return true;
}

void CellFall::all_go(const Search& s, const std::vector<DeepCellId>& loose) {
    for (const auto& [cell, away] : s.from_loose) {
        if (!s.from_standing.contains(cell)) leaf_seeds_.insert(cell);
    }
    for (const DeepCellId& cell : loose) {
        firm_seeds_.erase(cell);
        leaf_seeds_.erase(cell);
    }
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
        case Phase::Strays:
        case Phase::Leaves:
            if (!look_with(*looking_, loose)) return false;
            all_go(*looking_, loose);
            return true;
        case Phase::LeavesAlone: break;
    }
    return look_leaves_alone(loose);
}

std::vector<DeepCellId> CellFall::search(std::size_t most) {
    std::vector<DeepCellId> left;
    for (std::size_t looked = 0; looked < most && !searched(); ++looked) {
        if (look_blows(left)) continue;  // a piece waits for it
        if (look_gusts(left)) continue;  // before what it pushes falls straight down
        if (!looking_) {
            if (!firm_seeds_.empty() || !leaf_seeds_.empty()) {
                begin_next();
            } else {
                (void)look_bearing(left);
            }
            continue;
        }
        std::vector<DeepCellId> loose;
        if (!look(loose)) continue;
        const bool collapses = looking_->collapses;
        looking_.reset();
        if (loose.empty()) continue;
        if (!let_loose(loose, left)) {
            // They rest on something as they are.
            held_.insert(loose.begin(), loose.end());
        } else if (collapses) {
            look_beside(loose);
        }
    }
    if (searched()) known_.clear();
    return left;
}

FallingPiece CellFall::gather(const std::vector<DeepCellId>& cells) const {
    FallingPiece piece;
    for (const DeepCellId& cell : cells) {
        const CellFill& fill = known(cell);
        piece.parts.push_back({cell, fill.contents, dry_shape(fill.shape), fill.rest});
    }
    std::ranges::sort(piece.parts, {}, &FallingPiece::Part::cell);
    find_soles(piece);
    return piece;
}

void CellFall::find_soles(FallingPiece& piece) const {
    std::unordered_set<DeepCellId> firm;
    for (const FallingPiece::Part& part : piece.parts) {
        piece.weight_ += weight_of(part.fill());
        if (is_firm(firmest(part.fill()))) firm.insert(part.cell);
    }
    piece.light_ = firm.empty();
    if (piece.light_) {
        for (const FallingPiece::Part& part : piece.parts) firm.insert(part.cell);
    }
    for (const DeepCellId& cell : firm) {
        if (cell.shell == 0 || !firm.contains(FallingPiece::down(cell, 1))) piece.soles_.push_back(cell);
    }
}

void CellFall::take_out(FallingPiece& piece, std::vector<DeepCellId>& left) {
    piece.number = ++number_;
    std::vector<CellEdit> edits;
    for (const FallingPiece::Part& part : piece.parts) {
        edits.push_back({part.cell, kAir, CellShape::Normal});
        left.push_back(part.cell);
    }
    write(edits);
}

bool CellFall::let_loose(const std::vector<DeepCellId>& cells, std::vector<DeepCellId>& left) {
    FallingPiece piece = gather(cells);
    if (!has_room(piece, 1) || lies_afloat(piece)) return false;
    piece.room = 1;
    if (blast_ && (middle_of(ball_, piece.parts.front().cell) - blast_->place).length() < blast_->reach) {
        piece.away_ = blast_->place;
    }
    take_out(piece, left);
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
    std::vector<FallingPiece::Part> parts;
    for (FallingPiece::Part part : piece.parts) {
        if (part.cell.shell < piece.room) continue;
        part.cell = FallingPiece::down(part.cell, piece.room);
        if (ball_.shell_depth(part.cell.shell) == part.cell.depth) parts.push_back(part);
    }
    (void)lie(parts, true);
    // It weighs on what it lies on.
    for (const DeepCellId& sole : piece.soles_) {
        if (!piece.light_ && sole.shell >= piece.room) bear(FallingPiece::down(sole, piece.room));
    }
}

std::vector<FallingPiece::Part> CellFall::lie(std::span<const FallingPiece::Part> parts, bool over_leaves) {
    std::vector<FallingPiece::Part> out;
    std::vector<CellEdit> edits;
    for (const FallingPiece::Part& part : parts) {
        const CellFill at = known(part.cell);
        const std::uint8_t there = firmest(at);
        const bool firm = is_firm(firmest(part.fill()));
        if (firm && is_firm(there) && open_rest(part.cell) && fills_rest(part.shape, at.shape)) {
            // On a slope: it lies in what the slope leaves of the cell.
            const CellShape shape = dry_shape(at.shape);
            edits.push_back({part.cell, at.contents, shape, part.contents});
            out.push_back({part.cell, part.contents, *rest(shape)});
            continue;
        }
        if (is_firm(there) || (!firm && !over_leaves && !is_open(there))) continue;
        edits.push_back({part.cell, part.contents, part.shape, part.rest});
        out.push_back(part);
    }
    if (edits.empty()) return out;
    keep_rests_open(edits);
    write(edits);
    return out;
}

Vec3 CellFall::way_ahead(const FallingPiece::Tipping& t, std::size_t n, std::size_t of) const {
    const Vec3 up = t.middle.normalized();
    Vec3 side = cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
    if (const std::optional<Vec3>& from = t.away ? t.away : watcher_) {
        const Vec3 away = t.middle - *from;
        const Vec3 level = away - up * dot(away, up);
        if (level.length() > 0.1) side = level.normalized();
    }
    const double around = 2.0 * std::numbers::pi * static_cast<double>(n) / static_cast<double>(of);
    return side * std::cos(around) + cross(up, side) * std::sin(around);
}

bool CellFall::topples(FallingPiece& piece) const {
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
    for (const FallingPiece::Part& part : piece.parts) {
        // The crown of a tree counts for how high it is, its wood for how it stands.
        lowest = std::min(lowest, part.cell.shell);
        highest = std::max(highest, part.cell.shell);
        if (!is_firm(firmest(part.fill()))) continue;
        const double weight = weight_of(part.fill());
        firm += weight;
        if (is_wood(firmest(part.fill()))) wood += weight;
    }
    const bool high = (highest + 1 - lowest) * ball_.shell_thickness() >= kLeastHighM;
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
    t.steady = least < -kOut ? -kOut : kUnsteady;
    return least < -kOut || (high && least < kUnsteady);
}

void CellFall::begin_tipping(FallingPiece& piece) const {
    FallingPiece::Tipping t;
    t.away = piece.away_;
    double weight = 0.0;
    for (const FallingPiece::Part& part : piece.parts) {
        const Vec3 place = middle_of(ball_, FallingPiece::down(part.cell, piece.room));
        const double w = weight_of(part.fill());
        weight += w;
        t.middle += place * w;
        t.tonnes += tonnes_of(part.cell, part.fill());
        if (is_firm(firmest(part.fill()))) t.firm.push_back(place);
    }
    t.middle = t.middle / weight;
    for (const DeepCellId& sole : piece.soles_) {
        const std::uint32_t down = piece.room + 1;
        if (sole.shell >= down && !is_firm(firmest(known(FallingPiece::down(sole, down))))) continue;
        const DeepCellId stands = FallingPiece::down(sole, piece.room);
        const SphericalTri tri = ball_.triangle(stands);
        for (const Vec3& corner : {tri.a, tri.b, tri.c}) t.corners.push_back(corner * ball_.boundary(stands.shell));
        t.feet.push_back((tri.a + tri.b + tri.c).normalized() * ball_.boundary(stands.shell));
    }
    for (const Vec3& foot : t.feet) t.under += foot;
    if (!t.feet.empty()) t.under = t.under / static_cast<double>(t.feet.size());
    piece.tipping_ = std::move(t);
}

template <typename Look>
bool CellFall::open_rest(const DeepCellId& cell, const Look& read) const {
    const CellFill fill = read(cell);
    if (fill.shape == CellShape::Normal) return false;
    if (fill.own_rest()) return is_open(fill.rest);
    const std::optional<DeepCellId> next = beside_rest(cell, fill.shape);
    if (!next) return false;
    const CellFill other = read(*next);
    return is_open(is_top_shape(fill.shape) ? other.at_bottom() : other.at_top());
}

bool CellFall::open_rest(const DeepCellId& cell) const {
    return open_rest(cell, [&](const DeepCellId& id) { return known(id); });
}

template <typename Look>
bool CellFall::firm_in(const DeepCellId& cell, const Vec3& place, const Look& read) const {
    const CellFill fill = read(cell);
    return is_firm(firmest(fill)) && (!open_rest(cell, read) || within_shape(ball_, cell, fill.shape, place));
}

std::optional<DeepCellId> CellFall::firm_at(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
    if (!cell) return std::nullopt;
    const auto [firm, first] = firm_.try_emplace(*cell, false);
    if (first) firm->second = is_firm(firmest(known(*cell)));
    if (!firm->second) return std::nullopt;
    return firm_in(*cell, place, [&](const DeepCellId& id) { return known(id); }) ? cell : std::nullopt;
}

bool CellFall::firm_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
    return cell && firm_in(*cell, place, read_);
}

bool CellFall::wet_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
    return cell && read_(*cell).contents == kWater;
}

std::optional<CellFall::Contact> CellFall::meets(const FallingPiece::Tipping& tipping, const Turn& turn, double angle,
                                                 std::size_t every) const {
    const double by_edge = tipping.reach > 0.0
                               ? std::max(std::min(kByEdgeM, 0.5 * tipping.reach), kByEdge * tipping.reach)
                               : kByEdgeM;
    for (std::size_t i = 0; i < tipping.firm.size(); i += every) {
        const Vec3 from = tipping.firm[i] - turn.pivot;
        // What is by the edge it turns over goes into it.
        if ((from - turn.axis * dot(from, turn.axis)).length() < by_edge) continue;
        const Vec3 place = turn.turned(tipping.firm[i], angle);
        const std::optional<DeepCellId> cell = firm_at(place);
        // What came to lie where it is by now, as it was turning, lets it out.
        if (cell && (turn.angle == 0.0 || !firm_at(turn.turned(tipping.firm[i], turn.angle)))) {
            return Contact{*cell, place};
        }
    }
    return std::nullopt;
}

void CellFall::set_way(FallingPiece& piece, const Turn& way) const {
    FallingPiece::Tipping& t = *piece.tipping_;
    piece.turn = way;
    piece.motion = FallingPiece::Motion::Turns;
    double inertia = 0.0, weight = 0.0;
    for (const FallingPiece::Part& part : piece.parts) {
        const Vec3 from = middle_of(ball_, FallingPiece::down(part.cell, piece.room)) - way.pivot;
        const double away = (from - way.axis * dot(from, way.axis)).length();
        const double w = weight_of(part.fill());
        inertia += w * away * away;
        weight += w;
        t.reach = std::max(t.reach, away);
    }
    t.inertia = inertia / weight;
}

bool CellFall::try_way(FallingPiece& piece) const {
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
    const std::size_t every = std::max<std::size_t>(1, t.firm.size() / kTryCells);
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

bool CellFall::turn_back(FallingPiece& piece) {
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

bool CellFall::tip(FallingPiece& piece, double seconds) {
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
        const std::optional<Contact> contact = meets(t, turn, angle, 1);
        const std::optional<bool> stops = contact ? stands(piece, *contact) : std::optional(angle > kMostTurn);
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
        const std::size_t every = std::max<std::size_t>(1, t.firm.size() / kSoonCells);
        const std::optional<Contact> soon = meets(t, turn, turn.angle + turn.speed * kSoonS, every);
        if (soon) look_at_blow(piece, *soon);
    }
    return false;
}

std::optional<DeepCellId> CellFall::beside_rest(const DeepCellId& cell, CellShape shape) const {
    if (shape == CellShape::Normal) return std::nullopt;
    const bool top = is_top_shape(shape);
    if (top ? cell.shell + 1 >= ball_.num_shells() : cell.shell == 0) return std::nullopt;
    DeepCellId next = cell;
    next.shell = top ? cell.shell + 1 : cell.shell - 1;
    return ball_.shell_depth(next.shell) == next.depth ? std::optional(next) : std::nullopt;
}

void CellFall::keep_rests_open(std::vector<CellEdit>& edits) const {
    std::unordered_map<DeepCellId, CellFill> now;
    for (const CellEdit& edit : edits) now.emplace(edit.id, CellFill{edit.contents, edit.shape, edit.rest});
    for (CellEdit& edit : edits) {
        if (edit.rest != kRestAsBeside) continue;
        const std::optional<DeepCellId> next = beside_rest(edit.id, edit.shape);
        if (!next) continue;
        const bool top = is_top_shape(edit.shape);
        const auto facing = [&](const CellFill& fill) { return top ? fill.at_bottom() : fill.at_top(); };
        const CellFill& was = known(*next);
        const auto found = now.find(*next);
        if (found != now.end()) {
            // Of the piece itself, unless it shares that cell with what was there,
            // and that is what faces this one.
            const bool shares = is_firm(firmest(was));
            const bool its = top ? is_bottom_shape(found->second.shape) : is_top_shape(found->second.shape);
            if (!shares || its) continue;
        }
        if (is_open(facing(found != now.end() ? found->second : was))) continue;
        edit.rest = known(edit.id).contents == kWater ? kWater : kAir;
    }
}

bool CellFall::lay_down(FallingPiece& piece) {
    FallingPiece::Tipping& t = *piece.tipping_;
    if (!t.lies) {
        t.lies = turned_cells(ball_, piece, *piece.turn);
        return false;
    }
    for (std::size_t k = 0; k < kLayCells && t.looked < t.lies->size(); ++k) {
        const FallingPiece::Part& part = (*t.lies)[t.looked++];
        (void)known(part.cell);
        if (const std::optional<DeepCellId> next = beside_rest(part.cell, part.shape)) (void)known(*next);
    }
    if (t.looked < t.lies->size()) return false;
    const auto read = std::move(known_);
    edited({});  // what is being looked for, again with it there
    known_ = read;
    piece.landed = lie(*t.lies, false);
    for (const FallingPiece::Part& part : piece.landed) {
        const bool firm = is_firm(firmest(part.fill()));
        (firm ? firm_seeds_ : leaf_seeds_).insert(part.cell);
        if (firm) bear(part.cell);
    }
    return true;
}

std::vector<FallingPiece> CellFall::step(double seconds) {
    if (still()) blast_.reset();
    // Water may have run in since; but what lies down is still being looked at.
    if (searched() && std::ranges::none_of(falling_, [](const FallingPiece& p) { return p.motion == FallingPiece::Motion::Lies && !p.flight; })) {
        known_.clear();
    }
    std::vector<FallingPiece> stopped;
    fly(seconds);
    land_thrown(stopped);
    for (FallingPiece& piece : falling_) {
        if (move(piece, seconds)) stopped.push_back(std::exchange(piece, {}));
    }
    std::erase_if(falling_, [](const FallingPiece& piece) { return piece.parts.empty(); });
    std::ranges::move(broken_, std::back_inserter(falling_));
    broken_.clear();
    return stopped;
}

std::size_t CellFall::flying() const noexcept {
    return static_cast<std::size_t>(std::ranges::count_if(falling_, [](const FallingPiece& p) { return p.flight.has_value(); }));
}

bool CellFall::crowded(std::size_t more) const noexcept {
    // Those that stopped in this step() are still there, without parts.
    const auto falls = [](const FallingPiece& p) { return !p.flight && !p.parts.empty(); };
    return static_cast<std::size_t>(std::ranges::count_if(falling_, falls)) + more >= kMostFalling;
}

bool CellFall::move(FallingPiece& piece, double seconds) {
    using enum FallingPiece::Motion;
    switch (piece.motion) {
        case Falls: return fall_down(piece, seconds);
        case Leans: return lean(piece, seconds);
        case Turns:
            if (!tip(piece, seconds) || turn_back(piece)) return false;
            piece.motion = Lies;
            [[fallthrough]];
        case Lies: return lay_down(piece);
        case Flies: break;  // fly() has done it
    }
    return false;
}

bool CellFall::lean(FallingPiece& piece, double seconds) {
    // One each sixtieth of a second, for a frame to stay short.
    const int ways = std::clamp(static_cast<int>(seconds * 60.0), 1, static_cast<int>(kWays) + 1);
    for (int k = 0; piece.motion == FallingPiece::Motion::Leans && k < ways; ++k) {
        if (try_way(piece)) continue;
        put_down(piece);
        return true;
    }
    return false;
}

bool CellFall::fall_down(FallingPiece& piece, double seconds) {
    piece.speed = std::min(piece.speed + kGravity * seconds, kMostSpeed);
    double left = piece.speed * seconds / ball_.shell_thickness();
    bool floats = false, stops = false;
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
        return false;
    }
    piece.fallen = piece.room;
    if (!floats) {
        begin_tipping(piece);
        if (breaks(piece, nullptr)) return false;
        piece.speed = 0.0;
        if (topples(piece)) {
            piece.motion = FallingPiece::Motion::Leans;
            return false;
        }
        piece.tipping_.reset();
    }
    piece.speed = 0.0;
    put_down(piece);
    return true;
}

void CellFall::settle() {
    while (!still()) {
        (void)search(kMostCells);
        (void)step(1.0);
    }
}

}  // namespace sphorex::terrain
