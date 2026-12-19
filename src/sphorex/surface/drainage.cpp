#include "drainage.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <span>
#include <tuple>

namespace sphorex::surface::detail {

namespace {

class Router {
public:
    Router(const DrainageGraph& graph, const DrainageParams& params) : g_(graph), p_(params) {
        const std::size_t n = g_.size();
        d_.receiver.assign(n, kNoNode);
        d_.level_km = g_.surface_km;
    }

    Drainage run() {
        flood();
        if (p_.steepest) descend();
        local_supply();
        gather();
        close_basins();
        classify();
        return std::move(d_);
    }

private:
    [[nodiscard]] bool is_sea(std::uint32_t c) const { return c == kNoNode || g_.sea[c] != 0; }
    [[nodiscard]] bool is_exit(std::uint32_t c) const {
        const std::uint32_t r = d_.receiver[c];
        return d_.pit[c] && (is_sea(r) || !d_.pit[r]);
    }
    [[nodiscard]] std::uint32_t neighbor(std::size_t c, std::size_t k) const { return g_.neighbors[c * g_.degree + k]; }

    /// Priority flood: receivers, levels and the order (downstream first).
    void flood() {
        const std::size_t n = g_.size();
        // Min-heap on (level, push order): ties drain first-in first-out, so
        // flats drain along the shortest way.
        using Item = std::tuple<double, std::uint64_t, std::uint32_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
        std::vector<char> seen(n, 0);
        std::uint64_t pushes = 0;
        auto push = [&](std::uint32_t c, double level, std::uint32_t from) {
            seen[c] = 1;
            d_.level_km[c] = level;
            d_.receiver[c] = from;
            open.emplace(level, pushes++, c);
        };
        bool any_sea = false;
        for (std::size_t c = 0; c < n; ++c) {
            if (!g_.sea[c]) continue;
            any_sea = true;
            seen[c] = 1;
        }
        for (std::size_t c = 0; c < n; ++c) {
            if (!g_.sea[c]) continue;
            for (std::size_t k = 0; k < g_.degree; ++k) {
                const std::uint32_t nb = neighbor(c, k);
                if (nb != kNoNode && !seen[nb]) push(nb, g_.surface_km[nb], static_cast<std::uint32_t>(c));
            }
        }
        if (!any_sea && n > 0) {
            // No sea: the lowest point is the end of all water.
            std::size_t lowest = 0;
            for (std::size_t c = 1; c < n; ++c) {
                if (g_.surface_km[c] < g_.surface_km[lowest]) lowest = c;
            }
            push(static_cast<std::uint32_t>(lowest), g_.surface_km[lowest], kNoNode);
        }
        d_.order.reserve(n);
        while (!open.empty()) {
            const auto [level, unused, c] = open.top();
            open.pop();
            d_.order.push_back(c);
            for (std::size_t k = 0; k < g_.degree; ++k) {
                const std::uint32_t nb = neighbor(c, k);
                if (nb != kNoNode && !seen[nb]) push(nb, std::max(g_.surface_km[nb], level), c);
            }
        }
    }

    /// Each node down its steepest descent over the filled levels, where it
    /// has a lower neighbour. The flood pops the levels in rising order, so a
    /// lower neighbour is earlier in it: the order still holds.
    void descend() {
        const auto distance = [&](std::uint32_t a, std::uint32_t b) {
            const auto& p = g_.positions[a];
            const auto& q = g_.positions[b];
            const float dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        };
        for (const std::uint32_t c : d_.order) {
            double best = 0.0;
            std::uint32_t to = kNoNode;
            for (std::size_t k = 0; k < g_.degree; ++k) {
                const std::uint32_t nb = neighbor(c, k);
                if (nb == kNoNode) continue;
                const double drop = d_.level_km[c] - d_.level_km[nb];
                if (!(drop > 0.0)) continue;
                const double slope = drop / distance(c, nb);
                if (slope > best) {
                    best = slope;
                    to = nb;
                }
            }
            if (to != kNoNode) d_.receiver[c] = to;
        }
    }

    /// The depressions and what every node supplies.
    void local_supply() {
        const std::size_t n = g_.size();
        // Depressions: nodes the fill raised. They drain together through
        // their exit, the node whose water leaves them. Only the deep ones are
        // lakes that evaporate as open water, shallow shores included: a lake
        // fills its whole depression.
        d_.pit.assign(n, 0);
        d_.deep.assign(n, 0);
        for (const std::uint32_t c : d_.order) {
            d_.pit[c] = d_.level_km[c] - g_.surface_km[c] > 1e-9 ? 1 : 0;
        }
        // Downstream first, so a node's receiver knows its exit already.
        std::vector<std::uint32_t> exit_of(n, kNoNode);
        std::vector<double> deepest(n, 0.0);
        const bool any_lake = g_.lake_allowed.empty();
        std::vector<char> allowed(any_lake ? 0 : n, 0);
        for (const std::uint32_t c : d_.order) {
            if (!d_.pit[c]) continue;
            exit_of[c] = is_exit(c) ? c : exit_of[d_.receiver[c]];
            double& d = deepest[exit_of[c]];
            d = std::max(d, d_.level_km[c] - g_.surface_km[c]);
            if (!any_lake && g_.lake_allowed[c]) allowed[exit_of[c]] = 1;
        }
        for (const std::uint32_t c : d_.order) {
            d_.deep[c] = d_.pit[c] && deepest[exit_of[c]] >= p_.lake_min_depth_km &&
                                 (any_lake || allowed[exit_of[c]])
                             ? 1
                             : 0;
        }
        d_.local.assign(n, 0.0);
        d_.lake_loss.assign(n, 0.0);
        d_.q.assign(n, 0.0);
        for (const std::uint32_t c : d_.order) {
            d_.lake_loss[c] = std::max(0.0, -g_.lake_m3s[c]);
            d_.local[c] = d_.deep[c] ? g_.lake_m3s[c] : g_.runoff_m3s[c];
            d_.q[c] = d_.local[c];
        }
    }

    /// Upstream first: gathers the water. A depression that loses more than
    /// it gets does not spill. A river starts where enough water comes from a
    /// basin wide enough, and `channel` carries it on downstream, where the
    /// basin may narrow.
    void gather() {
        const std::size_t n = g_.size();
        std::vector<double>& q = d_.q;
        d_.closed.assign(n, 0);
        d_.channel.assign(n, 0);
        d_.basin_width.assign(n, 0.0);
        std::vector<std::uint32_t> basin(n, 1), course(n, 1);
        for (auto it = d_.order.rbegin(); it != d_.order.rend(); ++it) {
            const std::uint32_t c = *it;
            if (is_exit(c) && q[c] < 0.0) d_.closed[c] = 1;
            const bool closed = d_.closed[c] != 0;
            d_.basin_width[c] = static_cast<double>(basin[c]) / course[c];
            if (q[c] >= p_.min_discharge && d_.basin_width[c] >= p_.min_basin_width) d_.channel[c] = 1;
            const std::uint32_t r = d_.receiver[c];
            if (is_sea(r)) continue;
            if (!closed) {
                basin[r] += basin[c];
                course[r] = std::max(course[r], course[c] + 1);
                if (d_.channel[c]) d_.channel[r] = 1;
            }
            // Within a depression the deficit goes on to its exit; out of it,
            // what spills.
            q[r] += d_.pit[c] && d_.pit[r] ? q[c] : (closed ? 0.0 : std::max(0.0, q[c]));
        }
    }

    /// Downstream first: depressions (by their exit), closed basins, and how
    /// much of each its lake covers.
    void close_basins() {
        const std::size_t n = g_.size();
        d_.exit_of.assign(n, kNoNode);
        d_.endorheic.assign(n, 0);
        std::vector<std::uint32_t> in_closed;  // in the order
        for (const std::uint32_t c : d_.order) {
            const std::uint32_t r = d_.receiver[c];
            if (d_.pit[c]) {
                d_.exit_of[c] = is_exit(c) ? c : d_.exit_of[r];
                if (d_.in_closed_basin(c)) in_closed.push_back(c);
            }
            d_.endorheic[c] = !g_.sea[c] && (r == kNoNode || d_.in_closed_basin(c) || (!is_sea(r) && d_.endorheic[r]));
        }
        // A closed lake covers as much of its basin, lowest first, as its
        // inflow keeps wet; the rest is a dry bed, and the lake no higher
        // than it.
        // The members of each closed basin, by its exit, in the order.
        std::vector<std::uint32_t> exits;
        for (std::size_t e = 0; e < n; ++e) {
            if (d_.closed[e]) exits.push_back(static_cast<std::uint32_t>(e));
        }
        std::vector<std::uint32_t> slot(n, kNoNode);
        for (std::size_t i = 0; i < exits.size(); ++i) slot[exits[i]] = static_cast<std::uint32_t>(i);
        std::vector<std::size_t> first(exits.size() + 1, 0);
        for (const std::uint32_t c : in_closed) ++first[slot[d_.exit_of[c]] + 1];
        for (std::size_t i = 0; i < exits.size(); ++i) first[i + 1] += first[i];
        std::vector<std::uint32_t> members(in_closed.size());
        {
            std::vector<std::size_t> at(first.begin(), first.end() - 1);
            for (const std::uint32_t c : in_closed) members[at[slot[d_.exit_of[c]]]++] = c;
        }
        d_.wet.assign(n, 0);
        d_.lake_level_km = d_.level_km;
        for (std::size_t i = 0; i < exits.size(); ++i) {
            const std::uint32_t e = exits[i];
            const std::span<std::uint32_t> m(members.data() + first[i], first[i + 1] - first[i]);
            double inflow = d_.q[e];  // what reaches the basin floor from around it
            for (const std::uint32_t c : m) inflow -= d_.local[c];
            std::sort(m.begin(), m.end(),
                      [&](std::uint32_t a, std::uint32_t b) { return g_.surface_km[a] < g_.surface_km[b]; });
            double used = 0.0;
            for (const std::uint32_t c : m) {
                if (used + 0.5 * d_.lake_loss[c] > inflow) break;
                used += d_.lake_loss[c];
                d_.wet[c] = 1;
            }
            double level = d_.level_km[e];
            for (const std::uint32_t c : m) {
                if (!d_.wet[c]) level = std::min(level, g_.surface_km[c]);
            }
            for (const std::uint32_t c : m) {
                if (d_.wet[c]) d_.lake_level_km[c] = level;
            }
        }
    }

    /// Kind and discharge of every node.
    void classify() {
        const std::size_t n = g_.size();
        d_.kind.assign(n, WaterKind::Land);
        d_.discharge.assign(n, 0.0);
        for (std::size_t c = 0; c < n; ++c) {
            if (g_.sea[c]) {
                d_.kind[c] = WaterKind::Sea;
                continue;
            }
            d_.discharge[c] = std::max(0.0, d_.closed[c] ? 0.0 : d_.q[c]);
            if (d_.in_closed_basin(c)) {
                d_.kind[c] = d_.wet[c] ? WaterKind::Lake : WaterKind::DryLake;
            } else if (d_.deep[c]) {
                d_.kind[c] = WaterKind::Lake;
            } else if (d_.channel[c] && d_.discharge[c] >= p_.min_discharge && d_.discharge[c] > 0.0) {
                d_.kind[c] = WaterKind::River;
            }
        }
    }

    const DrainageGraph& g_;
    const DrainageParams& p_;
    Drainage d_;
};

}  // namespace

Drainage drain(const DrainageGraph& graph, const DrainageParams& params) { return Router(graph, params).run(); }

}  // namespace sphorex::surface::detail
