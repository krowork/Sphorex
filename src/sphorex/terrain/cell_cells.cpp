// The cells as those that fall find them: see cell_cells.hpp.
#include "cell_cells.hpp"


#include <algorithm>
#include <array>
#include <utility>

namespace sphorex::terrain::fall {

namespace {

/// How dense leaves and twigs themselves are, without the gaps between them.
constexpr double kTwigs = 0.5;
/// So many columns are kept at most.
constexpr std::size_t kMostColumns = std::size_t{1} << 18;

}  // namespace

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
        for (const DeepCellId& next : beside(edit.id)) known_.erase(next);
    }
    for (const CellEdit& edit : edits) written_.set(edit.id, edit.contents);
    // Of those let go, now() finds what was written.
    if (known_.size() > 0) {
        for (const CellEdit& edit : edits) known_.set(edit.id, edit.contents);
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

Cells::Column& Cells::column(const DeepCellId& cell) const {
    const int bits = 2 * std::min(kQuarterings, quad_bits(cell.depth) / 2);
    DeepCellId key = cell;
    key.shell = 0;
    key.path >>= bits;
    const std::size_t at = cell.path & ((std::uint64_t{1} << bits) - 1);
    if (last_columns_ != nullptr && last_quad_ == key) return (*last_columns_)[at];
    auto found = columns_.find(key);
    if (found == columns_.end()) {
        if (columns_.size() >= kMostColumns >> bits) columns_.clear();
        // The same quarters as from the top, to the bit.
        std::vector<SphericalQuad> quads{path_quad(key.base, cell.depth - bits, key.path)};
        for (int done = 0; done < bits; done += 2) {
            std::vector<SphericalQuad> finer;
            finer.reserve(4 * quads.size());
            for (const SphericalQuad& quad : quads) {
                for (const SphericalQuad& quarter : quad.quarters()) finer.push_back(quarter);
            }
            quads = std::move(finer);
        }
        Columns columns;
        columns.reserve(quads.size());
        for (const SphericalQuad& quad : quads) {
            const double area = 0.5 * cross(quad.at[2] - quad.at[0], quad.at[3] - quad.at[1]).length();
            columns.push_back({quad, quad.middle(), area, {}});
        }
        found = columns_.emplace(key, std::move(columns)).first;
    }
    last_quad_ = key;
    last_columns_ = &found->second;
    return found->second[at];
}

Vec3 Cells::middle_of(const DeepCellId& cell) const {
    return column(cell).middle * (0.5 * (ball_.boundary(cell.shell) + ball_.boundary(cell.shell + 1)));
}

double Cells::area_of(const DeepCellId& cell) const {
    const double r = ball_.boundary(cell.shell);
    return column(cell).area * r * r;
}

void Cells::forget_columns() {
    columns_.clear();
    last_columns_ = nullptr;
}

std::vector<DeepCellId> Cells::around(const DeepCellId& cell) const {
    if (const auto within = cells_around_within(cell)) return {within->begin(), within->end()};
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
    if (const std::uint8_t* contents = known_.find(cell)) return *contents;
    const std::uint8_t contents = now(cell);
    known_.set(cell, contents);
    return contents;
}

BySide<Cells::Joined> Cells::joined(const DeepCellId& cell) const {
    BySide<Joined> out;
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
    if (first) *firm = is_firm(known(*cell));
    return *firm ? cell : std::nullopt;
}

std::uint8_t Cells::now(const DeepCellId& cell) const {
    if (const std::uint8_t* contents = written_.find(cell)) return *contents;
    for (std::size_t i = written_before_.size(); i-- > 0;) {
        if (const std::uint8_t* contents = written_before_[i].find(cell)) return *contents;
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
