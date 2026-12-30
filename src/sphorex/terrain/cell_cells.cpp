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
    for (const CellEdit& edit : edits) known_[edit.id] = {edit.contents, edit.shape, edit.rest};
    for (const CellEdit& edit : edits) written_[edit.id] = known_[edit.id];
    firm_.clear();
    on_write();
}

double Cells::weight_of(const CellFill& fill) const {
    const double share = volume_share(fill.shape);
    return matters_[fill.contents].density * share +
           (fill.own_rest() ? matters_[fill.rest].density * (1.0 - share) : 0.0);
}

double Cells::share_of(const CellFill& fill) const {
    const auto full = [&](std::uint8_t contents) {
        return is_light(contents) ? std::min(1.0, matters_[contents].density / kTwigs) : is_open(contents) ? 0.0 : 1.0;
    };
    const double share = volume_share(fill.shape);
    return full(fill.contents) * share + (fill.own_rest() ? full(fill.rest) * (1.0 - share) : 0.0);
}

double Cells::tonnes_of(const DeepCellId& cell, const CellFill& fill) const {
    return weight_of(fill) * area_of(ball_, cell) * ball_.shell_thickness();
}

std::vector<DeepCellId> Cells::beside(const DeepCellId& cell) const {
    std::vector<DeepCellId> out;
    for (const ChunkCell& next : neighbour_cells(ball_, ball_.cell_of(cell))) out.push_back(ball_.first_cell(next));
    return out;
}

std::vector<DeepCellId> Cells::around(const DeepCellId& cell) const {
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

const CellFill& Cells::known(const DeepCellId& cell) const {
    const auto found = known_.find(cell);
    return found != known_.end() ? found->second : known_.emplace(cell, read_(cell)).first->second;
}

std::vector<Cells::Joined> Cells::joined(const DeepCellId& cell) const {
    std::vector<Joined> out;
    const CellFill& fill = known(cell);
    for (const DeepCellId& next : beside(cell)) {
        const CellFill& there = known(next);
        if (cell_bond(ball_, cell, fill, next, there) != Bond::None) out.push_back({next, firmest(there)});
    }
    return out;
}

bool Cells::is_last(const DeepCellId& cell) const {
    return cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth ||
           firmest(known(cell)) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
}

template <typename Look>
bool Cells::open_rest(const DeepCellId& cell, const Look& read) const {
    const CellFill fill = read(cell);
    if (fill.shape == CellShape::Normal) return false;
    if (fill.own_rest()) return is_open(fill.rest);
    const std::optional<DeepCellId> next = beside_rest(cell, fill.shape);
    if (!next) return false;
    const CellFill other = read(*next);
    return is_open(is_top_shape(fill.shape) ? other.at_bottom() : other.at_top());
}

bool Cells::open_rest(const DeepCellId& cell) const {
    return open_rest(cell, [&](const DeepCellId& id) { return known(id); });
}

template <typename Look>
bool Cells::firm_in(const DeepCellId& cell, const Vec3& place, const Look& read) const {
    const CellFill fill = read(cell);
    return is_firm(firmest(fill)) && (!open_rest(cell, read) || within_shape(ball_, cell, fill.shape, place));
}

std::optional<DeepCellId> Cells::firm_at(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
    if (!cell) return std::nullopt;
    const auto [firm, first] = firm_.try_emplace(*cell, false);
    if (first) firm->second = is_firm(firmest(known(*cell)));
    if (!firm->second) return std::nullopt;
    return firm_in(*cell, place, [&](const DeepCellId& id) { return known(id); }) ? cell : std::nullopt;
}

CellFill Cells::now(const DeepCellId& cell) const {
    const auto found = written_.find(cell);
    return found != written_.end() ? found->second : read_(cell);
}

bool Cells::firm_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
    return cell && firm_in(*cell, place, [&](const DeepCellId& id) { return now(id); });
}

bool Cells::wet_now(const Vec3& place) const {
    const std::optional<DeepCellId> cell = ball_.locate(place);
    return cell && now(*cell).contents == kWater;
}

std::optional<DeepCellId> Cells::beside_rest(const DeepCellId& cell, CellShape shape) const {
    if (shape == CellShape::Normal) return std::nullopt;
    const bool top = is_top_shape(shape);
    if (top ? cell.shell + 1 >= ball_.num_shells() : cell.shell == 0) return std::nullopt;
    DeepCellId next = cell;
    next.shell = top ? cell.shell + 1 : cell.shell - 1;
    return ball_.shell_depth(next.shell) == next.depth ? std::optional(next) : std::nullopt;
}

std::vector<FallingPiece::Part> Cells::lie(std::span<const FallingPiece::Part> parts, bool over_leaves) {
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

void Cells::keep_rests_open(std::vector<CellEdit>& edits) const {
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

std::vector<FallingPiece::Part> Cells::held_in(std::span<const DeepCellId> cells) const {
    std::vector<FallingPiece::Part> out;
    out.reserve(cells.size());
    for (const DeepCellId& cell : cells) {
        const CellFill fill = read_(cell);
        out.push_back({cell, fill.contents, dry_shape(fill.shape), fill.rest});
    }
    return out;
}

}  // namespace sphorex::terrain::fall
