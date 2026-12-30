// What a piece turned over is in the ball's cells: see cell_fall.hpp.
#include "sphorex/terrain/cell_fall.hpp"

#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/cell_bond.hpp"
#include "sphorex/terrain/deep_material.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::terrain {

namespace {

/// A place in a cell: the weights of its corners, and the height in it.
struct Sample {
    std::array<double, 3> at;
    double height;
};
/// Where a cell is looked into first: in its middle, and by each of its
/// corners, low, half way up and high. If it has something in some of them and
/// not in others, it is looked into finely.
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

/// Finely: evenly all over it, so many rows of places across and so many up.
constexpr std::size_t kRows = 5, kLayers = 7;
constexpr std::size_t kFine = kRows * (kRows + 1) / 2 * kLayers;
using Filled = std::bitset<kFine>;
constexpr std::array<Sample, kFine> kFinely = [] {
    std::array<Sample, kFine> out{};
    std::size_t n = 0;
    for (std::size_t i = 0; i < kRows; ++i) {
        for (std::size_t j = 0; i + j < kRows; ++j) {
            const double a = (static_cast<double>(i) + 1.0 / 3.0) / static_cast<double>(kRows);
            const double b = (static_cast<double>(j) + 1.0 / 3.0) / static_cast<double>(kRows);
            for (std::size_t up = 0; up < kLayers; ++up) {
                out[n++] = {{a, b, 1.0 - a - b}, (static_cast<double>(up) + 0.5) / static_cast<double>(kLayers)};
            }
        }
    }
    return out;
}();

/// Which of those each shape holds, worked out once.
const std::array<Filled, kCellShapes>& all_held() {
    static const std::array<Filled, kCellShapes> kHeld = [] {
        std::array<Filled, kCellShapes> held{};
        for (std::size_t s = 0; s < held.size(); ++s) {
            const CellHeights h = cell_heights(static_cast<CellShape>(s));
            for (std::size_t i = 0; i < kFine; ++i) {
                double bottom = 0.0, top = 0.0;
                for (std::size_t k = 0; k < 3; ++k) {
                    bottom += kFinely[i].at[k] * h.bottom[k];
                    top += kFinely[i].at[k] * h.top[k];
                }
                held[s][i] = kFinely[i].height >= bottom && kFinely[i].height <= top;
            }
        }
        return held;
    }();
    return kHeld;
}
const Filled& held_by(CellShape shape) { return all_held()[static_cast<std::size_t>(shape)]; }

/// What a cell may be: each of the shapes, or empty.
constexpr std::size_t kEmpty = kCellShapes, kChoices = kCellShapes + 1;

/// A cell with something firm in part of it.
struct Edge {
    DeepCellId cell;
    std::uint8_t holds;                  ///< the firm that it has
    Filled leafy;                        ///< where it has leaves
    std::uint8_t leaves;
    std::array<double, kChoices> wrong;  ///< how much of it each choice has wrong
    std::size_t choice = kEmpty;
};

/// How much of a cell is wrong with each choice, for what is filled of it.
std::array<double, kChoices> wrong_with(const Filled& filled) {
    std::array<double, kChoices> out{};
    for (std::size_t s = 0; s < kCellShapes; ++s) out[s] = static_cast<double>((all_held()[s] ^ filled).count()) / kFine;
    out[kEmpty] = static_cast<double>(filled.count()) / kFine;
    return out;
}

/// From where to where a choice is filled over a corner, in cells.
std::pair<double, double> over_corner(std::size_t choice, std::size_t corner) {
    if (choice == kEmpty) return {0.0, 0.0};
    const CellHeights h = cell_heights(static_cast<CellShape>(choice));
    return {h.bottom[corner], h.top[corner]};
}

/// How much is seen, in cells' sides, of the side between two cells: what is
/// filled of it on one of its sides and not on the other. By each corner of it,
/// what the one and the other are filled from and to.
double seen_between(const std::array<std::pair<double, double>, 2>& one, const std::array<std::pair<double, double>, 2>& other) {
    constexpr int kParts = 4;
    double seen = 0.0;
    for (int i = 0; i < kParts; ++i) {
        const double u = (i + 0.5) / kParts;
        const auto from_to = [&](const std::array<std::pair<double, double>, 2>& of) {
            return std::pair{of[0].first * (1.0 - u) + of[1].first * u, of[0].second * (1.0 - u) + of[1].second * u};
        };
        const auto [low, high] = from_to(one);
        const auto [its_low, its_high] = from_to(other);
        const double both = std::max(0.0, std::min(high, its_high) - std::max(low, its_low));
        seen += (high - low) + (its_high - its_low) - 2.0 * both;
    }
    return seen / kParts;
}

/// Has the cells at the edge of the piece take what fits them best together: a
/// side of a cell that is seen counts as this much of a cell wrong. By itself,
/// a cell that has a little of the piece in it sticks out as a spike.
constexpr double kSeen = 0.12;
constexpr int kRounds = 4;
void fit_together(const DeepBall& ball, std::vector<Edge>& edges, const std::unordered_set<DeepCellId>& whole) {
    std::unordered_map<DeepCellId, std::size_t> at;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        at.emplace(edges[i].cell, i);
        edges[i].choice = static_cast<std::size_t>(std::ranges::min_element(edges[i].wrong) - edges[i].wrong.begin());
    }
    // A cell beside: which of the edges it is, or whether it is whole; its
    // corners at the two of the side between them, or none, over or under.
    struct Beside {
        std::size_t edge;
        std::size_t choice;  ///< if it is none of them
        int up;              ///< 1 over it, -1 under it, 0 at its side
        std::array<std::size_t, 2> here{}, there{};
    };
    std::vector<std::array<Beside, 5>> beside(edges.size());
    detail::in_parallel(edges.size(), [&](const detail::Part& share) {
        for (std::size_t i = share.first(); i < share.last(); ++i) {
            const DeepCellId& cell = edges[i].cell;
            const SphericalTri t = ball.triangle(cell);
            const std::array<Vec3, 3> corners{t.a, t.b, t.c};
            std::size_t n = 0;
            beside[i].fill({edges.size(), kEmpty, 2, {}, {}});
            for (const ChunkCell& next : neighbour_cells(ball, ball.cell_of(cell))) {
                const DeepCellId id = ball.first_cell(next);
                Beside& b = beside[i][n++];
                const auto found = at.find(id);
                b.edge = found != at.end() ? found->second : edges.size();
                b.choice = whole.contains(id) ? 0 : kEmpty;
                b.up = id.shell > cell.shell ? 1 : id.shell < cell.shell ? -1 : 0;
                if (b.up != 0) continue;
                const SphericalTri its = ball.triangle(id);
                const std::array<Vec3, 3> ends{its.a, its.b, its.c};
                // The two it shares: those with one of the other's upon them.
                std::array<std::pair<double, std::array<std::size_t, 2>>, 3> near;
                for (std::size_t k = 0; k < 3; ++k) {
                    near[k] = {1e9, {k, 0}};
                    for (std::size_t m = 0; m < 3; ++m) {
                        const double away = (corners[k] - ends[m]).length_squared();
                        if (away < near[k].first) near[k] = {away, {k, m}};
                    }
                }
                std::ranges::sort(near);
                for (std::size_t k = 0; k < 2; ++k) {
                    b.here[k] = near[k].second[0];
                    b.there[k] = near[k].second[1];
                }
            }
        }
    });
    const auto whole_over = [](std::size_t choice, bool top) {
        // Only a face all across is one with that of the cell there.
        for (std::size_t k = 0; k < 3; ++k) {
            const auto [low, high] = over_corner(choice, k);
            if (low == high || (top ? high < 1.0 : low > 0.0)) return 0.0;
        }
        return 1.0;
    };
    for (int round = 0; round < kRounds; ++round) {
        bool changed = false;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            std::size_t best = edges[i].choice;
            double least = std::numeric_limits<double>::infinity();
            for (std::size_t c = 0; c < kChoices; ++c) {
                double all = edges[i].wrong[c];
                if (all >= least) continue;
                for (const Beside& b : beside[i]) {
                    if (b.up == 2) continue;
                    const std::size_t its = b.edge < edges.size() ? edges[b.edge].choice : b.choice;
                    if (b.up != 0) {
                        all += kSeen * std::abs(whole_over(c, b.up > 0) - whole_over(its, b.up < 0));
                        continue;
                    }
                    all += kSeen * seen_between({over_corner(c, b.here[0]), over_corner(c, b.here[1])},
                                                {over_corner(its, b.there[0]), over_corner(its, b.there[1])});
                }
                if (all < least - 1e-12) {
                    least = all;
                    best = c;
                }
            }
            changed = changed || best != edges[i].choice;
            edges[i].choice = best;
        }
        if (!changed) break;
    }
}

/// Places of a cell.
template <std::size_t N>
std::array<Vec3, N> points_of(const DeepBall& ball, const DeepCellId& cell, const std::array<Sample, N>& places) {
    const SphericalTri t = ball.triangle(cell);
    const double low = ball.boundary(cell.shell), high = ball.boundary(cell.shell + 1);
    std::array<Vec3, N> out;
    for (std::size_t i = 0; i < N; ++i) {
        const Sample& s = places[i];
        out[i] = (t.a * s.at[0] + t.b * s.at[1] + t.c * s.at[2]).normalized() * (low + (high - low) * s.height);
    }
    return out;
}

/// The cells last found, to look for a place near the others in first: it takes
/// far less than to locate it from the top of the ball.
class Finder {
public:
    using Was = std::unordered_map<DeepCellId, CellFill>;
    struct Found {
        DeepCellId cell;
        const CellFill* fill;  ///< null: the piece was not there
    };
    Finder(const DeepBall& ball, const Was& was) : ball_(ball), was_(was) {}

    [[nodiscard]] Found at(const Vec3& point) {
        const double radius = point.length();
        const auto holds = [&](const Near& n) {
            return radius >= n.low && radius < n.high &&
                   std::ranges::all_of(n.sides, [&](const Vec3& side) { return dot(side, point) >= 0.0; });
        };
        // The last first: most are in it.
        for (std::size_t i = 0; i < near_.size(); ++i) {
            const std::size_t k = (last_ + near_.size() - i) % near_.size();
            if (!holds(near_[k])) continue;
            last_ = k;
            return near_[k].found;
        }
        const std::optional<DeepCellId> cell = ball_.locate(point);
        if (!cell) return {{}, nullptr};
        const auto its = was_.find(*cell);
        const SphericalTri t = ball_.triangle(*cell);
        const double turns = dot(cross(t.a, t.b), t.c) < 0.0 ? -1.0 : 1.0;
        const Near n{{*cell, its == was_.end() ? nullptr : &its->second},
                     {cross(t.a, t.b) * turns, cross(t.b, t.c) * turns, cross(t.c, t.a) * turns},
                     ball_.boundary(cell->shell),
                     ball_.boundary(cell->shell + 1)};
        if (near_.size() < kKept) {
            last_ = near_.size();
            near_.push_back(n);
        } else {
            last_ = (last_ + 1) % kKept;
            near_[last_] = n;
        }
        return n.found;
    }

private:
    struct Near {
        Found found;
        std::array<Vec3, 3> sides;  ///< they face into it
        double low, high;
    };
    static constexpr std::size_t kKept = 12;
    const DeepBall& ball_;
    const Was& was_;
    std::vector<Near> near_;
    std::size_t last_ = 0;
};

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
    Finder::Was was;
    std::map<DeepCellId, bool> into;
    std::vector<std::array<std::optional<DeepCellId>, kSamples>> goes(piece.parts.size());
    detail::in_parallel(goes.size(), [&](const detail::Part& share) {
        for (std::size_t p = share.first(); p < share.last(); ++p) {
            const DeepCellId& part = piece.parts[p].cell;
            if (part.shell < piece.room) continue;
            const std::array<Vec3, kSamples> points = points_of(ball, FallingPiece::down(part, piece.room), kInto);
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
    const auto held_at = [&](const Vec3& point, Finder& finder) -> std::optional<std::uint8_t> {
        const Vec3 back = turn.turned(point, -turn.angle);
        const auto [cell, fill] = finder.at(back);
        if (!fill) return std::nullopt;
        if (fill->shape != CellShape::Normal && !within_shape(ball, cell, fill->shape, back)) {
            return fill->own_rest() && fill->rest != kAir ? std::optional(fill->rest) : std::nullopt;
        }
        return fill->contents;
    };
    // Whole, or at the edge of it, or only of leaves.
    struct Looked {
        std::optional<CellFill> fill;
        std::optional<Edge> edge;
    };
    const auto look_into = [&](const DeepCellId& cell, bool firm, Finder& finder) -> Looked {
        const std::array<Vec3, kSamples> points = points_of(ball, cell, kInto);
        const std::optional<std::uint8_t> middle = held_at(points[0], finder);
        std::optional<std::uint8_t> holds;  // the firm that it has, in the middle if there
        std::size_t hard = 0;
        for (std::size_t i = 0; firm && i < kSamples; ++i) {
            const std::optional<std::uint8_t> there = i == 0 ? middle : held_at(points[i], finder);
            if (!there || is_light(*there)) continue;
            ++hard;
            if (!holds) holds = there;
        }
        Looked out;
        if (middle && is_light(*middle)) out.fill = {*middle, CellShape::Normal};
        if (hard == kSamples) out.fill = {*holds, CellShape::Normal};
        if (hard == 0 || hard == kSamples) return out;
        Filled filled;
        Edge edge{cell, *holds, {}, kAir, {}};
        const std::array<Vec3, kFine> finely = points_of(ball, cell, kFinely);
        for (std::size_t i = 0; i < kFine; ++i) {
            const std::optional<std::uint8_t> there = held_at(finely[i], finder);
            if (!there) continue;
            (is_light(*there) ? edge.leafy : filled).set(i);
            if (is_light(*there)) edge.leaves = *there;
        }
        edge.wrong = wrong_with(filled);
        out.edge = edge;
        return out;
    };
    const std::vector<std::pair<DeepCellId, bool>> cells(into.begin(), into.end());
    std::vector<Looked> looked(cells.size());
    detail::in_parallel(cells.size(), [&](const detail::Part& share) {
        Finder finder(ball, was);
        for (std::size_t i = share.first(); i < share.last(); ++i) {
            looked[i] = look_into(cells[i].first, cells[i].second, finder);
        }
    });
    Fill out;
    std::vector<Edge> edges;
    std::unordered_set<DeepCellId> whole;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (looked[i].fill) out.emplace(cells[i].first, *looked[i].fill);
        if (looked[i].edge) {
            edges.push_back(*looked[i].edge);
        } else if (looked[i].fill && !is_light(looked[i].fill->contents)) {
            whole.insert(cells[i].first);
        }
    }
    fit_together(ball, edges, whole);
    for (const Edge& edge : edges) {
        if (edge.choice == kEmpty) continue;
        CellFill fill{edge.holds, static_cast<CellShape>(edge.choice)};
        const Filled left = ~all_held()[edge.choice];
        if (left.any() && 2 * (edge.leafy & left).count() >= left.count()) fill.rest = edge.leaves;
        out[edge.cell] = fill;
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
    const Filled& its = held_by(*left);
    return 2 * (held_by(dry_shape(shape)) & its).count() >= its.count();
}

}  // namespace sphorex::terrain
