#include "sphorex/terrain/cell_fall.hpp"

#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/deep_material.hpp"

#include <algorithm>
#include <cmath>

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

const std::pair<std::uint8_t, CellShape>& CellFall::known(const DeepCellId& cell) const {
    const auto found = known_.find(cell);
    return found != known_.end() ? found->second : known_.emplace(cell, read_(cell)).first->second;
}

std::vector<CellFall::Joined> CellFall::joined(const DeepCellId& cell) const {
    std::vector<Joined> out;
    const auto& [contents, shape] = known(cell);
    for (const DeepCellId& next : beside(cell)) {
        const auto& [holds, shape_there] = known(next);
        if (cell_bond(ball_, cell, {contents, shape}, next, {holds, shape_there}) != Bond::None) {
            out.push_back({next, holds});
        }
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
        const auto& [contents, shape] = known(cell);
        if (!is_open(contents)) {
            // Whole, it touches all it did before, or more.
            if (shape == CellShape::Normal) continue;
            (is_light(contents) ? leaf_seeds_ : firm_seeds_).insert(cell);
        }
        for (const DeepCellId& next : beside(cell)) {
            const std::uint8_t holds = known(next).first;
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
    const std::uint8_t holds = known(from).first;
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
    const bool fixed = known(cell).first == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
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
        const auto& [contents, shape] = known(cell);
        piece.parts.push_back({cell, contents, dry_shape(shape)});
        piece.weight_ += cell_weight(contents) * volume_share(shape);
        if (is_firm(contents)) firm.insert(cell);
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
        const std::uint8_t holds = known(FallingPiece::down(sole, cells)).first;
        return piece.light_ ? is_open(holds) : !is_firm(holds);
    });
}

CellFall::Afloat CellFall::afloat(const FallingPiece& piece, std::uint32_t cells) const {
    Afloat out;
    out.wet = std::ranges::any_of(piece.soles_, [&](const DeepCellId& sole) {
        return sole.shell > cells && known(FallingPiece::down(sole, cells + 1)).first == kWater;
    });
    if (!out.wet) return out;
    double under = 0.0;  // the water it takes the place of
    for (const FallingPiece::Part& part : piece.parts) {
        if (part.cell.shell < cells) continue;
        if (known(FallingPiece::down(part.cell, cells)).first == kWater) under += volume_share(part.shape);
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
                return id.shell == part.cell.shell && known(id).first == kWater;
            })) {
            surface = part.cell.shell;
        }
    }
    double under = 0.0;
    for (const FallingPiece::Part& part : piece.parts) {
        if (surface && part.cell.shell <= *surface) under += volume_share(part.shape);
    }
    return under >= piece.weight_;
}

void CellFall::put_down(const FallingPiece& piece) {
    std::vector<CellEdit> edits;
    for (const FallingPiece::Part& part : piece.parts) {
        if (part.cell.shell < piece.room) continue;
        const DeepCellId to = FallingPiece::down(part.cell, piece.room);
        if (ball_.shell_depth(to.shell) != to.depth || (!is_firm(part.contents) && is_firm(read_(to).first))) continue;
        edits.push_back({to, part.contents, part.shape});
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
        piece.speed = std::min(piece.speed + kGravity * seconds, kMostSpeed);
        double left = piece.speed * seconds / cell_m;
        bool stops = false;
        while (!stops && piece.fallen + left >= piece.room) {
            const Afloat water = afloat(piece, piece.room);
            stops = water.floats || !has_room(piece, piece.room + 1);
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
