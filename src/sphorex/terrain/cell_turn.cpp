// What a piece turned over is in the ball's cells: see cell_fall.hpp.
#include "sphorex/terrain/cell_fall.hpp"

#include "sphorex/deep_mesh.hpp"
#include "sphorex/terrain/deep_material.hpp"
#include "../parallel.hpp"
#include "cell_locator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::terrain {

namespace {

/// A place in a cell: how far along its two sides, and the height in it.
struct Sample {
    double x, y, height;
};
/// Where a cell is looked into first: in its middle, and by each of its
/// corners, low, half way up and high. If it has something in some of them and
/// not in others, it is looked into finely.
constexpr std::size_t kSamples = 13;
constexpr std::array<Sample, kSamples> kInto = [] {
    constexpr double kBy = 0.15;
    std::array<Sample, kSamples> out{};
    std::size_t n = 0;
    out[n++] = {0.5, 0.5, 0.5};
    for (const double height : {kBy, 0.5, 1.0 - kBy}) {
        for (const double x : {kBy, 1.0 - kBy}) {
            for (const double y : {kBy, 1.0 - kBy}) out[n++] = {x, y, height};
        }
    }
    return out;
}();

/// Finely: evenly all over it, so many places each way.
constexpr std::size_t kRows = 5;
constexpr std::size_t kFine = kRows * kRows * kRows;
constexpr std::array<Sample, kFine> kFinely = [] {
    std::array<Sample, kFine> out{};
    const auto at = [](std::size_t i) { return (static_cast<double>(i) + 0.5) / static_cast<double>(kRows); };
    for (std::size_t i = 0; i < kFine; ++i) out[i] = {at(i / kRows / kRows), at(i / kRows % kRows), at(i % kRows)};
    return out;
}();

/// A cell with something firm in part of it.
struct Edge {
    DeepCellId cell;
    std::uint8_t holds;  ///< the firm that it has
    double share;        ///< of it that is filled
    bool whole = false;  ///< taken as whole, or left empty
};

/// Has the cells at the edge of the piece be whole or empty as fits them best
/// together: a side of a cell that is seen counts as this much of a cell
/// wrong. By itself, a cell that has a little of the piece in it sticks out as
/// a spike. As many are whole as the piece fills: the fewest sides seen would
/// wear its corners away, and a trunk as thin as a cell altogether.
constexpr double kSeen = 0.12;
constexpr int kRounds = 4;
/// To have as many: how much of a cell may be put to being whole, or to being
/// empty, and how often half as much is tried.
constexpr double kMostLean = 1.5;
constexpr int kLeans = 10;
void fit_together(const DeepBall& ball, std::vector<Edge>& edges, const std::unordered_set<DeepCellId>& whole) {
    std::unordered_map<DeepCellId, std::size_t> at;
    double filled_all = 0.0;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        at.emplace(edges[i].cell, i);
        filled_all += edges[i].share;
    }
    // Those beside each: which of the edges, or how many are whole.
    struct Beside {
        std::vector<std::size_t> edges;
        int whole = 0, all = 0;
    };
    std::vector<Beside> beside(edges.size());
    detail::in_parallel(edges.size(), [&](const detail::Part& share) {
        for (std::size_t i = share.first(); i < share.last(); ++i) {
            for (const ChunkCell& next : neighbour_cells(ball, ball.cell_of(edges[i].cell))) {
                const DeepCellId id = ball.first_cell(next);
                ++beside[i].all;
                if (const auto found = at.find(id); found != at.end()) {
                    beside[i].edges.push_back(found->second);
                } else if (whole.contains(id)) {
                    ++beside[i].whole;
                }
            }
        }
    });
    // Fitted together, each leaning to being whole by so much: how many are.
    const auto fit = [&](double lean) {
        for (Edge& edge : edges) edge.whole = edge.share + 0.5 * lean > 0.5;
        for (int round = 0; round < kRounds; ++round) {
            bool changed = false;
            for (std::size_t i = 0; i < edges.size(); ++i) {
                const auto its = std::ranges::count_if(beside[i].edges, [&](std::size_t k) { return edges[k].whole; });
                const auto filled = static_cast<double>(beside[i].whole + its);
                const double as_whole = (1.0 - edges[i].share) + kSeen * (beside[i].all - filled) - lean;
                const double as_empty = edges[i].share + kSeen * filled;
                const bool best = as_whole < as_empty;
                changed = changed || best != edges[i].whole;
                edges[i].whole = best;
            }
            if (!changed) break;
        }
        return static_cast<double>(std::ranges::count_if(edges, &Edge::whole));
    };
    double lean = 0.0, step = kMostLean;
    for (int k = 0; k < kLeans; ++k) {
        const double off = fit(lean) - filled_all;
        if (std::abs(off) <= 0.5) break;
        step *= 0.5;
        lean += off < 0.0 ? step : -step;
    }
}

/// Places of a cell.
template <std::size_t N>
std::array<Vec3, N> points_of(const DeepBall& ball, const DeepCellId& cell, const std::array<Sample, N>& places) {
    const std::array<Vec3, 4> t = ball.quad(cell).at;
    const double low = ball.boundary(cell.shell), high = ball.boundary(cell.shell + 1);
    std::array<Vec3, N> out;
    for (std::size_t i = 0; i < N; ++i) {
        const Sample& s = places[i];
        out[i] = ((t[0] * (1.0 - s.x) + t[1] * s.x) * (1.0 - s.y) + (t[3] * (1.0 - s.x) + t[2] * s.x) * s.y).normalized() * (low + (high - low) * s.height);
    }
    return out;
}

/// The cells last found, to look for a place near the others in first: it takes
/// far less than to locate it from the top of the ball.
class Finder {
public:
    using Was = std::unordered_map<DeepCellId, std::uint8_t>;
    struct Found {
        DeepCellId cell;
        const std::uint8_t* contents;  ///< null: the piece was not there
    };
    Finder(const DeepBall& ball, const Was& was) : ball_(ball), locator_(ball), was_(was) {}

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
        const std::optional<DeepCellId> cell = locator_.locate(point);
        if (!cell) return {{}, nullptr};
        const auto its = was_.find(*cell);
        const std::array<Vec3, 4> t = ball_.quad(*cell).at;
        const Near n{{*cell, its == was_.end() ? nullptr : &its->second},
                     {cross(t[0], t[1]), cross(t[1], t[2]), cross(t[2], t[3]), cross(t[3], t[0])},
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
        std::array<Vec3, 4> sides;  ///< they face into it
        double low, high;
    };
    static constexpr std::size_t kKept = 12;
    const DeepBall& ball_;
    fall::Locator locator_;
    const Was& was_;
    std::vector<Near> near_;
    std::size_t last_ = 0;
};

constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
bool is_light(std::uint8_t contents) { return is_foliage(static_cast<DeepMaterial>(contents)); }

using Fill = std::map<DeepCellId, std::uint8_t>;

/// Joins its firm cells if they came apart, as a trunk as thin as a cell does:
/// with the fewest more, of those that something firm goes through (`into`).
void hold_together(const DeepBall& ball, Fill& cells, const std::vector<std::pair<DeepCellId, bool>>& into) {
    const auto firm = [&](const DeepCellId& cell) {
        const auto found = cells.find(cell);
        return found != cells.end() && !is_light(found->second) ? &found->second : nullptr;
    };
    std::map<DeepCellId, std::array<DeepCellId, 6>> beside;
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
        if (!is_light(fill)) all.push_back(cell);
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
                if (!firm(to) || whole.contains(to)) continue;
                whole.insert(to);
                next.push_back(to);
            }
        }
    };
    spread();
    std::size_t count = all.size();
    while (whole.size() < count) {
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
                    const auto may = std::ranges::lower_bound(into, to, {}, &std::pair<DeepCellId, bool>::first);
                    if (may == into.end() || may->first != to || !may->second) continue;
                    from.emplace(to, cell);
                    further.push_back(to);
                    if (firm(to)) reached = to;
                }
            }
            edge = std::move(further);
        }
        if (!reached) return;
        const std::uint8_t contents = cells.at(*reached);
        for (DeepCellId cell = *reached;; cell = from.at(cell)) {
            if (!firm(cell)) {
                cells[cell] = contents;
                ++count;
            }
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
    std::vector<std::pair<DeepCellId, bool>> cells;  // in order
    // Each thread those of its parts, once each, the firm ones first.
    using Into = std::vector<std::pair<DeepCellId, bool>>;
    const auto once_each = [](Into& into) {
        std::ranges::sort(into, [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second > b.second; });
        into.erase(std::ranges::unique(into, {}, &std::pair<DeepCellId, bool>::first).begin(), into.end());
    };
    std::vector<Into> goes(detail::block_count(piece.parts.size()));
    detail::in_parallel(piece.parts.size(), [&](const detail::Part& share) {
        fall::Locator locator(ball);
        for (std::size_t block = share.first_block(); block < share.end_block(); ++block) {
            Into& into = goes[block];
            const std::size_t end = std::min(piece.parts.size(), (block + 1) * detail::kBlockCells);
            for (std::size_t p = block * detail::kBlockCells; p < end; ++p) {
                const FallingPiece::Part& part = piece.parts[p];
                if (part.cell.shell < piece.room) continue;
                const bool firm = !is_light(part.contents);
                for (const Vec3& point : points_of(ball, FallingPiece::down(part.cell, piece.room), kInto)) {
                    const std::optional<DeepCellId> to = locator.locate(turn.turned(point, turn.angle));
                    if (to && (into.empty() || into.back() != std::pair{*to, firm})) into.emplace_back(*to, firm);
                }
            }
            once_each(into);
        }
    });
    was.reserve(piece.parts.size());
    for (const FallingPiece::Part& part : piece.parts) {
        if (part.cell.shell >= piece.room) was.emplace(FallingPiece::down(part.cell, piece.room), part.contents);
    }
    for (Into& into : goes) {
        cells.insert(cells.end(), into.begin(), into.end());
        into = {};
    }
    once_each(cells);
    // What each of those has in it: turned back.
    const auto held_at = [&](const Vec3& point, Finder& finder) -> std::optional<std::uint8_t> {
        const Vec3 back = turn.turned(point, -turn.angle);
        const std::uint8_t* contents = finder.at(back).contents;
        return contents ? std::optional(*contents) : std::nullopt;
    };
    // Whole, or at the edge of it, or only of leaves.
    struct Looked {
        std::optional<std::uint8_t> fill;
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
        if (middle && is_light(*middle)) out.fill = middle;
        if (hard == kSamples) out.fill = holds;
        if (hard == 0 || hard == kSamples) return out;
        std::size_t filled = 0;
        for (const Vec3& point : points_of(ball, cell, kFinely)) {
            const std::optional<std::uint8_t> there = held_at(point, finder);
            if (there && !is_light(*there)) ++filled;
        }
        out.edge = Edge{cell, *holds, static_cast<double>(filled) / kFine};
        return out;
    };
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
        if (looked[i].fill) out.emplace_hint(out.end(), cells[i].first, *looked[i].fill);
        if (looked[i].edge) {
            edges.push_back(*looked[i].edge);
        } else if (looked[i].fill && !is_light(*looked[i].fill)) {
            whole.insert(cells[i].first);
        }
    }
    fit_together(ball, edges, whole);
    for (const Edge& edge : edges) {
        if (edge.whole) out[edge.cell] = edge.holds;
    }
    hold_together(ball, out, cells);
    std::vector<FallingPiece::Part> parts;
    parts.reserve(out.size());
    for (const auto& [cell, contents] : out) parts.push_back({cell, contents});
    return parts;
}

}  // namespace sphorex::terrain
