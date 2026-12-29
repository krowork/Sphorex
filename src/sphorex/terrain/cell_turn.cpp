// What a piece turned over is in the ball's cells: see cell_fall.hpp.
#include "sphorex/terrain/cell_fall.hpp"

#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/deep_material.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace sphorex::terrain {

namespace {

/// Where a cell is looked into: by each of its corners, low, half way up and
/// high, and in its middle. The weights of its corners, and the height in it.
struct Sample {
    std::array<double, 3> at;
    double height;
};
constexpr std::size_t kSamples = 10;
constexpr double kNear = 0.7, kFar = 0.15;
constexpr std::array<Sample, kSamples> kInto{{{{1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0}, 0.5},
                                              {{kNear, kFar, kFar}, 0.15},
                                              {{kFar, kNear, kFar}, 0.15},
                                              {{kFar, kFar, kNear}, 0.15},
                                              {{kNear, kFar, kFar}, 0.5},
                                              {{kFar, kNear, kFar}, 0.5},
                                              {{kFar, kFar, kNear}, 0.5},
                                              {{kNear, kFar, kFar}, 0.85},
                                              {{kFar, kNear, kFar}, 0.85},
                                              {{kFar, kFar, kNear}, 0.85}}};

/// Which of those each shape holds, by bit.
unsigned held_by(CellShape shape) {
    const CellHeights h = cell_heights(shape);
    unsigned out = 0;
    for (std::size_t i = 0; i < kSamples; ++i) {
        double bottom = 0.0, top = 0.0;
        for (std::size_t k = 0; k < 3; ++k) {
            bottom += kInto[i].at[k] * h.bottom[k];
            top += kInto[i].at[k] * h.top[k];
        }
        if (kInto[i].height >= bottom && kInto[i].height <= top) out |= 1u << i;
    }
    return out;
}

/// held_by() of each, worked out once.
const std::array<unsigned, kCellShapes>& all_held() {
    static const std::array<unsigned, kCellShapes> kHeld = [] {
        std::array<unsigned, kCellShapes> held{};
        for (std::size_t s = 0; s < held.size(); ++s) held[s] = held_by(static_cast<CellShape>(s));
        return held;
    }();
    return kHeld;
}

/// The shape that holds best what is filled of a cell, and nothing else;
/// none if it is better left empty.
std::optional<CellShape> best_shape(unsigned filled) {
    const std::array<unsigned, kCellShapes>& held = all_held();
    std::optional<CellShape> best;
    int wrong = std::popcount(filled);  // empty
    for (std::size_t s = 0; s < held.size(); ++s) {
        const int its = std::popcount(held[s] ^ filled);
        if (its < wrong || (its == wrong && !best)) {
            wrong = its;
            best = static_cast<CellShape>(s);
        }
    }
    return filled == 0 ? std::nullopt : best;
}

/// The points looked into, of a cell.
std::array<Vec3, kSamples> points_of(const DeepBall& ball, const DeepCellId& cell) {
    const SphericalTri t = ball.triangle(cell);
    const double low = ball.boundary(cell.shell), high = ball.boundary(cell.shell + 1);
    std::array<Vec3, kSamples> out;
    for (std::size_t i = 0; i < kSamples; ++i) {
        const Sample& s = kInto[i];
        out[i] = (t.a * s.at[0] + t.b * s.at[1] + t.c * s.at[2]).normalized() * (low + (high - low) * s.height);
    }
    return out;
}

constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
bool is_light(std::uint8_t contents) { return is_foliage(static_cast<DeepMaterial>(contents)); }

using Fill = std::map<DeepCellId, CellFill>;

/// Joins its firm cells if they came apart, as a trunk as thin as a cell does,
/// and slopes that meet in a line: with whole cells, the fewest, along those
/// that something firm goes through (`into`).
void hold_together(const DeepBall& ball, Fill& cells, const std::map<DeepCellId, bool>& into) {
    const auto firm = [&](const DeepCellId& cell) {
        const auto found = cells.find(cell);
        return found != cells.end() && !is_light(found->second.contents) ? &found->second : nullptr;
    };
    std::map<DeepCellId, std::array<DeepCellId, 5>> beside;
    const auto around = [&](const DeepCellId& cell) {
        const auto [found, first] = beside.try_emplace(cell);
        if (first) {
            found->second.fill(cell);
            std::size_t i = 0;
            for (const ChunkCell& next : neighbour_cells(ball, ball.cell_of(cell))) {
                found->second[i++] = ball.first_cell(next);
            }
        }
        return found->second;
    };
    std::vector<DeepCellId> all;
    for (const auto& [cell, fill] : cells) {
        if (!is_light(fill.contents)) all.push_back(cell);
    }
    if (all.empty()) return;
    std::unordered_set<DeepCellId> whole;  // joined to the first
    std::vector<DeepCellId> next{all.front()};
    whole.insert(all.front());
    const auto spread = [&] {
        while (!next.empty()) {
            const DeepCellId cell = next.back();
            next.pop_back();
            for (const DeepCellId& to : around(cell)) {
                const CellFill* there = firm(to);
                if (!there || whole.contains(to) || cell_bond(ball, cell, cells.at(cell), to, *there) == Bond::None) {
                    continue;
                }
                whole.insert(to);
                next.push_back(to);
            }
        }
    };
    spread();
    while (whole.size() < static_cast<std::size_t>(std::ranges::count_if(
                              cells, [](const auto& c) { return !is_light(c.second.contents); }))) {
        // The shortest way out of it to any other.
        std::map<DeepCellId, DeepCellId> from;
        std::vector<DeepCellId> edge(whole.begin(), whole.end());
        std::ranges::sort(edge);
        std::optional<DeepCellId> reached;
        while (!edge.empty() && !reached) {
            std::vector<DeepCellId> further;
            for (const DeepCellId& cell : edge) {
                for (const DeepCellId& to : around(cell)) {
                    if (reached || whole.contains(to) || from.contains(to)) continue;
                    const auto may = into.find(to);
                    if (may == into.end() || !may->second) continue;
                    from.emplace(to, cell);
                    further.push_back(to);
                    if (firm(to)) reached = to;
                }
            }
            edge = std::move(further);
        }
        if (!reached) return;
        const std::uint8_t contents = cells.at(*reached).contents;
        for (DeepCellId cell = *reached;; cell = from.at(cell)) {
            const CellFill* there = firm(cell);
            cells[cell] = {there ? there->contents : contents, CellShape::Normal};
            if (whole.contains(cell)) break;
            whole.insert(cell);
            next.push_back(cell);
        }
        spread();
    }
}

}  // namespace

Vec3 Turn::turned(const Vec3& point, double by) const {
    const Vec3 from = point - pivot;
    const double c = std::cos(by), s = std::sin(by);
    return pivot + from * c + cross(axis, from) * s + axis * (dot(axis, from) * (1.0 - c));
}

std::vector<FallingPiece::Part> turned_cells(const DeepBall& ball, const FallingPiece& piece, const Turn& turn) {
    // Where it was, turned: the cells it may be in, and whether firm ones are.
    std::unordered_map<DeepCellId, CellFill> was;
    std::map<DeepCellId, bool> into;
    std::vector<std::array<std::optional<DeepCellId>, kSamples>> goes(piece.parts.size());
    detail::in_parallel(goes.size(), [&](const detail::Part& share) {
        for (std::size_t p = share.first(); p < share.last(); ++p) {
            const DeepCellId& part = piece.parts[p].cell;
            if (part.shell < piece.room) continue;
            const std::array<Vec3, kSamples> points = points_of(ball, FallingPiece::down(part, piece.room));
            for (std::size_t i = 0; i < kSamples; ++i) goes[p][i] = ball.locate(turn.turned(points[i], turn.angle));
        }
    });
    for (std::size_t p = 0; p < goes.size(); ++p) {
        const FallingPiece::Part& part = piece.parts[p];
        if (part.cell.shell < piece.room) continue;
        was.emplace(FallingPiece::down(part.cell, piece.room), part.fill());
        const bool firm = !is_light(firmest(part.fill()));
        for (const std::optional<DeepCellId>& to : goes[p]) {
            if (to) into[*to] = into[*to] || firm;
        }
    }
    // What each of those has in it: turned back.
    const auto held_at = [&](const Vec3& point) -> std::optional<std::uint8_t> {
        const Vec3 back = turn.turned(point, -turn.angle);
        const std::optional<DeepCellId> cell = ball.locate(back);
        const auto found = cell ? was.find(*cell) : was.end();
        if (found == was.end()) return std::nullopt;
        const CellFill& fill = found->second;
        if (fill.shape != CellShape::Normal && !within_shape(ball, *cell, fill.shape, back)) {
            return fill.own_rest() && fill.rest != kAir ? std::optional(fill.rest) : std::nullopt;
        }
        return fill.contents;
    };
    const auto filled_with = [&](const DeepCellId& cell, bool firm) -> std::optional<CellFill> {
        const std::array<Vec3, kSamples> points = points_of(ball, cell);
        const std::optional<std::uint8_t> middle = held_at(points[0]);
        std::optional<std::uint8_t> holds;  // the firm that it has most in the middle
        unsigned filled = 0, leafy = 0;
        std::uint8_t leaves = kAir;
        for (std::size_t i = 0; firm && i < kSamples; ++i) {
            const std::optional<std::uint8_t> there = i == 0 ? middle : held_at(points[i]);
            if (!there) continue;
            if (is_light(*there)) {
                leafy |= 1u << i;
                leaves = *there;
                continue;
            }
            filled |= 1u << i;
            if (!holds) holds = there;
        }
        if (const std::optional<CellShape> shape = best_shape(filled); holds && shape) {
            CellFill fill{*holds, *shape};
            const unsigned left = ~held_by(*shape) & ((1u << kSamples) - 1);
            if (left != 0 && 2 * std::popcount(leafy & left) >= std::popcount(left)) fill.rest = leaves;
            return fill;
        }
        return middle && is_light(*middle) ? std::optional(CellFill{*middle, CellShape::Normal}) : std::nullopt;
    };
    const std::vector<std::pair<DeepCellId, bool>> cells(into.begin(), into.end());
    std::vector<std::optional<CellFill>> fills(cells.size());
    detail::in_parallel(cells.size(), [&](const detail::Part& share) {
        for (std::size_t i = share.first(); i < share.last(); ++i) fills[i] = filled_with(cells[i].first, cells[i].second);
    });
    Fill out;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (fills[i]) out.emplace(cells[i].first, *fills[i]);
    }
    hold_together(ball, out, into);
    std::vector<FallingPiece::Part> parts;
    parts.reserve(out.size());
    for (const auto& [cell, fill] : out) parts.push_back({cell, fill.contents, fill.shape, fill.rest});
    return parts;
}

bool fills_rest(CellShape shape, CellShape of) {
    const std::optional<CellShape> left = rest(dry_shape(of));
    if (!left) return false;
    const unsigned its = held_by(*left);
    return 2 * std::popcount(held_by(dry_shape(shape)) & its) >= std::popcount(its);
}

}  // namespace sphorex::terrain
