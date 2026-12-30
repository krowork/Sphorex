// The pieces that fall, from when they are let loose until they are cells
// again: see cell_pieces.hpp.
#include "cell_pieces.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace sphorex::terrain::fall {

namespace {

/// Of those it will lie in, so many are looked at a step.
constexpr std::size_t kLayCells = 384;

}  // namespace

bool Pieces::blows_known() const noexcept {
    return std::ranges::all_of(blows_, [](const auto& b) { return b.second.stage == Blow::Stage::Known; });
}

bool Pieces::lying() const noexcept {
    return std::ranges::any_of(falling_, [](const FallingPiece& p) { return p.motion == FallingPiece::Motion::Lies && !p.flight; });
}

void Pieces::put_down(const FallingPiece& piece) {
    std::vector<FallingPiece::Part> parts;
    for (FallingPiece::Part part : piece.parts) {
        if (part.cell.shell < piece.room) continue;
        part.cell = FallingPiece::down(part.cell, piece.room);
        if (ball_.shell_depth(part.cell.shell) == part.cell.depth) parts.push_back(part);
    }
    (void)cells_.lie(parts, true);
    // It weighs on what it lies on.
    for (const DeepCellId& sole : piece.soles_) {
        if (!piece.light_ && sole.shell >= piece.room) bearing_.bear(FallingPiece::down(sole, piece.room));
    }
}

bool Pieces::lay_down(FallingPiece& piece) {
    FallingPiece::Tipping& t = *piece.tipping_;
    if (!t.lies) {
        t.lies = turned_cells(ball_, piece, *piece.turn);
        return false;
    }
    for (std::size_t k = 0; k < kLayCells && t.looked < t.lies->size(); ++k) {
        const FallingPiece::Part& part = (*t.lies)[t.looked++];
        (void)cells_.known(part.cell);
        if (const std::optional<DeepCellId> next = cells_.beside_rest(part.cell, part.shape)) (void)cells_.known(*next);
    }
    if (t.looked < t.lies->size()) return false;
    begin_again_();  // what is being looked for, again with it there
    piece.landed = cells_.lie(*t.lies, false);
    for (const FallingPiece::Part& part : piece.landed) {
        const bool firm = is_firm(firmest(part.fill()));
        loose_.look_at(part.cell, firmest(part.fill()));
        if (firm) bearing_.bear(part.cell);
    }
    return true;
}

std::vector<FallingPiece> Pieces::step(double seconds) {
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

std::size_t Pieces::flying() const noexcept {
    return static_cast<std::size_t>(std::ranges::count_if(falling_, [](const FallingPiece& p) { return p.flight.has_value(); }));
}

bool Pieces::crowded(std::size_t more) const noexcept {
    // Those that stopped in this step() are still there, without parts.
    const auto falls = [](const FallingPiece& p) { return !p.flight && !p.parts.empty(); };
    return static_cast<std::size_t>(std::ranges::count_if(falling_, falls)) + more >= CellFall::kMostFalling;
}

bool Pieces::move(FallingPiece& piece, double seconds) {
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

bool Pieces::fall_down(FallingPiece& piece, double seconds) {
    const double from = piece.fallen, was = piece.speed;
    piece.speed = std::min(piece.speed + CellFall::kGravity * seconds, CellFall::kMostSpeed);
    double left = piece.speed * seconds / ball_.shell_thickness();
    bool floats = false, stops = false;
    while (!stops && piece.fallen + left >= piece.room) {
        const Afloat water = afloat(piece, piece.room);
        floats = water.floats;
        stops = floats || !has_room(piece, piece.room + 1);
        if (stops) break;
        if (water.wet && piece.speed > CellFall::kWaterSpeed) {
            // What is left of its way, slower.
            const double past = piece.fallen + left - piece.room;
            left = piece.room - piece.fallen + past * CellFall::kWaterSpeed / piece.speed;
            piece.speed = CellFall::kWaterSpeed;
        }
        ++piece.room;
    }
    if (!stops) {
        piece.fallen += left;
        return false;
    }
    piece.fallen = piece.room;
    if (!floats) {
        std::vector<DeepCellId> under;
        for (const DeepCellId& sole : piece.soles_) {
            if (sole.shell <= piece.room) continue;
            const DeepCellId cell = FallingPiece::down(sole, piece.room + 1);
            if (cell.depth == ball_.shell_depth(cell.shell) && is_firm(firmest(cells_.known(cell)))) under.push_back(cell);
        }
        // No faster than so far down has it, however long the step.
        const double all = piece.speed, way = (piece.fallen - from) * ball_.shell_thickness();
        piece.speed = std::min(all, std::sqrt(was * was + 2.0 * CellFall::kGravity * way));
        const std::optional<bool> stands = bears(piece, std::move(under));
        if (!stands) return false;  // it waits on it
        blows_.erase(piece.number);
        piece.speed = all;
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

FallingPiece Pieces::gather(const std::vector<DeepCellId>& cells) const {
    FallingPiece piece;
    for (const DeepCellId& cell : cells) {
        const CellFill& fill = cells_.known(cell);
        piece.parts.push_back({cell, fill.contents, dry_shape(fill.shape), fill.rest});
    }
    std::ranges::sort(piece.parts, {}, &FallingPiece::Part::cell);
    shake_off(piece);
    find_soles(piece);
    return piece;
}

void Pieces::shake_off(FallingPiece& piece) const {
    std::unordered_map<DeepCellId, FallingPiece::Part*> snow;
    for (FallingPiece::Part& part : piece.parts) {
        if (is_snow(firmest(part.fill()))) snow.emplace(part.cell, &part);
    }
    if (snow.empty()) return;
    // From the leaves on, through all the snow over them.
    std::vector<std::pair<DeepCellId, std::uint8_t>> next;
    for (const FallingPiece::Part& part : piece.parts) {
        if (is_light(firmest(part.fill()))) next.emplace_back(part.cell, part.contents);
    }
    while (!next.empty() && !snow.empty()) {
        const auto [cell, leaves] = next.back();
        next.pop_back();
        for (const DeepCellId& beside : cells_.beside(cell)) {
            const auto found = snow.find(beside);
            if (found == snow.end()) continue;
            FallingPiece::Part& part = *found->second;
            if (is_snow(part.contents)) part.contents = leaves;
            if (is_snow(part.rest)) part.rest = kRestAsBeside;
            snow.erase(found);
            next.emplace_back(beside, leaves);
        }
    }
}

void Pieces::find_soles(FallingPiece& piece) const {
    std::unordered_set<DeepCellId> firm;
    for (const FallingPiece::Part& part : piece.parts) {
        piece.weight_ += cells_.weight_of(part.fill());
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

void Pieces::take_out(FallingPiece& piece, std::vector<DeepCellId>& left) {
    piece.number = ++number_;
    std::vector<CellEdit> edits;
    for (const FallingPiece::Part& part : piece.parts) {
        edits.push_back({part.cell, kAir, CellShape::Normal});
        left.push_back(part.cell);
    }
    cells_.write(edits);
}

bool Pieces::let_loose(const std::vector<DeepCellId>& cells, std::vector<DeepCellId>& left) {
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

bool Pieces::has_room(const FallingPiece& piece, std::uint32_t cells) const {
    return std::ranges::all_of(piece.soles_, [&](const DeepCellId& sole) {
        if (sole.shell < cells || ball_.shell_depth(sole.shell - cells) != sole.depth) return false;
        const std::uint8_t holds = firmest(cells_.known(FallingPiece::down(sole, cells)));
        return piece.light_ ? is_open(holds) : !is_firm(holds);
    });
}

Pieces::Afloat Pieces::afloat(const FallingPiece& piece, std::uint32_t cells) const {
    Afloat out;
    out.wet = std::ranges::any_of(piece.soles_, [&](const DeepCellId& sole) {
        return sole.shell > cells && cells_.known(FallingPiece::down(sole, cells + 1)).contents == kWater;
    });
    if (!out.wet) return out;
    double under = 0.0;  // the water it takes the place of
    for (const FallingPiece::Part& part : piece.parts) {
        if (part.cell.shell < cells) continue;
        if (cells_.known(FallingPiece::down(part.cell, cells)).contents == kWater) under += cells_.share_of(part.fill());
    }
    out.floats = under >= piece.weight_;
    return out;
}

bool Pieces::lies_afloat(const FallingPiece& piece) const {
    if (!afloat(piece, 0).wet) return false;
    std::optional<std::uint32_t> surface;  // the highest shell with water beside it
    for (const FallingPiece::Part& part : piece.parts) {
        if (surface && part.cell.shell <= *surface) continue;
        const std::vector<DeepCellId> around = cells_.beside(part.cell);
        if (std::ranges::any_of(around, [&](const DeepCellId& id) {
                return id.shell == part.cell.shell && cells_.known(id).contents == kWater;
            })) {
            surface = part.cell.shell;
        }
    }
    double under = 0.0;
    for (const FallingPiece::Part& part : piece.parts) {
        if (surface && part.cell.shell <= *surface) under += cells_.share_of(part.fill());
    }
    return under >= piece.weight_;
}

}  // namespace sphorex::terrain::fall
