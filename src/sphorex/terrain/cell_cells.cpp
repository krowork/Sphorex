// The cells as those that fall find them: see cell_cells.hpp.
#include "cell_cells.hpp"

#include "sphorex/deep_mesh.hpp"

#include <algorithm>
#include <bit>
#include <array>
#include <utility>

namespace sphorex::terrain::fall {

namespace {

/// How dense leaves and twigs themselves are, without the gaps between them.
constexpr double kTwigs = 0.5;
/// So many columns are kept at most.
constexpr std::size_t kMostColumns = std::size_t{1} << 18;

}  // namespace

std::size_t KnownCells::slot_of(const DeepCellId& cell) const noexcept {
    std::uint64_t h = std::hash<DeepCellId>{}(cell) * 0x9E3779B97F4A7C15ull;
    h ^= h >> 32;
    std::size_t at = h & (slots_.size() - 1);
    while (slots_[at].used && slots_[at].cell != cell) at = (at + 1) & (slots_.size() - 1);
    return at;
}

std::uint16_t& KnownCells::at(const DeepCellId& cell) {
    if (2 * (used_ + 1) > slots_.size()) reserve(std::max<std::size_t>(512, used_ + 1));
    Slot& slot = slots_[slot_of(cell)];
    if (!slot.used) {
        slot = {cell, kUnknown, true};
        ++used_;
    }
    return slot.contents;
}

void KnownCells::reserve(std::size_t more) {
    if (2 * (used_ + more) <= slots_.size()) return;
    std::vector<Slot> was(std::bit_ceil(2 * (used_ + more)));
    was.swap(slots_);
    used_ = 0;
    for (const Slot& slot : was) {
        if (slot.contents == kUnknown) continue;
        slots_[slot_of(slot.cell)] = slot;
        ++used_;
    }
}

void KnownCells::forget(const DeepCellId& cell) {
    if (used_ > 0) slots_[slot_of(cell)].contents = kUnknown;
}

void KnownCells::clear() {
    if (used_ == 0) return;
    used_ = 0;
    slots_.clear();
    slots_.shrink_to_fit();
}

Cells::Cells(const DeepBall& ball, CellFall::Read read, CellFall::Write write, const Matters& matters)
    : ball_(ball), locator_(ball), matters_(matters), read_(std::move(read)), write_(std::move(write)) {}

namespace {

/// To forget what is beside each of so many takes longer than to read again what
/// is needed of all.
constexpr std::size_t kManyEdits = 50'000;

}  // namespace

void Cells::write(std::span<const CellEdit> edits) {
    write_(edits);
    // Of more than all else that is known, that is let go.
    if (edits.size() > known_.size() / 2 || edits.size() > kManyEdits) known_.clear();
    // The rest is as it was: to read it all again would take far longer than all
    // else. Who writes may take a while to: they are as if they were already.
    for (const CellEdit& edit : edits) {
        if (known_.size() == 0) break;
        for (const DeepCellId& next : beside(edit.id)) known_.forget(next);
    }
    written_.reserve(edits.size());
    for (const CellEdit& edit : edits) written_.at(edit.id) = edit.contents;
    // Of those let go, now() finds what was written.
    if (known_.size() > 0) {
        for (const CellEdit& edit : edits) known_.at(edit.id) = edit.contents;
    }
    firm_.clear();
    on_write(edits);
}

void Cells::write(std::span<const CellEdit> edits, KnownCells as_written) {
    write_(edits);
    known_.clear();
    if (written_.size() > 0) written_before_.push_back(std::exchange(written_, {}));
    written_before_.push_back(std::move(as_written));
    firm_.clear();
    on_write(edits);
}

double Cells::weight_of(std::uint8_t contents) const { return matters_[contents].density; }

double Cells::share_of(std::uint8_t contents) const {
    if (is_light(contents)) return std::min(1.0, matters_[contents].density / kTwigs);
    return is_open(contents) ? 0.0 : 1.0;
}

double Cells::tonnes_of(const DeepCellId& cell, std::uint8_t contents) const {
    return weight_of(contents) * area_of(cell) * ball_.shell_thickness();
}

std::vector<DeepCellId> Cells::beside(const DeepCellId& cell) const {
    std::vector<DeepCellId> out;
    for (const ChunkCell& next : neighbour_cells(ball_, ball_.cell_of(cell))) out.push_back(ball_.first_cell(next));
    return out;
}

Cells::Column& Cells::column(const DeepCellId& cell) const {
    DeepCellId key = cell;
    key.shell = 0;
    const auto found = columns_.find(key);
    if (found != columns_.end()) return found->second;
    if (columns_.size() >= kMostColumns) columns_.clear();
    const SphericalQuad quad = ball_.quad(cell);
    const double area = 0.5 * cross(quad.at[2] - quad.at[0], quad.at[3] - quad.at[1]).length();
    return columns_.emplace(key, Column{quad, quad.middle(), area, {}}).first->second;
}

Vec3 Cells::middle_of(const DeepCellId& cell) const {
    return column(cell).middle * (0.5 * (ball_.boundary(cell.shell) + ball_.boundary(cell.shell + 1)));
}

double Cells::area_of(const DeepCellId& cell) const {
    const double r = ball_.boundary(cell.shell);
    return column(cell).area * r * r;
}

void Cells::forget_columns() { columns_.clear(); }

std::vector<DeepCellId> Cells::around(const DeepCellId& cell) const {
    // The same over and under it.
    if (const std::vector<DeepCellId>& known = column(cell).around; !known.empty()) {
        std::vector<DeepCellId> out = known;
        for (DeepCellId& id : out) id.shell = cell.shell;
        return out;
    }
    const std::array<Vec3, 4> its = quad(cell).at;
    const double same = 0.1 * (its[0] - its[1]).length();
    std::vector<DeepCellId> out{cell};
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (const DeepCellId& next : beside(out[i])) {
            if (next.shell != cell.shell || std::ranges::find(out, next) != out.end()) continue;
            const std::array<Vec3, 4> of = quad(next).at;
            const bool shares = std::ranges::any_of(its, [&](const Vec3& a) {
                return std::ranges::any_of(of, [&](const Vec3& b) { return (a - b).length() < same; });
            });
            if (shares) out.push_back(next);
        }
    }
    column(cell).around = out;
    return out;
}

std::uint8_t Cells::known(const DeepCellId& cell) const {
    std::uint16_t& contents = known_.at(cell);
    if (contents == KnownCells::kUnknown) contents = now(cell);
    return static_cast<std::uint8_t>(contents);
}

std::vector<Cells::Joined> Cells::joined(const DeepCellId& cell) const {
    std::vector<Joined> out;
    const std::uint8_t contents = known(cell);
    for (const DeepCellId& next : beside(cell)) {
        const std::uint8_t there = known(next);
        if (material_bond(contents, there) != Bond::None) out.push_back({next, there});
    }
    return out;
}

bool Cells::is_last(const DeepCellId& cell) const {
    return cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth ||
           known(cell) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
}

std::optional<DeepCellId> Cells::firm_at(const Vec3& place) const {
    const std::optional<DeepCellId> cell = locate(place);
    if (!cell) return std::nullopt;
    const auto [firm, first] = firm_.try_emplace(*cell, false);
    if (first) firm->second = is_firm(known(*cell));
    return firm->second ? cell : std::nullopt;
}

std::uint8_t Cells::now(const DeepCellId& cell) const {
    if (const std::uint16_t contents = written_.find(cell); contents != KnownCells::kUnknown) {
        return static_cast<std::uint8_t>(contents);
    }
    for (std::size_t i = written_before_.size(); i-- > 0;) {
        const std::uint16_t contents = written_before_[i].find(cell);
        if (contents != KnownCells::kUnknown) return static_cast<std::uint8_t>(contents);
    }
    return read_(cell);
}

bool Cells::firm_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = locate(place);
    return cell && is_firm(now(*cell));
}

bool Cells::wet_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = locate(place);
    return cell && now(*cell) == kWater;
}

std::vector<FallingPiece::Part> Cells::lie(std::span<const FallingPiece::Part> parts, bool over_leaves) {
    std::vector<FallingPiece::Part> out;
    std::vector<CellEdit> edits;
    for (const FallingPiece::Part& part : parts) {
        const std::uint8_t there = known(part.cell);
        const bool firm = is_firm(part.contents);
        if (is_firm(there) || (!firm && !over_leaves && !is_open(there))) continue;
        edits.push_back({part.cell, part.contents});
        out.push_back(part);
    }
    if (!edits.empty()) write(edits);
    return out;
}

std::vector<FallingPiece::Part> Cells::held_in(std::span<const DeepCellId> cells) const {
    std::vector<FallingPiece::Part> out;
    out.reserve(cells.size());
    for (const DeepCellId& cell : cells) out.push_back({cell, read_(cell)});
    return out;
}

}  // namespace sphorex::terrain::fall
