#include "sphorex/procgen/deep_rivers.hpp"
#include "../detail.hpp"
#include "../parallel.hpp"
#include "../surface/drainage.hpp"
#include "../whole_files.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

namespace sphorex::procgen {

namespace {

constexpr detail::Require require{"deep_waters"};

constexpr double kInfinity = std::numeric_limits<double>::infinity();

/// How many items in_parallel() does between two reports of its progress.
constexpr std::size_t kReportEvery = 256;

/// Runs f(i) for i in [0, n) on up to 16 threads (detail::max_threads()),
/// each taking the next i as it is done: the stretches are of all lengths.
/// Reports into `progress` how many are done; if it is cancelled, the
/// threads take no more and it throws Cancelled once they stop.
template <class F>
void in_parallel(std::size_t n, F&& f, ProgressSpan progress = {}) {
    const std::size_t threads = std::min<std::size_t>(detail::max_threads(), 16);
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> done{0};
    std::atomic<bool> stopped{false};
    std::vector<std::thread> pool;
    for (std::size_t t = 0; t < threads; ++t) {
        pool.emplace_back([&] {
            for (std::size_t i = next++; i < n; i = next++) {
                f(i);
                if (const std::size_t d = ++done; d % kReportEvery == 0) {
                    progress.report(static_cast<double>(d) / static_cast<double>(n));
                    try {
                        progress.check();
                    } catch (const Cancelled&) {
                        stopped = true;
                        next = n;
                    }
                }
            }
        });
    }
    for (std::thread& t : pool) t.join();
    if (stopped) throw Cancelled();
    progress.report(1.0);
}

struct Laid {
    std::vector<terrain::RiverStretch> rivers;
    std::vector<terrain::LakeArea> lakes;
};

/// The ground across a river is taken this far out from its middle, in
/// widths: halfway to its banks.
constexpr double kAside = 0.25;
/// Lakes whose level is this high over the sea at least (m): the others
/// would be under it.
constexpr double kLeastLakeLevelM = 0.5;
/// Lakes of fewer cells are left out: hollows of the ground's noise, which
/// no water has worn away.
constexpr std::size_t kLeastLakeCells = 4;
/// The hollows of the valleys shallower than this (m) are no lakes. (The
/// valleys leave those of DeepValleys::kLakeM or more, less what their rims
/// were cut since: the others are of how their nodes are rounded.)
constexpr float kLeastValleyLakeM = 10.0f;
/// The finest tiling the rivers run on: 2^kMostLevels cells a column.
constexpr int kMostLevels = 12;

/// The most a river falls (m/m): where the ground falls more it has cut down
/// into it, up from where it flows into another.
constexpr double kSteepestFall = 0.08;
/// And across the floodplain of the river it flows into, which would leave
/// its water standing over the ground if it came down at the end.
constexpr double kPlainFall = 0.002;
/// Arcs of a river from one node of the valleys to the next.
constexpr int kArcsPerNode = 3;

using surface::detail::kNoNode;

/// Bisections from the columns to cells about cell_km across.
int refine_levels(const surface::Rivers& rivers, double radius_km, double cell_km) {
    const double column_km2 =
        4.0 * kPi * radius_km * radius_km / static_cast<double>(rivers.planet().columns().size());
    const double levels = std::round(std::log2(column_km2 / (cell_km * cell_km)));
    return static_cast<int>(std::clamp(levels, 0.0, static_cast<double>(kMostLevels)));
}

/// The tiling the rivers run on: the cells, `levels` bisections finer than
/// the columns, of the columns of land and of the sea next to them (whose
/// ground may be land). Cell i is the (i mod 2^levels)-th of the column of
/// slot i / 2^levels: its surface index is that column's times 2^levels plus
/// that. Cells next to one of the columns left out are of the sea.
struct FineGrid {
    int depth = 0;
    int levels = 0;
    std::vector<std::uint32_t> column;   ///< by slot: the column
    std::vector<std::uint32_t> slot_of;  ///< by the surface index of a column: its slot, or kNoNode
    std::vector<std::uint64_t> base;     ///< by slot: the column's surface index times 2^levels
    surface::detail::DrainageGraph graph;

    [[nodiscard]] std::size_t size() const noexcept { return graph.size(); }
    [[nodiscard]] std::uint64_t surface_index_of(std::size_t i) const {
        return base[i >> levels] + (i & ((std::size_t{1} << levels) - 1));
    }
    [[nodiscard]] CellId id(std::size_t i) const { return surface_cell_id(surface_index_of(i), depth); }
    [[nodiscard]] Vec3 centre(std::size_t i) const { return surface_triangle(id(i)).vertex_centroid().normalized(); }
    /// The cell of a CellId of the tiling's depth, or kNoNode.
    [[nodiscard]] std::uint32_t cell_of(CellId id) const {
        const std::uint64_t g = surface_index(id);
        const std::uint32_t slot = slot_of[g >> levels];
        if (slot == kNoNode) return kNoNode;
        return static_cast<std::uint32_t>((std::size_t{slot} << levels) + (g & ((std::uint64_t{1} << levels) - 1)));
    }
};

/// The tiling, with the ground of `plain` and the water the rivers model
/// gives every column: its runoff as land, and its rain less what open water
/// would lose. Lakes only where the model has them: the other hollows of the
/// ground are of its noise, which no river has worn through, and the water
/// crosses them.
FineGrid fine_grid(const surface::Rivers& rivers, const terrain::DeepTerrain& plain, const DeepRiverParams& params,
                   ProgressSpan progress) {
    const std::vector<terrain::Column>& columns = rivers.planet().columns();
    const double radius_km = plain.sea_radius() / 1000.0;
    FineGrid fine;
    fine.levels = refine_levels(rivers, radius_km, params.cell_km);
    fine.depth = rivers.planet().terrain().grid().depth() + fine.levels;
    fine.slot_of.assign(columns.size(), kNoNode);
    const auto is_land = [&](std::size_t c) { return rivers.kind(c) != surface::WaterKind::Sea; };
    for (std::size_t c = 0; c < columns.size(); ++c) {
        bool keep = is_land(c);
        for (const std::uint32_t n : columns[c].neighbors) keep = keep || is_land(n);
        if (!keep) continue;
        const std::uint64_t g = surface_index(columns[c].surface.id);
        fine.slot_of[g] = static_cast<std::uint32_t>(fine.column.size());
        fine.column.push_back(static_cast<std::uint32_t>(c));
        fine.base.push_back(g << fine.levels);
    }
    const std::size_t per_column = std::size_t{1} << fine.levels;
    const std::size_t n = fine.column.size() * per_column;
    surface::detail::DrainageGraph& g = fine.graph;
    g.degree = 9;  // across the edges, and across theirs
    g.neighbors.assign(n * g.degree, kNoNode);
    g.positions.resize(n);
    g.sea.resize(n);
    g.surface_km.resize(n);
    g.runoff_m3s.resize(n);
    g.lake_m3s.resize(n);
    g.lake_allowed.resize(n);
    const double lake_scale = rivers.params().lake_evaporation_scale;
    const double year_seconds = rivers.year_days() * 86'400.0;
    in_parallel(fine.column.size(), [&](std::size_t slot) {
        const std::size_t c = fine.column[slot];
        const double runoff_m = rivers.land_runoff_m(c);
        const double lake_m = rivers.precipitation_m(c) - lake_scale * rivers.potential_evaporation_m(c);
        const surface::WaterKind kind = rivers.kind(c);
        const char lake_allowed = kind == surface::WaterKind::Lake || kind == surface::WaterKind::DryLake ? 1 : 0;
        for (std::size_t i = slot * per_column; i < (slot + 1) * per_column; ++i) {
            const CellId id = fine.id(i);
            const SphericalTri tri = surface_triangle(id);
            const Vec3 centre = tri.vertex_centroid().normalized();
            g.positions[i] = {static_cast<float>(centre.x), static_cast<float>(centre.y), static_cast<float>(centre.z)};
            const double ground_m = plain.elevation(centre, 0);
            bool edge = false;
            std::uint32_t* out = &g.neighbors[i * g.degree];
            std::size_t k = 0;
            const std::array<CellId, 3> across = edge_neighbors(id);
            for (const CellId a : across) {
                out[k] = fine.cell_of(a);
                edge = edge || out[k] == kNoNode;
                ++k;
            }
            for (const CellId a : across) {
                for (const CellId b : edge_neighbors(a)) {
                    if (b == id) continue;
                    const std::uint32_t nb = fine.cell_of(b);
                    if (nb == kNoNode || std::find(out, out + k, nb) != out + k) continue;
                    if (k < g.degree) out[k++] = nb;
                }
            }
            g.sea[i] = edge || ground_m < 0.0 ? 1 : 0;
            g.surface_km[i] = ground_m / 1000.0;
            const double to_m3s = tri.area(radius_km) * 1e6 / year_seconds;
            g.runoff_m3s[i] = runoff_m * to_m3s;
            g.lake_m3s[i] = lake_m * to_m3s;
            g.lake_allowed[i] = lake_allowed;
        }
    }, progress);
    return fine;
}

/// A river's course from one cell to where it ends: points, and the
/// discharge at each.
struct Course {
    std::vector<Vec3> points;
    std::vector<double> q;
    std::int64_t next = -1;  ///< the course it flows into, or -1
    double ends_m = 0.0;     ///< the level of the water it ends in: a lake's, or the sea's
};

/// The courses of the rivers: from every cell of a river that does not go
/// on from exactly one other (a source, or where rivers meet) down to the
/// cell where it meets another, a lake or the sea.
///
/// Of n cells: receiver(c) is where the water of cell c goes (or kNoNode),
/// is_river(c), discharge(c) and where(c), its place.
template <class Receiver, class IsRiver, class Discharge, class Where>
std::vector<Course> courses_of(std::size_t n, const Receiver& receiver, const IsRiver& river, const Discharge& discharge,
                               const Where& where) {
    const auto is_river = [&](std::uint32_t c) { return c != kNoNode && river(c); };
    std::vector<std::uint8_t> upstream(n, 0);  // rivers into each cell, up to 2
    for (std::size_t c = 0; c < n; ++c) {
        if (!is_river(static_cast<std::uint32_t>(c))) continue;
        const std::uint32_t r = receiver(static_cast<std::uint32_t>(c));
        if (is_river(r) && upstream[r] < 2) ++upstream[r];
    }
    std::vector<std::int64_t> course_of(n, -1);  // by the cell it starts from
    std::vector<std::uint32_t> heads;
    for (std::size_t c = 0; c < n; ++c) {
        if (!is_river(static_cast<std::uint32_t>(c)) || upstream[c] == 1) continue;
        course_of[c] = static_cast<std::int64_t>(heads.size());
        heads.push_back(static_cast<std::uint32_t>(c));
    }
    std::vector<Course> courses(heads.size());
    in_parallel(heads.size(), [&](std::size_t i) {
        Course& course = courses[i];
        std::uint32_t c = heads[i];
        while (true) {
            course.points.push_back(where(c));
            course.q.push_back(discharge(c));
            const std::uint32_t r = receiver(c);
            if (r == kNoNode) break;
            if (!is_river(r) || upstream[r] != 1) {
                // Where it ends, with its own water.
                course.points.push_back(where(r));
                course.q.push_back(discharge(c));
                if (is_river(r)) course.next = course_of[r];
                break;
            }
            c = r;
        }
    });
    return courses;
}

/// The stretches of the courses, with the ground along each (where the
/// meanders take it) as their levels, before they are made to fall, and the
/// stretch each flows into (-1 for none).
struct Stretches {
    std::vector<terrain::RiverStretch> stretches;
    std::vector<std::int64_t> next;
    std::vector<double> ends_m;  ///< the level of the water its course ends in: a lake's, or the sea's (0)
};

Stretches sample_ground(const std::vector<Course>& courses, const terrain::DeepTerrain& plain,
                        const DeepRiverParams& params, std::uint64_t seed, ProgressSpan progress) {
    const double radius = plain.sea_radius();
    std::vector<std::size_t> first(courses.size() + 1, 0);  // of each course's stretches
    for (std::size_t i = 0; i < courses.size(); ++i) first[i + 1] = first[i] + courses[i].points.size() - 1;
    Stretches out;
    out.stretches.resize(first.back());
    out.next.assign(first.back(), -1);
    out.ends_m.resize(first.back());
    // Only for its warp, to find where a river runs.
    const terrain::DeepWaters warp({}, {}, radius, params.shapes, seed);
    in_parallel(courses.size(), [&](std::size_t i) {
        const Course& course = courses[i];
        for (std::size_t k = 0; k + 1 < course.points.size(); ++k) {
            const std::size_t at = first[i] + k;
            terrain::RiverStretch& s = out.stretches[at];
            out.ends_m[at] = course.ends_m;
            if (k + 2 < course.points.size()) {
                out.next[at] = static_cast<std::int64_t>(at + 1);
            } else if (course.next >= 0) {
                out.next[at] = static_cast<std::int64_t>(first[static_cast<std::size_t>(course.next)]);
            }
            s.from = course.points[k];
            s.to = course.points[k + 1];
            const double q = 0.5 * (course.q[k] + course.q[k + 1]);
            s.width_m = params.width_coefficient * std::sqrt(q);
            s.depth_m = params.depth_coefficient * std::pow(q, 0.4);
            const double length = angle_between(s.from, s.to) * radius;
            const auto steps = static_cast<std::size_t>(std::ceil(length / params.step_m)) + 1;
            const Vec3 normal = s.from.cross(s.to).normalized();
            const double aside = kAside * s.width_m / radius;
            s.levels_m.resize(std::max<std::size_t>(steps, 2));
            for (std::size_t j = 0; j < s.levels_m.size(); ++j) {
                const double t = static_cast<double>(j) / static_cast<double>(s.levels_m.size() - 1);
                const Vec3 p = warp.unwarp(slerp(s.from, s.to, t));
                double ground = plain.elevation(p, 0);
                for (const double side : {-aside, aside}) {
                    ground = std::min(ground, plain.elevation((p + normal * side).normalized(), 0));
                }
                s.levels_m[j] = ground;
            }
        }
    }, progress);
    return out;
}

/// Makes the levels fall, downstream from the sources: never higher than
/// upstream, the sea's level in the sea, and afresh past it, nor under the
/// lake they end in, whose bed lies far under its water; then, from the
/// mouths up, no steeper than a river does, so each comes to the one it flows
/// into at its level. Keeps the stretches with some land along them.
std::vector<terrain::RiverStretch> fall_downstream(Stretches in, const terrain::DeepWaterParams& shapes,
                                                   double radius_m) {
    const std::size_t count = in.stretches.size();
    std::vector<std::uint32_t> waiting(count, 0);  // stretches into each not yet done
    for (const std::int64_t next : in.next) {
        if (next >= 0) ++waiting[static_cast<std::size_t>(next)];
    }
    std::vector<double> arriving(count, kInfinity);
    std::vector<std::size_t> ready;
    for (std::size_t i = 0; i < count; ++i) {
        if (waiting[i] == 0) ready.push_back(i);
        in.stretches[i].head = waiting[i] == 0;  // none flows into it: a source
    }
    std::vector<bool> wet(count, false);
    const std::vector<std::uint32_t> inflows = waiting;
    std::vector<std::size_t> order;  // upstream first
    order.reserve(count);
    while (!ready.empty()) {
        const std::size_t i = ready.back();
        ready.pop_back();
        order.push_back(i);
        double upstream = arriving[i];
        bool land = false;
        for (double& level : in.stretches[i].levels_m) {
            if (level < 0.0) {
                level = 0.0;
                upstream = kInfinity;
                continue;
            }
            land = land || level >= in.ends_m[i];
            level = std::max(std::min(level, upstream), in.ends_m[i]);
            upstream = level;
        }
        wet[i] = land;
        if (in.next[i] < 0) continue;
        const auto r = static_cast<std::size_t>(in.next[i]);
        arriving[r] = std::min(arriving[r], upstream);
        if (--waiting[r] == 0) ready.push_back(r);
    }
    // How far up each is still on the floodplain of the one it flows into (m).
    std::vector<double> plain(count, 0.0);
    for (std::size_t o = order.size(); o-- > 0;) {
        const std::size_t i = order[o];
        if (in.next[i] < 0) continue;
        const auto r = static_cast<std::size_t>(in.next[i]);
        const terrain::RiverStretch& down = in.stretches[r];
        double left = plain[r];
        if (inflows[r] > 1) {
            const double length = angle_between(down.from, down.to) * radius_m;
            const double fall = std::max(0.0, down.levels_m.front() - down.levels_m.back()) / length;
            left = std::max(left, shapes.floodplain_widths * down.width_m / (1.0 + fall / shapes.floodplain_slope));
        }
        std::vector<double>& levels = in.stretches[i].levels_m;
        const double step = angle_between(in.stretches[i].from, in.stretches[i].to) * radius_m /
                            static_cast<double>(levels.size() - 1);
        double most = down.levels_m.front();
        levels.back() = std::min(levels.back(), most);
        for (std::size_t k = levels.size() - 1; k-- > 0;) {
            const double flat = std::min(left, step);
            most = levels[k + 1] + flat * kPlainFall + (step - flat) * kSteepestFall;
            left -= flat;
            levels[k] = std::min(levels[k], most);
        }
        plain[i] = left;
    }
    std::vector<terrain::RiverStretch> kept;
    for (std::size_t i = 0; i < count; ++i) {
        if (wet[i]) kept.push_back(std::move(in.stretches[i]));
    }
    return kept;
}

/// The lakes: lake cells side by side at one level.
std::vector<terrain::LakeArea> lay_lakes(const FineGrid& fine, const surface::detail::Drainage& drainage) {
    const std::size_t n = fine.size();
    const std::size_t degree = fine.graph.degree;
    std::vector<terrain::LakeArea> lakes;
    std::vector<bool> seen(n, false);
    for (std::size_t c = 0; c < n; ++c) {
        if (seen[c] || drainage.kind[c] != surface::WaterKind::Lake) continue;
        const double level_km = drainage.lake_level_km[c];
        terrain::LakeArea lake;
        lake.depth = fine.depth;
        lake.level_m = level_km * 1000.0;
        std::vector<std::size_t> stack{c};
        seen[c] = true;
        while (!stack.empty()) {
            const std::size_t k = stack.back();
            stack.pop_back();
            lake.cells.push_back(fine.surface_index_of(k));
            for (std::size_t e = 0; e < 3; ++e) {  // across its edges
                const std::uint32_t nb = fine.graph.neighbors[k * degree + e];
                if (nb != kNoNode && !seen[nb] && drainage.kind[nb] == surface::WaterKind::Lake &&
                    drainage.lake_level_km[nb] == level_km) {
                    seen[nb] = true;
                    stack.push_back(nb);
                }
            }
        }
        std::sort(lake.cells.begin(), lake.cells.end());
        if (lake.level_m > kLeastLakeLevelM && lake.cells.size() >= kLeastLakeCells) lakes.push_back(std::move(lake));
    }
    return lakes;
}

/// The water of the nodes of a terrain's valleys, run down them.
struct ValleyWater {
    terrain::DeepValleys::Drainage ways;
    std::vector<float> q;              ///< what leaves each node (m³/s, ≥ 0)
    std::vector<std::uint32_t> lake;   ///< of each node, the node its lake spills by, or kNoNode
    /// The lakes, by that node: their level (m).
    std::vector<std::pair<std::uint32_t, double>> levels;
    std::vector<char> dry;             ///< the bed of a lake its water does not reach
};

/// Every node gives the runoff of its column, and those of a lake its rain
/// less what open water loses. The hollows of the valleys are lakes; one that
/// loses more than it gets does not spill, and covers as much of its hollow,
/// lowest first, as its water keeps wet.
ValleyWater run_down(const surface::Rivers& rivers, const terrain::DeepValleys& valleys, ProgressSpan progress) {
    ValleyWater out;
    out.ways = valleys.drainage(progress.part(0.0, 0.5));
    const std::vector<std::uint32_t>& to = out.ways.to;
    const std::vector<std::uint32_t>& order = out.ways.order;
    const std::size_t n = valleys.node_count();
    // The hollows, each by its exit, and how deep they are.
    std::vector<float> depth(n, 0.0f);
    out.lake.assign(n, kNoNode);
    for (const std::uint32_t k : order) {
        const float under = out.ways.level_m[k] - static_cast<float>(valleys.node_m(k));
        if (to[k] == kNoNode || !(under > 0.0f)) continue;
        const std::uint32_t exit = out.lake[to[k]] == kNoNode ? k : out.lake[to[k]];
        out.lake[k] = exit;
        depth[exit] = std::max(depth[exit], under);
    }
    in_parallel(n, [&](std::size_t k) {
        // (A shallow one is a flat of the nodes, which the water crosses.)
        if (out.lake[k] != kNoNode && depth[out.lake[k]] < kLeastValleyLakeM) out.lake[k] = kNoNode;
    });
    depth = {};
    // The water of each node: its column's, looked up for blocks of them.
    constexpr std::size_t kSide = terrain::DeepValleys::kTile, kBlock = 4;
    const double year_seconds = rivers.year_days() * 86'400.0;
    const double lake_scale = rivers.params().lake_evaporation_scale;
    const double metres = valleys.node_angle() * valleys.sea_radius();
    std::vector<double> q(n);
    std::vector<float> local(n);  // of the nodes of lakes: what they lose, or gain
    in_parallel(n / terrain::DeepValleys::kTileNodes, [&](std::size_t t) {
        for (std::size_t j = 0; j < kSide; j += kBlock) {
            for (std::size_t i = 0; i < kSide; i += kBlock) {
                const std::size_t first = t * terrain::DeepValleys::kTileNodes + j * kSide + i;
                const Vec3 dir = valleys.node_direction(static_cast<std::uint32_t>(first + 2 * kSide + 2));
                const std::size_t c = rivers.planet().column_at(dir);
                // At equal angles on the faces of the cube, the nodes are the
                // closer together the farther from the middle of a face.
                const double w = std::max({std::abs(dir.x), std::abs(dir.y), std::abs(dir.z)});
                const double uv = (dir.x * dir.x + w * w) * (dir.y * dir.y + w * w) * (dir.z * dir.z + w * w);
                const double m2 = metres * metres * uv / (2.0 * w * w * w);
                const double to_m3s = m2 / year_seconds;
                const double land = std::max(0.0, rivers.land_runoff_m(c)) * to_m3s;
                const double open =
                    (rivers.precipitation_m(c) - lake_scale * rivers.potential_evaporation_m(c)) * to_m3s;
                for (std::size_t b = 0; b < kBlock * kBlock; ++b) {
                    const std::size_t k = first + b / kBlock * kSide + b % kBlock;
                    q[k] = out.lake[k] == kNoNode ? land : open;
                    local[k] = static_cast<float>(q[k]);
                }
            }
        }
    }, progress.part(0.5, 0.7));
    // Down the ways, upstream first. Within a lake what it loses goes on to
    // its exit; out of it, what spills.
    std::vector<std::uint32_t> closed;
    for (std::size_t o = order.size(); o-- > 0;) {
        const std::uint32_t k = order[o];
        if (to[k] == kNoNode) continue;
        const bool exit = out.lake[k] == k;
        if (exit && q[k] < 0.0) closed.push_back(k);
        if (exit) out.levels.emplace_back(k, static_cast<double>(out.ways.level_m[k]));
        q[to[k]] += out.lake[k] != kNoNode && !exit ? q[k] : std::max(0.0, q[k]);
    }
    progress.report(0.9);
    // The lakes that do not spill.
    std::sort(closed.begin(), closed.end());
    const auto slot_of = [&](std::uint32_t exit) -> std::size_t {
        const auto at = std::lower_bound(closed.begin(), closed.end(), exit);
        return at != closed.end() && *at == exit ? static_cast<std::size_t>(at - closed.begin()) : closed.size();
    };
    std::vector<std::vector<std::uint32_t>> beds(closed.size());
    for (std::uint32_t k = 0; k < n; ++k) {
        if (out.lake[k] == kNoNode) continue;
        if (const std::size_t s = slot_of(out.lake[k]); s < beds.size()) beds[s].push_back(k);
    }
    out.dry.assign(n, 0);
    std::sort(out.levels.begin(), out.levels.end());
    for (std::size_t s = 0; s < beds.size(); ++s) {
        std::vector<std::uint32_t>& bed = beds[s];
        double inflow = q[closed[s]];  // what comes to it from around
        for (const std::uint32_t k : bed) inflow -= static_cast<double>(local[k]);
        std::stable_sort(bed.begin(), bed.end(),
                         [&](std::uint32_t a, std::uint32_t b) { return valleys.node_m(a) < valleys.node_m(b); });
        double used = 0.0;
        std::size_t wet = 0;
        while (wet < bed.size()) {
            const double loss = std::max(0.0, -static_cast<double>(local[bed[wet]]));
            if (used + 0.5 * loss > inflow) break;
            used += loss;
            ++wet;
        }
        for (std::size_t i = wet; i < bed.size(); ++i) out.dry[bed[i]] = 1;
        if (wet < bed.size()) {
            const auto at = std::lower_bound(out.levels.begin(), out.levels.end(), std::pair{closed[s], -kInfinity});
            at->second = std::min(at->second, valleys.node_m(bed[wet]));
        }
    }
    out.q.resize(n);
    in_parallel(n, [&](std::size_t k) { out.q[k] = static_cast<float>(std::max(0.0, q[k])); });
    progress.report(1.0);
    return out;
}

/// The lakes of the valleys: the triangles of a tiling about as fine as the
/// nodes whose middles are nearest a node of the lake, or one next to it that
/// is higher than its water: the shore is where the ground comes out of it,
/// not at the edge of the triangles. `exits`: gets the nodes they spill by, in
/// order (a lake too small is not laid).
std::vector<terrain::LakeArea> lay_valley_lakes(const ValleyWater& water, const terrain::DeepValleys& valleys,
                                                std::vector<std::uint32_t>& exits) {
    const double node = valleys.node_angle() * valleys.node_angle();
    const int depth = static_cast<int>(std::lround(std::log2(4.0 * kPi / (48.0 * 0.8 * node))));
    std::vector<std::pair<std::uint32_t, std::uint32_t>> nodes;  // of each lake, by its exit
    for (std::uint32_t k = 0; k < water.lake.size(); ++k) {
        if (water.lake[k] != kNoNode && !water.dry[k]) nodes.emplace_back(water.lake[k], k);
    }
    std::sort(nodes.begin(), nodes.end());
    std::vector<terrain::LakeArea> lakes;
    std::unordered_set<std::uint64_t> shores;  // of all the lakes: no triangle is of two
    for (std::size_t i = 0; i < nodes.size();) {
        const std::uint32_t exit = nodes[i].first;
        terrain::LakeArea lake;
        lake.depth = depth;
        lake.level_m =
            std::lower_bound(water.levels.begin(), water.levels.end(), std::pair{exit, -kInfinity})->second;
        std::vector<std::uint64_t> around;
        for (; i < nodes.size() && nodes[i].first == exit; ++i) {
            const Vec3 at = valleys.node_direction(nodes[i].second);
            const CellId here = locate_surface(at, depth);
            const auto take = [&](CellId id) {
                const std::uint32_t k = valleys.node_at(surface_triangle(id).vertex_centroid().normalized());
                if (k == terrain::DeepValleys::kNoNode) return;
                if (water.lake[k] == exit && !water.dry[k]) {
                    lake.cells.push_back(surface_index(id));
                } else if ((water.lake[k] == exit || water.lake[k] == kNoNode) && valleys.node_m(k) >= lake.level_m) {
                    around.push_back(surface_index(id));
                }
            };
            take(here);
            for (const CellId a : edge_neighbors(here)) {
                take(a);
                for (const CellId b : edge_neighbors(a)) take(b);
            }
        }
        const auto once = [](std::vector<std::uint64_t>& cells) {
            std::sort(cells.begin(), cells.end());
            cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
        };
        once(lake.cells);
        if (lake.level_m <= kLeastLakeLevelM || lake.cells.size() < kLeastLakeCells) continue;
        once(around);
        for (const std::uint64_t cell : around) {
            if (shores.insert(cell).second) lake.cells.push_back(cell);
        }
        std::sort(lake.cells.begin(), lake.cells.end());
        lakes.push_back(std::move(lake));
        exits.push_back(exit);
    }
    return lakes;
}

/// The rivers and lakes of a ground with valleys: the water runs over the
/// valleys' own nodes, and the rivers along their floors.
Laid lay_along_valleys(const PlanetModels& models, const terrain::DeepTerrain& plain, const DeepRiverParams& params,
                       std::uint64_t seed, ProgressSpan progress) {
    const terrain::DeepValleys& valleys = *plain.valleys();
    ProgressStages stages(progress, 20.0);
    const ValleyWater water = run_down(*models.rivers, valleys, stages.next("deep rivers' drainage", 10.0));
    std::vector<Course> courses = courses_of(
        valleys.node_count(), [&](std::uint32_t k) { return water.ways.to[k]; },
        [&](std::uint32_t k) {
            return water.ways.to[k] != kNoNode && water.lake[k] == kNoNode && water.q[k] > 0.0f &&
                   static_cast<double>(water.q[k]) >= params.min_discharge_m3s;
        },
        [&](std::uint32_t k) { return static_cast<double>(water.q[k]); },
        [&](std::uint32_t k) { return valleys.node_direction(k); });
    Laid laid;
    (void)stages.next("deep lakes", 1.0);
    std::vector<std::uint32_t> exits;
    if (params.lakes) laid.lakes = lay_valley_lakes(water, valleys, exits);
    // The rivers that end in a lake, at its level.
    in_parallel(courses.size(), [&](std::size_t i) {
        const std::uint32_t end = valleys.node_at(courses[i].points.back());
        if (end == kNoNode || water.lake[end] == kNoNode || water.dry[end]) return;
        if (!std::binary_search(exits.begin(), exits.end(), water.lake[end])) return;
        const auto at = std::lower_bound(water.levels.begin(), water.levels.end(), std::pair{water.lake[end], -kInfinity});
        courses[i].ends_m = std::max(0.0, at->second);
    });
    // And those that flow into them: what is upstream is no lower.
    std::vector<char> known(courses.size(), 0);
    std::vector<std::size_t> way;
    for (std::size_t i = 0; i < courses.size(); ++i) {
        std::size_t c = i;
        for (way.clear(); !known[c] && courses[c].next >= 0; c = static_cast<std::size_t>(courses[c].next)) {
            way.push_back(c);
            known[c] = 1;
        }
        known[c] = 1;
        for (const std::size_t up : way) courses[up].ends_m = courses[c].ends_m;
    }
    // The ground between the nodes is their cubic B-spline: the same curve
    // through the courses' nodes runs along its floor, from the first to the
    // last of them.
    in_parallel(courses.size(), [&](std::size_t i) {
        Course& course = courses[i];
        const std::vector<Vec3>& nodes = course.points;
        const std::size_t last = nodes.size() - 1;
        const Vec3 before = nodes[0] * 2.0 - nodes[1];
        const Vec3 after = nodes[last] * 2.0 - nodes[last - 1];
        std::vector<Vec3> points{nodes[0]};
        std::vector<double> q{course.q[0]};
        for (std::size_t k = 0; k < last; ++k) {
            const Vec3& a = k == 0 ? before : nodes[k - 1];
            const Vec3& d = k + 1 == last ? after : nodes[k + 2];
            for (int j = 1; j <= kArcsPerNode; ++j) {
                const double t = static_cast<double>(j) / kArcsPerNode;
                const double u = 1.0 - t;
                const Vec3 p = a * (u * u * u) + nodes[k] * (4.0 - 6.0 * t * t + 3.0 * t * t * t) +
                               nodes[k + 1] * (4.0 - 6.0 * u * u + 3.0 * u * u * u) + d * (t * t * t);
                // The ends to the bit: the courses that meet there share them.
                points.push_back(k + 1 == last && j == kArcsPerNode ? nodes[last] : p.normalized());
                q.push_back(course.q[k] + (course.q[k + 1] - course.q[k]) * t);
            }
        }
        course.points = std::move(points);
        course.q = std::move(q);
    });
    Stretches stretches = sample_ground(courses, plain, params, seed, stages.next("deep rivers' courses", 9.0));
    laid.rivers = fall_downstream(std::move(stretches), params.shapes, plain.sea_radius());
    progress.report(1.0);
    return laid;
}

/// The rivers and lakes, laid out (see the header), each stage a share of
/// `progress` as long as it took on the Earth.
Laid lay(const PlanetModels& models, const terrain::DeepTerrain& plain, const DeepRiverParams& params,
         std::uint64_t seed, ProgressSpan progress) {
    if (plain.valleys()) return lay_along_valleys(models, plain, params, seed, progress);
    const surface::Rivers& rivers = *models.rivers;
    ProgressStages stages(progress, 19.4);
    const FineGrid fine = fine_grid(rivers, plain, params, stages.next("deep rivers' ground", 7.6));
    const surface::RiverParams& rp = rivers.params();
    (void)stages.next("deep rivers' drainage", 5.4);
    const surface::detail::Drainage drainage = surface::detail::drain(
        fine.graph, {.lake_min_depth_km = rp.lake_min_depth_m / 1000.0,
                     .min_discharge = params.min_discharge_m3s,
                     .min_basin_width = 0.0,
                     .steepest = true});
    Laid laid;
    std::vector<Course> courses = courses_of(
        fine.size(), [&](std::uint32_t c) { return drainage.receiver[c]; },
        [&](std::uint32_t c) { return drainage.kind[c] == surface::WaterKind::River; },
        [&](std::uint32_t c) { return drainage.discharge[c]; }, [&](std::uint32_t c) { return fine.centre(c); });
    Stretches stretches = sample_ground(courses, plain, params, seed, stages.next("deep rivers' courses", 6.0));
    courses = {};
    (void)stages.next("deep lakes", 0.4);
    laid.rivers = fall_downstream(std::move(stretches), params.shapes, plain.sea_radius());
    if (params.lakes) laid.lakes = lay_lakes(fine, drainage);
    progress.report(1.0);
    return laid;
}

// The cache. What the waters are laid from goes into its key: the rivers
// model column by column, the ground of the terrain at some places and its
// sea, the parameters, and kLayout, to be raised whenever lay() lays them
// otherwise. A file is the key, then the waters, all in the machine's own
// bytes (a cache is for the machine that made it).
constexpr std::uint64_t kLayout = 8;
constexpr char kMagic[] = "sphorex deep waters\n";

/// Directions spread evenly over the sphere (a Fibonacci lattice).
std::vector<Vec3> fibonacci_directions(int count) {
    std::vector<Vec3> out;
    for (int i = 0; i < count; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / count;
        const double r = std::sqrt(1.0 - z * z);
        const double a = 2.399963229728653 * i;
        out.push_back({r * std::cos(a), r * std::sin(a), z});
    }
    return out;
}

std::uint64_t key_of(const PlanetModels& models, const terrain::DeepTerrain& plain, const DeepRiverParams& p,
                     std::uint64_t seed) {
    detail::Fnv1a h;
    h.add(kLayout);
    h.add(seed);
    const surface::Rivers& rivers = *models.rivers;
    const std::vector<terrain::Column>& columns = rivers.planet().columns();
    h.add(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) {
        h.add(columns[c].surface.id.raw());
        h.add(static_cast<int>(rivers.kind(c)));
        h.add(rivers.receiver(c));
        h.add(rivers.discharge_m3s(c));
        h.add(rivers.lake_level_km(c));
        h.add(rivers.land_runoff_m(c));
        h.add(rivers.precipitation_m(c));
        h.add(rivers.potential_evaporation_m(c));
    }
    h.add(rivers.year_days());
    h.add(rivers.params().lake_min_depth_m);
    h.add(rivers.params().lake_evaporation_scale);
    h.add(plain.sea_radius());
    h.add(plain.params().sea_level_m);
    for (const Vec3& d : fibonacci_directions(256)) h.add(plain.elevation(d, 0));
    for (const double v : {p.min_discharge_m3s, p.width_coefficient, p.depth_coefficient, p.step_m, p.cell_km}) {
        h.add(v);
    }
    h.add(p.lakes);
    const terrain::DeepWaterParams& s = p.shapes;
    for (const double v : {s.meander_wavelength_m, s.meander_m, s.meander_gain, s.valley_m, s.wall_slope,
                           s.levee_m, s.shore_m, s.shore_slope, s.floodplain_widths, s.floodplain_slope,
                           s.meander_widths}) {
        h.add(v);
    }
    h.add(s.meander_octaves);
    return h.value();
}

template <class T>
void put(std::string& out, const T& v) {
    out.append(reinterpret_cast<const char*>(&v), sizeof v);
}

/// Reads values from a file's bytes; false once any is missing.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    template <class T>
    bool get(T& v) {
        if (data_.size() - at_ < sizeof v) return false;
        std::memcpy(&v, data_.data() + at_, sizeof v);
        at_ += sizeof v;
        return true;
    }
    [[nodiscard]] bool done() const { return at_ == data_.size(); }

private:
    std::string_view data_;
    std::size_t at_ = 0;
};

std::string encode(std::uint64_t key, const Laid& laid) {
    std::string out(kMagic);
    put(out, key);
    put(out, laid.rivers.size());
    for (const terrain::RiverStretch& r : laid.rivers) {
        for (const Vec3& v : {r.from, r.to}) {
            put(out, v.x);
            put(out, v.y);
            put(out, v.z);
        }
        put(out, r.width_m);
        put(out, r.depth_m);
        put(out, static_cast<std::uint8_t>(r.head));
        put(out, r.levels_m.size());
        for (const double l : r.levels_m) put(out, l);
    }
    put(out, laid.lakes.size());
    for (const terrain::LakeArea& l : laid.lakes) {
        put(out, l.depth);
        put(out, l.level_m);
        put(out, l.cells.size());
        for (const std::uint64_t c : l.cells) put(out, c);
    }
    return out;
}

/// The waters of a file, if it is one of the key.
std::optional<Laid> decode(std::string_view data, std::uint64_t key) {
    const std::string_view magic(kMagic);
    if (!data.starts_with(magic)) return std::nullopt;
    Reader in(data.substr(magic.size()));
    std::uint64_t found = 0;
    std::size_t count = 0;
    if (!in.get(found) || found != key || !in.get(count) || count > data.size()) return std::nullopt;
    Laid laid;
    laid.rivers.resize(count);
    for (terrain::RiverStretch& r : laid.rivers) {
        std::size_t levels = 0;
        std::uint8_t head = 0;
        if (!in.get(r.from.x) || !in.get(r.from.y) || !in.get(r.from.z) || !in.get(r.to.x) || !in.get(r.to.y) ||
            !in.get(r.to.z) || !in.get(r.width_m) || !in.get(r.depth_m) || !in.get(head) || head > 1 ||
            !in.get(levels) || levels > data.size()) {
            return std::nullopt;
        }
        r.head = head != 0;
        r.levels_m.resize(levels);
        for (double& l : r.levels_m) {
            if (!in.get(l)) return std::nullopt;
        }
    }
    if (!in.get(count) || count > data.size()) return std::nullopt;
    laid.lakes.resize(count);
    for (terrain::LakeArea& l : laid.lakes) {
        std::size_t cells = 0;
        if (!in.get(l.depth) || !in.get(l.level_m) || !in.get(cells) || cells > data.size()) return std::nullopt;
        l.cells.resize(cells);
        for (std::uint64_t& c : l.cells) {
            if (!in.get(c)) return std::nullopt;
        }
    }
    if (!in.done()) return std::nullopt;
    return laid;
}

}  // namespace

std::shared_ptr<const terrain::DeepWaters> deep_waters(const PlanetModels& models, const terrain::DeepTerrain& plain,
                                                       const DeepRiverParams& params,
                                                       const std::filesystem::path& cache, DeepWatersSource* source,
                                                       ProgressSpan progress) {
    require(models.rivers != nullptr, "the models have no rivers");
    require(params.min_discharge_m3s >= 0.0 && params.width_coefficient > 0.0 && params.depth_coefficient > 0.0,
            "invalid discharge or hydraulic geometry");
    require(params.step_m > 0.0, "step_m must be > 0");
    require(params.cell_km > 0.0, "cell_km must be > 0");
    const std::uint64_t seed = derive_seed(plain.params().tectonics.seed, 211);
    char name[96];
    std::snprintf(name, sizeof name, "rivers 4 of %g m3/s on cells of %g km", params.min_discharge_m3s,
                  params.cell_km);
    const auto make = [&](Laid laid) {
        return std::make_shared<const terrain::DeepWaters>(std::move(laid.rivers), std::move(laid.lakes),
                                                           plain.sea_radius(), params.shapes, seed, name);
    };
    if (source != nullptr) *source = DeepWatersSource::Laid;
    // Making the DeepWaters takes about a tenth of the time of laying them out.
    const ProgressSpan laying = progress.part(0.0, 0.9);
    const auto made = [&](Laid laid) {
        progress.stage("deep rivers' shapes");
        auto waters = make(std::move(laid));
        progress.report(1.0);
        return waters;
    };
    if (cache.empty()) return made(lay(models, plain, params, seed, laying));

    progress.stage("deep rivers' cache");
    const std::uint64_t key = key_of(models, plain, params, seed);
    char file[48];
    std::snprintf(file, sizeof file, "deep-waters-%016llx.bin", static_cast<unsigned long long>(key));
    const std::filesystem::path path = cache / file;
    if (const std::optional<std::string> data = detail::read_whole_file(path)) {
        if (std::optional<Laid> laid = decode(*data, key)) {
            try {
                auto waters = made(std::move(*laid));
                if (source != nullptr) *source = DeepWatersSource::Cache;
                return waters;
            } catch (const std::invalid_argument&) {
                // Not sound after all: laid again, and written over.
            }
        }
    }
    Laid laid = lay(models, plain, params, seed, laying);
    if (detail::write_whole_file(path, encode(key, laid)) && source != nullptr) *source = DeepWatersSource::LaidAndCached;
    return made(std::move(laid));
}

double deep_waters_cost(const PlanetConfig& config, const DeepRiverParams& params) {
    // The fine cells of the whole sphere, as refine_levels() makes them, of
    // which about a third are of land or by it: on the Earth's 25 million
    // cells of 4.5 km, 19 s.
    const double columns = 48.0 * std::ldexp(1.0, std::max(0, config.voxels.grid.depth));
    const double radius_km = config.tectonics.planet_radius_km;
    const double column_km2 = 4.0 * kPi * radius_km * radius_km / columns;
    const double levels = std::clamp(std::round(std::log2(column_km2 / (params.cell_km * params.cell_km))), 0.0,
                                     static_cast<double>(kMostLevels));
    return 0.78e-3 * columns * std::ldexp(1.0, static_cast<int>(levels));
}

}  // namespace sphorex::procgen
