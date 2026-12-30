// The cells as those that fall find them: see cell_cells.hpp.
#include "cell_cells.hpp"

#include "sphorex/deep_mesh.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace sphorex::terrain::fall {

namespace {

/// How dense leaves and twigs themselves are, without the gaps between them.
constexpr double kTwigs = 0.5;

}  // namespace

Cells::Cells(const DeepBall& ball, CellFall::Read read, CellFall::Write write, const Matters& matters)
    : ball_(ball), matters_(matters), read_(std::move(read)), write_(std::move(write)) {}

void Cells::write(std::span<const CellEdit> edits) {
    write_(edits);
    // The rest is as it was: to read it all again would take far longer than all
    // else. Who writes may take a while to: they are as if they were already.
    for (const CellEdit& edit : edits) {
        for (const DeepCellId& next : beside(edit.id)) known_.erase(next);
    }
    for (const CellEdit& edit : edits) known_[edit.id] = written_[edit.id] = edit.contents;
    firm_.clear();
    on_write();
}

double Cells::weight_of(std::uint8_t contents) const { return matters_[contents].density; }

double Cells::share_of(std::uint8_t contents) const {
    if (is_light(contents)) return std::min(1.0, matters_[contents].density / kTwigs);
    return is_open(contents) ? 0.0 : 1.0;
}

double Cells::tonnes_of(const DeepCellId& cell, std::uint8_t contents) const {
    return weight_of(contents) * area_of(ball_, cell) * ball_.shell_thickness();
}

std::vector<DeepCellId> Cells::beside(const DeepCellId& cell) const {
    std::vector<DeepCellId> out;
    for (const ChunkCell& next : neighbour_cells(ball_, ball_.cell_of(cell))) out.push_back(ball_.first_cell(next));
    return out;
}

std::vector<DeepCellId> Cells::around(const DeepCellId& cell) const {
    const std::array<Vec3, 4> its = ball_.quad(cell).at;
    const double same = 0.1 * (its[0] - its[1]).length();
    std::vector<DeepCellId> out{cell};
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (const DeepCellId& next : beside(out[i])) {
            if (next.shell != cell.shell || std::ranges::find(out, next) != out.end()) continue;
            const std::array<Vec3, 4> of = ball_.quad(next).at;
            const bool shares = std::ranges::any_of(its, [&](const Vec3& a) {
                return std::ranges::any_of(of, [&](const Vec3& b) { return (a - b).length() < same; });
            });
            if (shares) out.push_back(next);
        }
    }
    return out;
}

std::uint8_t Cells::known(const DeepCellId& cell) const {
    const auto found = known_.find(cell);
    return found != known_.end() ? found->second : known_.emplace(cell, read_(cell)).first->second;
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
    const std::optional<DeepCellId> cell = ball_.locate(place);
    if (!cell) return std::nullopt;
    const auto [firm, first] = firm_.try_emplace(*cell, false);
    if (first) firm->second = is_firm(known(*cell));
    return firm->second ? cell : std::nullopt;
}

std::uint8_t Cells::now(const DeepCellId& cell) const {
    const auto found = written_.find(cell);
    return found != written_.end() ? found->second : read_(cell);
}

bool Cells::firm_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
    return cell && is_firm(now(*cell));
}

bool Cells::wet_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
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
