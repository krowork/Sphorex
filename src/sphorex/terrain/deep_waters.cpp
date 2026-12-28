#include "sphorex/terrain/deep_waters.hpp"
#include "../detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <stdexcept>
#include <tuple>

namespace sphorex::terrain {

namespace {

constexpr detail::Require require{"DeepWaters"};

/// The ground next to the banks is raised this much over the water.
constexpr double kFreeboardM = 0.3;
/// Rivers are widened and deepened to cells up to this size (m) only: past
/// it, at coarse levels, they are as they are (else, with cells of
/// kilometres, they would be trenches kilometres deep).
constexpr double kWidestCellM = 64.0;
/// Levees only where the water stands this high over the sea: not out into it.
constexpr double kLeveeOverSeaM = 1.0;
/// A floodplain lies this many of its river's depths over its level, where
/// the river falls gently: the water spills over it only in floods.
constexpr double kFloodplainDepths = 0.5;
/// A river narrower than a coarse cell is this many cells wide to each side
/// of its middle: enough for a line of columns all of whose corners are well
/// within it, else its water would come and go along it.
constexpr double kCellsWide = 1.15;
/// A river swings from side to side over this many of its widths.
constexpr double kSwingWidths = 11.0;
/// Its swing is no more than this much of its floodplain.
constexpr double kSwingOfPlain = 0.4;
/// And its width goes this much up and down, over some three swings.
constexpr double kUneven = 0.2;
/// The bank inside a bend rises over up to this many widths, and any over the
/// least of them.
constexpr double kBeachWidths = 1.0;
constexpr double kLeastBeachWidths = 0.06;
/// Each bank wanders this much of the width in and out, over shorter waves.
constexpr double kRagged = 0.07;
/// How fast the rivers run in their middle (m/s), on the flat and in a gorge,
/// and the share of it by the banks.
constexpr double kFlatFlow = 0.6, kGorgeFlow = 2.5, kBankFlow = 0.4;

/// What is given at both ends of a stretch, at a share of the way.
template <class Ends>
double between_ends(const Ends& ends, double t) {
    return static_cast<double>(ends[0]) + (static_cast<double>(ends[1]) - static_cast<double>(ends[0])) * t;
}

/// Shifts the octaves of the warp apart, so they do not line up at the origin.
Vec3 octave_shift(int k) {
    return Vec3{17.31 * k + 3.7, -11.83 * k + 5.1, 7.97 * k - 2.3};
}

/// The parameters, field by field. They were once hashed as their bytes, as
/// laid out in memory: an int and 4 bytes of padding after it are added as
/// they were then (the padding as zeros), so the names (and the edits made
/// over them) stay the same.
void add_params(detail::Fnv1a& hash, const DeepWaterParams& p) {
    hash.add(p.meander_wavelength_m);
    hash.add(p.meander_m);
    hash.add(p.meander_octaves);
    hash.add(0);
    hash.add(p.meander_gain);
    hash.add(p.valley_m);
    hash.add(p.wall_slope);
    hash.add(p.levee_m);
    hash.add(p.shore_m);
    hash.add(p.shore_slope);
    // Without floodplains, the ground is as it was before they were made:
    // so is the name.
    if (p.floodplain_widths > 0.0) {
        hash.add(p.floodplain_widths);
        hash.add(p.floodplain_slope);
        if (p.meander_widths > 0.0) hash.add(p.meander_widths);
    }
}

bool is_unit(const Vec3& v) { return std::isfinite(v.x) && std::abs(v.length() - 1.0) < 1e-9; }

}  // namespace

DeepWaters::DeepWaters(std::vector<RiverStretch> rivers, std::vector<LakeArea> lakes, double radius_m,
                       const DeepWaterParams& params, std::uint64_t seed, const std::string& name)
    : rivers_(std::move(rivers)),
      lakes_(std::move(lakes)),
      radius_m_(radius_m),
      params_(params),
      wx_(seed ^ 0x5157a3d1ull),
      wy_(seed ^ 0x9e3779b9ull),
      wz_(seed ^ 0x7f4a7c15ull) {
    require(std::isfinite(radius_m) && radius_m > 0.0, "the radius must be positive");
    require(params.meander_wavelength_m > 0.0 && params.meander_m >= 0.0 && params.meander_octaves >= 0 &&
                params.meander_octaves <= 16 && params.meander_gain >= 0.0 && params.meander_gain < 1.0,
            "invalid meanders");
    for (int k = 0; k < params.meander_octaves; ++k) warp_shifts_.push_back(octave_shift(k));
    require(params.valley_m >= 0.0 && params.wall_slope > 0.0 && params.levee_m >= 0.0 && params.shore_m >= 0.0 &&
                params.shore_slope > 0.0 && params.floodplain_widths >= 0.0 && params.floodplain_slope > 0.0 &&
                params.meander_widths >= 0.0 && std::isfinite(params.meander_widths),
            "invalid banks, floodplains or shores");

    double amplitude = params.meander_m;
    double slope = 0.0;  // the most the warp stretches a length
    for (int k = 0; k < params.meander_octaves; ++k) {
        warp_bound_m_ += amplitude;
        slope += kNoiseSlope * amplitude / (params.meander_wavelength_m / std::ldexp(1.0, k));
        amplitude *= params.meander_gain;
    }
    require(slope < 1.0, "the meanders would fold the ground over itself");
    warp_bound_m_ *= std::sqrt(3.0) * kNoiseBound;

    for (const RiverStretch& r : rivers_) {
        arcs_.push_back(make_arc(r));
        caps_.push_back({(r.from + r.to).normalized(), 0.5 * arcs_.back().path.angle});
    }
    for (const LakeArea& area : lakes_) {
        Lake lake = make_lake(area);
        caps_.push_back(lake.cap);
        lake_indices_.push_back(make_lake_index(area, lake));
        lake_edges_.push_back(std::move(lake.edges));
    }
    find_floodplains();
    // The units: stretches that follow on from one another, a lake each.
    for (std::uint32_t i = 0; i < caps_.size();) {
        Unit unit{caps_[i], i, i + 1, i};
        if (i < rivers_.size()) {
            while (unit.end < rivers_.size() && unit.end - unit.first < kUnit &&
                   rivers_[unit.end].from == rivers_[unit.end - 1].to) {
                ++unit.end;
            }
            Vec3 sum{};
            for (std::uint32_t k = unit.first; k < unit.end; ++k) {
                sum = sum + caps_[k].centre;
                if (rivers_[k].width_m > rivers_[unit.widest].width_m) unit.widest = k;
                unit.floodplain_m = std::max(unit.floodplain_m, floodplain_m_[k]);
            }
            unit.cap.centre = sum.normalized();
            unit.cap.angle = 0.0;
            for (std::uint32_t k = unit.first; k < unit.end; ++k) {
                unit.cap.angle = std::max(unit.cap.angle, angle_between(unit.cap.centre, caps_[k].centre) + caps_[k].angle);
            }
            unit.cap.angle += 1e-12;
        }
        for (std::uint32_t k = unit.first; k < unit.end; ++k) unit.extent.add(extent_of(k));
        i = unit.end;
        units_.push_back(unit);
    }
    unit_of_.resize(caps_.size());
    for (std::uint32_t u = 0; u < units_.size(); ++u) {
        for (std::uint32_t i = units_[u].first; i < units_[u].end; ++i) unit_of_[i] = u;
    }
    build_indices();
    build_tree();

    char line[96];
    std::snprintf(line, sizeof line, " (%zu stretches, %zu lakes, %016llx)", rivers_.size(), lakes_.size(),
                  static_cast<unsigned long long>(hash(seed)));
    name_ = name + line;
}

DeepWaters::GreatArc DeepWaters::GreatArc::between(const Vec3& a, const Vec3& b) {
    GreatArc out;
    out.a = a;
    out.angle = angle_between(a, b);
    out.normal = a.cross(b).normalized();
    out.along = out.normal.cross(a);
    return out;
}

std::pair<double, double> DeepWaters::GreatArc::off(const Vec3& p) const {
    const double s = std::atan2(p.dot(along), p.dot(a));
    if (s < 0.0) return {angle_between(p, a), 0.0};
    if (s > angle) {
        const Vec3 b = a * std::cos(angle) + along * std::sin(angle);
        return {angle_between(p, b), angle};
    }
    return {std::abs(std::asin(std::clamp(p.dot(normal), -1.0, 1.0))), s};
}

DeepWaters::Arc DeepWaters::make_arc(const RiverStretch& r) {
    require(is_unit(r.from) && is_unit(r.to), "a stretch's ends must be unit directions");
    require(std::isfinite(r.width_m) && r.width_m > 0.0 && std::isfinite(r.depth_m) && r.depth_m > 0.0,
            "a stretch must have a width and a depth");
    require(r.levels_m.size() >= 2, "a stretch needs two levels or more");
    Arc arc;
    arc.path = GreatArc::between(r.from, r.to);
    require(arc.path.angle > 0.0 && arc.path.angle < 0.5,
            "a stretch's ends must be apart, and less than half a radian");
    for (std::size_t k = 0; k < r.levels_m.size(); ++k) {
        const double level = r.levels_m[k];
        require(std::isfinite(level), "a level must be finite");
        if (k % kBlock == 0) arc.blocks.emplace_back(level, level);
        arc.blocks.back().first = std::min(arc.blocks.back().first, level);
        arc.blocks.back().second = std::max(arc.blocks.back().second, level);
    }
    return arc;
}

DeepWaters::Lake DeepWaters::make_lake(const LakeArea& area) {
    require(area.depth >= 0 && area.depth <= CellId::kMaxDepth, "a lake's depth is out of range");
    require(!area.cells.empty() && std::is_sorted(area.cells.begin(), area.cells.end()) &&
                std::adjacent_find(area.cells.begin(), area.cells.end()) == area.cells.end(),
            "a lake's cells must be some, sorted and apart");
    require(std::isfinite(area.level_m), "a lake's level must be finite");
    const auto id = [&](std::uint64_t i) { return surface_cell_id(static_cast<std::size_t>(i), area.depth); };
    Vec3 sum{};
    std::vector<SphericalTri> tris;
    for (const std::uint64_t i : area.cells) {
        const SphericalTri t = surface_triangle(id(i));
        sum = sum + t.a + t.b + t.c;
        tris.push_back(t);
    }
    Lake lake{{sum.normalized(), 0.0}, {}, {}};
    for (std::size_t k = 0; k < area.cells.size(); ++k) {
        const SphericalTri& t = tris[k];
        for (const Vec3& v : {t.a, t.b, t.c}) {
            lake.cap.angle = std::max(lake.cap.angle, angle_between(lake.cap.centre, v));
        }
        // Its edges to triangles out of the lake.
        const std::array<CellId, 3> across = edge_neighbors(id(area.cells[k]));
        for (int e = 0; e < 3; ++e) {
            const std::uint64_t other = surface_index(across[static_cast<std::size_t>(e)]);
            if (std::binary_search(area.cells.begin(), area.cells.end(), other)) continue;
            const auto [a, b] = t.edge(e);
            lake.edges.push_back(GreatArc::between(a, b));
            lake.edge_cells.push_back(area.cells[k]);
        }
    }
    return lake;
}

DeepWaters::LakeIndex DeepWaters::make_lake_index(const LakeArea& area, const Lake& lake) const {
    // The margin the shapes need: as far as a shore reaches, for the largest
    // cells it is widened for.
    LakeIndex index;
    index.margin = (params_.shore_m + kWidestCellM) / radius_m_;
    // Triangles that do not share a vertex are a quarter of a leg apart at
    // least: the finest, from the lake's own, whose legs are four margins long.
    const auto leg = [](int depth) {
        return std::sqrt(2.0 * 4.0 * kPi / static_cast<double>(std::size_t{48} << depth));
    };
    index.depth = area.depth;
    while (index.depth > 0 && leg(index.depth) < 4.0 * index.margin) --index.depth;
    if (leg(index.depth) < 4.0 * index.margin) {
        index.depth = -1;  // none: every edge is looked at
        return index;
    }
    const int up = area.depth - index.depth;
    // The triangles that share a vertex with one: around each of its
    // vertices, those across the edges of the ones found so far that have it.
    const auto around = [&](std::uint64_t triangle) {
        const CellId id = surface_cell_id(static_cast<std::size_t>(triangle), index.depth);
        const SphericalTri t = surface_triangle(id);
        std::vector<std::uint64_t> out{triangle};
        for (const Vec3& v : {t.a, t.b, t.c}) {
            std::vector<CellId> stack{id};
            std::vector<CellId> seen{id};
            while (!stack.empty()) {
                const CellId c = stack.back();
                stack.pop_back();
                for (const CellId n : edge_neighbors(c)) {
                    if (std::find(seen.begin(), seen.end(), n) != seen.end()) continue;
                    seen.push_back(n);
                    const SphericalTri nt = surface_triangle(n);
                    if ((nt.a - v).length() > 1e-9 && (nt.b - v).length() > 1e-9 && (nt.c - v).length() > 1e-9) continue;
                    stack.push_back(n);
                    out.push_back(surface_index(n));
                }
            }
        }
        return out;
    };
    std::vector<std::pair<std::uint64_t, std::uint32_t>> own;  // (triangle, edge)
    for (std::size_t e = 0; e < lake.edges.size(); ++e) {
        own.emplace_back(lake.edge_cells[e] >> up, static_cast<std::uint32_t>(e));
    }
    std::sort(own.begin(), own.end());
    std::vector<std::pair<std::uint64_t, std::uint32_t>> all;
    for (std::size_t i = 0; i < own.size();) {
        std::size_t j = i;
        while (j < own.size() && own[j].first == own[i].first) ++j;
        const SphericalTri tri = surface_triangle(surface_cell_id(static_cast<std::size_t>(own[i].first), index.depth));
        Cap group{tri.vertex_centroid().normalized(), 0.0};
        for (const Vec3& v : {tri.a, tri.b, tri.c}) group.angle = std::max(group.angle, angle_between(group.centre, v));
        index.groups.push_back(group);
        index.group_first.push_back(static_cast<std::uint32_t>(index.group_edges.size()));
        for (std::size_t k = i; k < j; ++k) index.group_edges.push_back(own[k].second);
        for (const std::uint64_t t : around(own[i].first)) {
            for (std::size_t k = i; k < j; ++k) all.emplace_back(t, own[k].second);
        }
        i = j;
    }
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    for (const auto& [t, e] : all) {
        if (index.triangles.empty() || index.triangles.back() != t) {
            index.triangles.push_back(t);
            index.first.push_back(static_cast<std::uint32_t>(index.edges.size()));
        }
        index.edges.push_back(e);
    }
    index.first.push_back(static_cast<std::uint32_t>(index.edges.size()));
    index.group_first.push_back(static_cast<std::uint32_t>(index.group_edges.size()));
    for (std::size_t i = 0; i < area.cells.size();) {  // sorted: a triangle's cells in a row
        std::size_t j = i;
        while (j < area.cells.size() && (area.cells[j] >> up) == (area.cells[i] >> up)) ++j;
        if (j - i == std::size_t{1} << up) index.full.push_back(area.cells[i] >> up);
        i = j;
    }
    return index;
}

void DeepWaters::build_indices() {
    // Coarsest first. A triangle's waters are those that may reach within the
    // margin of any of its points: looked for among those of the triangle of
    // a coarser index that holds it, if that one's cap holds its own (and
    // its cells are no smaller), else among them all. The same waters, in
    // the same order, as near() over them all would give.
    constexpr std::array<std::tuple<int, double, double>, 5> kIndices{
        std::tuple{2, 600'000.0, 16'384.0}, std::tuple{4, 150'000.0, 1'024.0}, std::tuple{6, 30'000.0, 64.0},
        std::tuple{8, 8'000.0, 16.0}, std::tuple{10, 2'000.0, 4.0}};
    std::vector<Index> built;
    std::vector<std::vector<Cap>> caps;  // of the triangles of each, with its margin
    for (const auto& [depth, margin, cell] : kIndices) {
        const std::size_t count = std::size_t{48} << depth;
        Index index{depth, margin, cell, std::vector<std::vector<std::uint32_t>>(count)};
        std::vector<Cap> own(count);
        detail::in_parallel(count, [&](const detail::Part& part) {
            for (std::size_t c = part.first(); c < part.last(); ++c) {
                const SphericalTri t = surface_triangle(surface_cell_id(c, depth));
                Cap cap{t.vertex_centroid().normalized(), 0.0};
                for (const Vec3& v : {t.a, t.b, t.c}) cap.angle = std::max(cap.angle, angle_between(cap.centre, v));
                cap.angle += margin / radius_m_;
                own[c] = cap;
                const std::vector<std::uint32_t>* among = nullptr;
                for (std::size_t k = built.size(); k-- > 0 && among == nullptr;) {
                    const std::size_t up = c >> (depth - built[k].depth);
                    const Cap& outer = caps[k][up];
                    if (cell <= built[k].cell_m && angle_between(outer.centre, cap.centre) + cap.angle <= outer.angle) {
                        among = &built[k].waters[up];
                    }
                }
                units_near(cap.centre, cap.angle, cell, among, index.waters[c]);
            }
        });
        built.push_back(std::move(index));
        caps.push_back(std::move(own));
    }
    // The finest first, as near() takes them.
    indices_.assign(std::make_move_iterator(built.rbegin()), std::make_move_iterator(built.rend()));
}

void DeepWaters::build_tree() {
    // The units in the order of the tiling's triangles their middles lie in,
    // where those one after the other are near, in groups; then the groups in
    // groups, up to a single one.
    constexpr int kDepth = 12;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> order(units_.size());
    for (std::uint32_t u = 0; u < units_.size(); ++u) {
        order[u] = {surface_index(locate_surface(units_[u].cap.centre, kDepth)), u};
    }
    std::sort(order.begin(), order.end());
    const auto group = [&](std::uint32_t first, std::uint32_t end, bool leaf, const auto& member) {
        Node node{{}, first, end, leaf};
        Vec3 sum{};
        for (std::uint32_t k = first; k < end; ++k) sum = sum + member(k).cap.centre;
        // (Where they lie all around, any middle does.)
        node.cap.centre = sum.length() > 1e-6 ? sum.normalized() : member(first).cap.centre;
        for (std::uint32_t k = first; k < end; ++k) {
            const auto& m = member(k);
            node.cap.angle = std::max(node.cap.angle, angle_between(node.cap.centre, m.cap.centre) + m.cap.angle);
            node.extent.add(m.extent);
        }
        node.cap.angle += 1e-12;
        return node;
    };
    const auto count = static_cast<std::uint32_t>(units_.size());
    for (const auto& [triangle, u] : order) tree_units_.push_back(u);
    for (std::uint32_t k = 0; k < count; k += kGroup) {
        const auto unit = [&](std::uint32_t n) -> const Unit& { return units_[tree_units_[n]]; };
        Node node = group(k, std::min(k + kGroup, count), true, unit);
        for (std::uint32_t n = node.first; n < node.end; ++n) {
            const Unit& of = unit(n);
            if (of.first >= rivers_.size()) continue;
            node.width_m = std::max(node.width_m, rivers_[of.widest].width_m);
            node.floodplain_m = std::max(node.floodplain_m, of.floodplain_m);
        }
        tree_.push_back(node);
    }
    for (std::uint32_t first = 0; tree_.size() - first > 1;) {
        const auto end = static_cast<std::uint32_t>(tree_.size());
        for (std::uint32_t k = first; k < end; k += kGroup) {
            Node node = group(k, std::min(k + kGroup, end), false,
                              [&](std::uint32_t n) -> const Node& { return tree_[n]; });
            for (std::uint32_t n = node.first; n < node.end; ++n) {
                node.width_m = std::max(node.width_m, tree_[n].width_m);
                node.floodplain_m = std::max(node.floodplain_m, tree_[n].floodplain_m);
            }
            tree_.push_back(node);
        }
        first = end;
    }
}

std::uint64_t DeepWaters::hash(std::uint64_t seed) const {
    detail::Fnv1a hash;
    hash.add(radius_m_);
    add_params(hash, params_);
    hash.add(&seed, sizeof seed);
    for (const RiverStretch& r : rivers_) {
        hash.add(r.from);
        hash.add(r.to);
        hash.add(r.width_m);
        hash.add(r.depth_m);
        for (const double level : r.levels_m) hash.add(level);
        if (r.head) hash.add(std::uint8_t{1});  // the waters of before alike
    }
    for (const LakeArea& lake : lakes_) {
        hash.add(lake.level_m);
        hash.add(lake.depth);
        hash.add(lake.cells.data(), lake.cells.size() * sizeof(std::uint64_t));
    }
    return hash.value();
}

Vec3 DeepWaters::warp(const Vec3& dir) const { return warp_with(dir, nullptr); }

Vec3 DeepWaters::warp(const Vec3& dir, WarpCells& cells) const { return warp_with(dir, &cells); }

Vec3 DeepWaters::warp_with(const Vec3& dir, WarpCells* cells) const {
    // The three noises of all the octaves at once, then their sum.
    std::array<Vec3, 16> noise;  // meander_octaves at most
    octaves3(wx_, wy_, wz_, dir, radius_m_ / params_.meander_wavelength_m, 2.0, warp_shifts_, noise, cells);
    Vec3 w{};
    double amplitude = params_.meander_m;
    for (std::size_t k = 0; k < warp_shifts_.size(); ++k) {
        w = w + noise[k] * amplitude;
        amplitude *= params_.meander_gain;
    }
    w = w - dir * w.dot(dir);  // along the ground
    return (dir + w * (1.0 / radius_m_)).normalized();
}

Vec3 DeepWaters::unwarp(const Vec3& dir) const {
    // The warp moves points less than it moves them apart, so this comes
    // nearer at each step.
    Vec3 p = dir;
    for (int i = 0; i < 60; ++i) {
        const Vec3 next = (dir - (warp(p) - p)).normalized();
        const double step = angle_between(next, p) * radius_m_;
        p = next;
        if (step < 1e-3) break;
    }
    return p;
}

double DeepWaters::half_width(const RiverStretch& r, double cell_m) const { return half_width(r.width_m, cell_m); }

double DeepWaters::half_width(double width_m, double cell_m) { return std::max(0.5 * width_m, kCellsWide * cell_m); }

double DeepWaters::bed_depth(const RiverStretch& r, double cell_m) { return bed_depth(r.depth_m, cell_m); }

double DeepWaters::bed_depth(double depth_m, double cell_m) { return std::max(depth_m, 2.0 * cell_m); }

double DeepWaters::level_at(std::uint32_t i, double s) const {
    const std::vector<double>& levels = rivers_[i].levels_m;
    const double t = s / arcs_[i].path.angle * static_cast<double>(levels.size() - 1);
    const std::size_t k = std::min(static_cast<std::size_t>(t), levels.size() - 2);
    const double f = t - static_cast<double>(k);
    return levels[k] + (levels[k + 1] - levels[k]) * f;
}

std::pair<double, double> DeepWaters::levels_between(std::uint32_t i, std::size_t first, std::size_t end) const {
    const std::vector<double>& levels = rivers_[i].levels_m;
    const Arc& arc = arcs_[i];
    double least = std::numeric_limits<double>::infinity();
    double most = -least;
    std::size_t k = first;
    while (k < end) {
        if (k % kBlock == 0 && k + kBlock <= end) {  // a whole block at once
            least = std::min(least, arc.blocks[k / kBlock].first);
            most = std::max(most, arc.blocks[k / kBlock].second);
            k += kBlock;
        } else {
            least = std::min(least, levels[k]);
            most = std::max(most, levels[k]);
            ++k;
        }
    }
    return {least, most};
}

double DeepWaters::river_reach_m(double width_m, double floodplain_m, double cell_m) const {
    const double hw = half_width(width_m * (params_.meander_widths > 0.0 ? 1.0 + kUneven + 2.0 * kRagged : 1.0), cell_m);
    return hw + std::max(floodplain_m + params_.valley_m + 2.0 * hw, params_.levee_m + cell_m);
}

double DeepWaters::reach_m(std::uint32_t i, double cell_m) const {
    if (i < rivers_.size()) return river_reach_m(rivers_[i].width_m, floodplain_m_[i], cell_m);
    return params_.shore_m + cell_m;
}

double DeepWaters::unit_reach_m(std::uint32_t u, double cell_m) const {
    const Unit& unit = units_[u];
    // As wide as the widest, with the widest floodplain: none reaches farther.
    if (unit.first < rivers_.size()) return river_reach_m(rivers_[unit.widest].width_m, unit.floodplain_m, cell_m);
    return reach_m(unit.first, cell_m);
}

void DeepWaters::find_floodplains() {
    // Each stretch's fall, over its length, and those it meets at its ends:
    // the one it flows into, and the widest flowing into it.
    const std::size_t n = rivers_.size();
    std::vector<double> fall(n);
    for (std::size_t i = 0; i < n; ++i) {
        const RiverStretch& r = rivers_[i];
        const double length = std::max(arcs_[i].path.angle * radius_m_, 1.0);
        fall[i] = std::max(0.0, r.levels_m.front() - r.levels_m.back()) / length;
    }
    using Key = std::array<double, 3>;
    const auto key = [](const Vec3& v) { return Key{v.x, v.y, v.z}; };
    std::vector<std::pair<Key, std::uint32_t>> starts(n);
    for (std::uint32_t i = 0; i < n; ++i) starts[i] = {key(rivers_[i].from), i};
    std::sort(starts.begin(), starts.end());
    constexpr auto kNone = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> next(n, kNone), up(n, kNone), inflows(n, 0);
    for (std::uint32_t i = 0; i < n; ++i) {
        const Key to = key(rivers_[i].to);
        const auto it = std::lower_bound(starts.begin(), starts.end(), std::pair{to, std::uint32_t{0}});
        if (it == starts.end() || it->first != to) continue;
        next[i] = it->second;
        ++inflows[it->second];
        std::uint32_t& u = up[it->second];
        if (u == kNone || rivers_[i].width_m > rivers_[u].width_m) u = i;
    }
    // Without floodplains, none of them is gentle: the walls rise from the
    // banks, as before there were any.
    const bool plains = params_.floodplain_widths > 0.0;
    const auto gentle = [&](double f) { return plains ? 1.0 / (1.0 + f / params_.floodplain_slope) : 0.0; };
    gentle_.resize(n);
    floodplain_m_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double from = up[i] == kNone ? fall[i] : 0.5 * (fall[i] + fall[up[i]]);
        const double to = next[i] == kNone ? fall[i] : 0.5 * (fall[i] + fall[next[i]]);
        gentle_[i] = {gentle(from), gentle(to)};
        floodplain_m_[i] = params_.floodplain_widths * rivers_[i].width_m * std::max(gentle_[i][0], gentle_[i][1]);
    }
    // Rivers wind within their floodplains.
    if (params_.meander_widths > 0.0 && plains) find_bends(next, up, inflows);
}

void DeepWaters::find_bends(const std::vector<std::uint32_t>& next, const std::vector<std::uint32_t>& up,
                            const std::vector<std::uint32_t>& inflows) {
    constexpr auto kNone = std::numeric_limits<std::uint32_t>::max();
    const std::size_t n = rivers_.size();
    // The way along each arc at its ends.
    const auto way_at_end = [&](std::size_t i) { return arcs_[i].path.normal.cross(rivers_[i].to); };
    const auto goes_on = [&](std::size_t i) { return next[i] != kNone && up[next[i]] == i; };
    // Evenly in [0, 1), from the place alone.
    const auto chance = [](const Vec3& v) {
        detail::Fnv1a h;
        h.add(v);
        return static_cast<double>(mix64(h.value()) >> 11) * 0x1p-53;
    };
    const double widths = std::min(params_.meander_widths, kSwingOfPlain * params_.floodplain_widths);
    bends_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        Bend& b = bends_[i];
        b.from = arcs_[i].path.along;
        b.to = way_at_end(i);
        b.goes_on_from = up[i] != kNone;
        b.goes_on_to = goes_on(i);
        if (b.goes_on_from) b.from = (b.from + way_at_end(up[i])).normalized();
        if (b.goes_on_to) b.to = (b.to + arcs_[next[i]].path.along).normalized();
        const auto swing_at = [&](const Vec3& at, std::size_t down, double gentle) {
            // On its arc where others join it.
            if (inflows[down] > 1) return 0.0;
            const double width = 0.5 * (rivers_[up[down]].width_m + rivers_[down].width_m);
            return widths * width * gentle * (0.25 + 0.75 * chance(at));
        };
        if (b.goes_on_from) {
            b.swing[0] = static_cast<float>(swing_at(rivers_[i].from, i, gentle_[i][0]));
            b.uneven[0] = inflows[i] > 1 ? 0.0f : static_cast<float>(kUneven);
        }
        if (b.goes_on_to) {
            b.swing[1] = static_cast<float>(swing_at(rivers_[i].to, next[i], gentle_[i][1]));
            b.uneven[1] = inflows[next[i]] > 1 ? 0.0f : static_cast<float>(kUneven);
        }
    }
    // The phases, down each river from where it begins.
    for (std::size_t first = 0; first < n; ++first) {
        if (bends_[first].goes_on_from) continue;
        double phase = 2.0 * std::numbers::pi * chance(rivers_[first].from);
        for (std::size_t i = first;; i = next[i]) {
            const double waves = arcs_[i].path.angle * radius_m_ / (kSwingWidths * rivers_[i].width_m);
            bends_[i].phase[0] = phase;
            phase += 2.0 * std::numbers::pi * waves * (0.55 + 0.9 * chance(rivers_[i].to));
            bends_[i].phase[1] = phase;
            if (!goes_on(i)) break;
        }
    }
    const auto rate = [&](std::size_t i) {
        return static_cast<float>((bends_[i].phase[1] - bends_[i].phase[0]) / (arcs_[i].path.angle * radius_m_));
    };
    for (std::size_t i = 0; i < n; ++i) {
        bends_[i].rate[0] = bends_[i].goes_on_from ? 0.5f * (rate(i) + rate(up[i])) : rate(i);
        bends_[i].rate[1] = bends_[i].goes_on_to ? 0.5f * (rate(i) + rate(next[i])) : rate(i);
    }
}

DeepWaters::Course DeepWaters::course(std::uint32_t i, const Vec3& p, double after, double before) const {
    const Bend& b = bends_[i];
    Course out;
    out.t = after / (after + before);
    out.phase = between_ends(b.phase, out.t);
    out.swing = between_ends(b.swing, out.t);
    const double side = std::asin(std::clamp(p.dot(arcs_[i].path.normal), -1.0, 1.0)) * radius_m_;
    out.from_middle = side - out.swing * std::sin(out.phase);
    return out;
}

double DeepWaters::aside(std::uint32_t i, const Vec3& p) const {
    if (!bends_.empty() && (bends_[i].goes_on_from || bends_[i].goes_on_to)) {
        return course(i, p, p.dot(bends_[i].from), -p.dot(bends_[i].to)).from_middle;
    }
    return std::asin(std::clamp(p.dot(arcs_[i].path.normal), -1.0, 1.0)) * radius_m_;
}

DeepWaters::Across DeepWaters::across(std::uint32_t i, const Vec3& p, double x, double s) const {
    const GreatArc& path = arcs_[i].path;
    Across out{true, x, s / path.angle, 1.0};
    if (bends_.empty()) return out;
    const Bend& b = bends_[i];
    if (!b.goes_on_from && !b.goes_on_to) return out;
    const double after = p.dot(b.from);
    const double before = -p.dot(b.to);
    if ((b.goes_on_from && after < 0.0) || (b.goes_on_to && before < 0.0)) {
        out.within = false;
        return out;
    }
    if (after <= 0.0 || before <= 0.0) return out;  // past an end that no other goes on from
    // From one bisector to the other evenly, so what is given along the arcs
    // is the same on both sides of each.
    const auto [t, swing, phase, from_middle] = course(i, p, after, before);
    const auto between = [t = t](const auto& ends) { return between_ends(ends, t); };
    // As far from the winding course as from the line along it there.
    const double lean = swing * std::cos(phase) * between(b.rate);
    out.x = std::abs(from_middle) / std::sqrt(1.0 + lean * lean);
    out.t = t;
    // The two banks each by its own waves, alike where they meet in the
    // middle: there the bed is as deep whatever the width.
    const double shift = from_middle < 0.0 ? 2.1 : 0.0;
    const double ragged = std::sin(5.3 * phase + shift) + std::sin(8.7 * phase + 2.0 * shift);
    const double inside = std::max(0.0, from_middle < 0.0 ? std::sin(phase) : -std::sin(phase));
    out.beach = between(b.uneven) / kUneven * kLeastBeachWidths +
                kBeachWidths * inside * std::min(1.0, swing / rivers_[i].width_m);
    out.wide = 1.0 + between(b.uneven) * (std::sin(0.37 * phase) + kRagged / kUneven * ragged);
    return out;
}

double DeepWaters::gentle_at(std::uint32_t i, double s) const {
    const double t = std::clamp(s / arcs_[i].path.angle, 0.0, 1.0);
    return gentle_[i][0] + (gentle_[i][1] - gentle_[i][0]) * t;
}

std::pair<double, bool> DeepWaters::from_lake(std::size_t lake, const Vec3& p, double limit) const {
    double x = std::numeric_limits<double>::infinity();
    const std::vector<GreatArc>& edges = lake_edges_[lake];
    const LakeIndex& index = lake_indices_[lake];
    // Its triangle, and whether any edge is near it.
    std::uint64_t t = 0;
    bool edged = true;
    auto it = index.triangles.end();
    if (index.depth >= 0) {
        t = surface_index(locate_surface(p, index.depth));
        it = std::lower_bound(index.triangles.begin(), index.triangles.end(), t);
        edged = it != index.triangles.end() && *it == t;
    }
    if (index.depth >= 0 && limit <= index.margin) {
        // Only the edges near its triangle: any nearer than the margin is.
        if (edged) {
            const auto k = static_cast<std::size_t>(it - index.triangles.begin());
            for (std::uint32_t n = index.first[k]; n < index.first[k + 1]; ++n) {
                x = std::min(x, edges[index.edges[n]].off(p).first);
            }
        }
    } else if (index.depth >= 0) {
        // The edges of the triangles that may be within the limit: the others
        // are farther than it.
        for (std::size_t k = 0; k < index.groups.size(); ++k) {
            const Cap& group = index.groups[k];
            const double most = group.angle + std::min(limit, x);
            const Vec3 d = p - group.centre;
            if (d.dot(d) > most * most || angle_between(p, group.centre) > most) continue;
            for (std::uint32_t n = index.group_first[k]; n < index.group_first[k + 1]; ++n) {
                x = std::min(x, edges[index.group_edges[n]].off(p).first);
            }
        }
    } else {
        for (const GreatArc& e : edges) x = std::min(x, e.off(p).first);
    }
    if (!edged) return {x, std::binary_search(index.full.begin(), index.full.end(), t)};
    const LakeArea& area = lakes_[lake];
    return {x, std::binary_search(area.cells.begin(), area.cells.end(), surface_index(locate_surface(p, area.depth)))};
}

const std::vector<std::uint32_t>* DeepWaters::indexed(const Vec3& centre, double angle, double cell_m) const {
    // A cap no wider than an index's margin, of cells no larger than its:
    // only the waters under its middle's triangle may reach it (as they reach
    // more with larger cells). The finest such index.
    const double cell = std::min(cell_m, kWidestCellM);
    for (const Index& index : indices_) {
        if (cell <= index.cell_m && angle * radius_m_ <= index.margin_m) {
            return &index.waters[surface_index(locate_surface(centre, index.depth))];
        }
    }
    return nullptr;
}

void DeepWaters::near(const Vec3& centre, double angle, double cell_m, std::vector<std::uint32_t>& out) const {
    near_among(centre, angle, cell_m, indexed(centre, angle, cell_m), out);
}

bool DeepWaters::unit_reaches(std::uint32_t u, const Vec3& centre, double angle, double cell_m) const {
    const Unit& unit = units_[u];
    const double most = unit.cap.angle + angle + (unit_reach_m(u, cell_m) + warp_bound_m_) / radius_m_ + 1e-9;
    // The chord is no longer than the angle: past the reach, so is it.
    const Vec3 d = centre - unit.cap.centre;
    return d.dot(d) <= most * most && angle_between(centre, unit.cap.centre) <= most;
}

void DeepWaters::units_near(const Vec3& centre, double angle, double cell_m, const std::vector<std::uint32_t>* among,
                            std::vector<std::uint32_t>& out) const {
    cell_m = std::min(cell_m, kWidestCellM);
    const std::size_t count = among ? among->size() : units_.size();
    for (std::size_t n = 0; n < count; ++n) {
        const std::uint32_t u = among ? (*among)[n] : static_cast<std::uint32_t>(n);
        if (unit_reaches(u, centre, angle, cell_m)) out.push_back(u);
    }
}

void DeepWaters::near_among(const Vec3& centre, double angle, double cell_m, const std::vector<std::uint32_t>* among,
                            std::vector<std::uint32_t>& out) const {
    cell_m = std::min(cell_m, kWidestCellM);
    const std::size_t count = among ? among->size() : units_.size();
    for (std::size_t n = 0; n < count; ++n) {
        const std::uint32_t u = among ? (*among)[n] : static_cast<std::uint32_t>(n);
        if (!unit_reaches(u, centre, angle, cell_m)) continue;
        for (std::uint32_t i = units_[u].first; i < units_[u].end; ++i) {
            if (water_reaches(i, centre, angle, cell_m)) out.push_back(i);
        }
    }
}

bool DeepWaters::water_reaches(std::uint32_t i, const Vec3& centre, double angle, double cell_m) const {
    const double reach = angle + (reach_m(i, cell_m) + warp_bound_m_) / radius_m_ + 1e-9;
    const double most = caps_[i].angle + reach;
    const Vec3 d = centre - caps_[i].centre;
    if (d.dot(d) > most * most || angle_between(centre, caps_[i].centre) > most) return false;
    if (i < rivers_.size()) return arcs_[i].path.off(centre).first <= reach;
    // Near its edges, or within it (and then the warp cannot take a point of
    // the cap out of it).
    const auto [x, inside] = from_lake(i - rivers_.size(), centre, reach);
    return x <= reach || inside;
}

DeepWaters::Shape DeepWaters::shape(const Vec3& dir, double ground_m, double cell_m,
                                    std::span<const std::uint32_t> near, WarpCells* cells,
                                    double layers_from_m) const {
    // A river's bed lies under the top of the cells its water fills, not
    // under its level: the water falls in steps of a cell, and a bed that
    // fell evenly under it would lie deeper down each step, its shallows by
    // the banks wide at its head and gone at its foot, in curves across the
    // river and teeth along its banks. Under the steps, every one is alike.
    const double step = std::isfinite(layers_from_m) && cell_m <= kWidestCellM ? cell_m : 0.0;
    const auto top_of = [&](double level) {
        return step > 0.0 ? layers_from_m + std::floor((level - layers_from_m) / step) * step : level;
    };
    const double damp_share = std::min(1.0, kDampM / cell_m);
    cell_m = std::min(cell_m, kWidestCellM);
    Shape out{ground_m};
    // The nearest water's edge (of a river as it is, not as wide as a coarse
    // cell makes it), its level, and how much of its water a head has.
    double bank_m = kDampM, bank_level = 0.0, bank_grown = 0.0;
    const auto bank = [&](double x, double level, double grown) {
        if (x < bank_m) std::tie(bank_m, bank_level, bank_grown) = std::tuple{x, level, grown};
    };
    // Nothing to do unless one of them reaches the place, wherever the warp
    // takes it (lakes always looked at).
    // A river whose cap is farther from a point than the river reaches is
    // not looked at: the chord to its middle is no longer than the angle, so
    // no trigonometry tells it.
    const auto beyond = [&](std::uint32_t i, const Vec3& q, double reach) {
        const double angle = caps_[i].angle + reach / radius_m_ + 1e-9;
        const Vec3 d = q - caps_[i].centre;
        return d.dot(d) > angle * angle;
    };
    // So is a unit of them, and all of its stretches in `near` (which come
    // one after the other) with it.
    const auto unit_beyond = [&](std::uint32_t i, const Vec3& q, double warp) {
        const Unit& unit = units_[unit_of_[i]];
        const double angle = unit.cap.angle + (unit_reach_m(unit_of_[i], cell_m) + warp) / radius_m_ + 1e-9;
        const Vec3 d = q - unit.cap.centre;
        return d.dot(d) > angle * angle;
    };
    const auto skip_unit = [&](std::size_t n) {
        const std::uint32_t u = unit_of_[near[n]];
        while (n < near.size() && unit_of_[near[n]] == u) ++n;
        return n;
    };
    bool reached = false;
    for (std::size_t n = 0; n < near.size() && !reached;) {
        const std::uint32_t i = near[n];
        if (i >= rivers_.size()) {
            reached = true;
        } else if (unit_beyond(i, dir, warp_bound_m_)) {
            n = skip_unit(n);
        } else {
            const double reach = reach_m(i, cell_m) + warp_bound_m_;
            reached = !beyond(i, dir, reach) && arcs_[i].path.off(dir).first * radius_m_ <= reach;
            ++n;
        }
    }
    if (!reached) return out;
    const Vec3 p = warp_with(dir, cells);
    double raised = ground_m;
    double levees = ground_m;  // what holds the rivers' water
    // The least of it that a lower river near leaves, out of all beds.
    double held = -std::numeric_limits<double>::infinity();
    bool in_bed = false;
    double cut = std::numeric_limits<double>::infinity();
    // The water past a stretch's ends, within its width of them (a half disc
    // around each), takes their level only where no stretch runs by: else
    // the next stretch, a little lower, would begin under a half disc of the
    // water of the end of the one before, and its cells, filled to a level
    // a cell higher there, in a curve across the river.
    double past_ends = -std::numeric_limits<double>::infinity();
    bool in_lake = false;
    for (std::size_t n = 0; n < near.size(); ++n) {
        const std::uint32_t i = near[n];
        if (i < rivers_.size()) {
            if (unit_beyond(i, p, 0.0)) {
                n = skip_unit(n) - 1;
                continue;
            }
            const RiverStretch& r = rivers_[i];
            if (beyond(i, p, reach_m(i, cell_m))) continue;
            const auto [x_angle, on_arc] = arcs_[i].path.off(p);
            const double x = x_angle * radius_m_;
            if (x >= reach_m(i, cell_m)) continue;
            const Across place = across(i, p, x, on_arc);
            const double s = place.t * arcs_[i].path.angle;
            // A head grows from its source (none of it before; all of it,
            // as the others, past its end).
            const double grown = r.head ? std::clamp(s / arcs_[i].path.angle, 0.0, 1.0) : 1.0;
            const double width = r.width_m * place.wide * std::sqrt(grown);
            const double depth = r.depth_m * std::pow(grown, 0.4);
            const double hw = half_width(width, cell_m);
            const double valley = params_.valley_m * std::sqrt(grown) + 2.0 * hw;
            const double level = level_at(i, s);
            // (Of a place of the next stretch, its water and its banks are that one's.)
            if (place.within) bank(std::max(0.0, place.x - 0.5 * width), level, grown);
            if (place.within && place.x < hw) {
                in_bed = true;
                const double u = place.x / hw;
                cut = std::min(cut, top_of(level) - bed_depth(depth, cell_m) * (1.0 - u * u));
                // As it is: of one widened to coarse cells, its middle.
                const double v = u * std::min(1.0, 0.5 * width / hw);
                out.river_m = std::max({out.river_m, depth * (1.0 - v * v), level - ground_m});
                if (s > 0.0 && s < arcs_[i].path.angle) {
                    out.water_m = std::max(out.water_m, level);
                } else {
                    past_ends = std::max(past_ends, level);
                }
                continue;
            }
            // The floodplain, as wide and as high as the river falls gently,
            // then the walls from its edge.
            const double gentle = gentle_at(i, s);
            const double plain = params_.floodplain_widths * r.width_m * std::sqrt(grown) * gentle;
            const double floor = level + kFloodplainDepths * depth * gentle;
            if (place.within && place.x - hw < place.beach * width && x < hw + plain) {
                const double u = std::max(0.0, place.x - hw) / (place.beach * width);
                cut = std::min(cut, level + (floor - level) * u * u * (3.0 - 2.0 * u));
            } else if (x < hw + plain) {
                cut = std::min(cut, floor);
            } else if (x < hw + plain + valley) {
                const double u = (x - hw - plain) / valley;
                cut = std::min(cut, floor + params_.wall_slope * valley * u / (1.0 - u));
            }
            if (place.within && level >= kLeveeOverSeaM && place.x < hw + params_.levee_m + cell_m) {
                levees = std::max(levees, level + kFreeboardM - (place.x - hw));
                held = std::max(held, level - (place.x - hw));
            }
        } else {
            const LakeArea& lake = lakes_[i - rivers_.size()];
            const auto [x_angle, inside] = from_lake(i - rivers_.size(), p, (params_.shore_m + cell_m) / radius_m_);
            if (inside) {
                in_lake = true;
                out.water_m = std::max(out.water_m, lake.level_m);
                bank(0.0, lake.level_m, 1.0);
                continue;
            }
            const double x = x_angle * radius_m_;
            bank(x, lake.level_m, 1.0);
            if (x < params_.shore_m + cell_m) {
                raised = std::max(raised, lake.level_m + kFreeboardM - params_.shore_slope * x);
            }
        }
    }
    if (out.water_m == -std::numeric_limits<double>::infinity()) out.water_m = past_ends;
    // In a lake its own water holds that of the rivers that end in it: their
    // levees would stand as walls from its bed.
    if (!in_lake || levees > out.water_m + kFreeboardM) raised = std::max(raised, levees);
    out.ground_m = std::min(raised, cut);
    // The floodplain of a lower river does not take away the banks of a
    // higher one that crosses it: its water would stand as a wall.
    if (!in_bed && !in_lake) out.ground_m = std::max(out.ground_m, held);
    if (in_lake) out.river_m = -1.0;
    if (bank_m < kDampM) {
        const auto falls = [](double from, double to, double x) {
            const double t = std::clamp((to - x) / (to - from), 0.0, 1.0);
            return t * t * (3.0 - 2.0 * t);
        };
        out.damp = damp_share * std::sqrt(bank_grown) * falls(0.1 * kDampM, kDampM, bank_m) *
                   falls(0.2 * kDampOverM, kDampOverM, out.ground_m - bank_level);
    }
    return out;
}

Vec3 DeepWaters::flow(const Vec3& dir, double cell_m, std::span<const std::uint32_t> near) const {
    cell_m = std::min(cell_m, kWidestCellM);
    const Vec3 p = warp(dir);
    // The places a metre away, to two sides.
    const Vec3 a = dir.cross(std::abs(dir.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
    const Vec3 b = dir.cross(a);
    const Vec3 by_a = warp((dir + a * (1.0 / radius_m_)).normalized());
    const Vec3 by_b = warp((dir + b * (1.0 / radius_m_)).normalized());
    Vec3 sum{};
    double weights = 0.0;
    for (const std::uint32_t i : near) {
        if (i >= rivers_.size()) continue;
        const double reach = caps_[i].angle + reach_m(i, cell_m) / radius_m_ + 1e-9;
        if ((p - caps_[i].centre).length_squared() > reach * reach) continue;
        const RiverStretch& r = rivers_[i];
        const GreatArc& path = arcs_[i].path;
        const auto [x_angle, on_arc] = path.off(p);
        // Past an end, unless another goes on from it: outside a bend, the
        // places up to the bisector are past the arc's end.
        if (on_arc <= 0.0 && (bends_.empty() || !bends_[i].goes_on_from)) continue;
        if (on_arc >= path.angle && (bends_.empty() || !bends_[i].goes_on_to)) continue;
        const Across place = across(i, p, x_angle * radius_m_, on_arc);
        const double grown = r.head ? std::clamp(place.t, 0.0, 1.0) : 1.0;
        const double hw = half_width(r.width_m * place.wide * std::sqrt(grown), cell_m);
        if (!place.within || place.x >= hw) continue;
        const double u = place.x / hw;
        const double inner = 1.0 - u * u;
        const double gentle = gentle_at(i, place.t * path.angle);
        const double speed = (kGorgeFlow + (kFlatFlow - kGorgeFlow) * gentle) * (kBankFlow + (1.0 - kBankFlow) * inner);
        // Along the way that stays as far from its middle, as it winds and as
        // the warp bends it: across the way that goes away from it.
        const double here = aside(i, p);
        const Vec3 away = a * (aside(i, by_a) - here) + b * (aside(i, by_b) - here);
        const Vec3 ahead = away.cross(dir);
        const double length = ahead.length();
        if (!(length > 0.0)) continue;
        // Down the river, not up: the warp turns nothing over.
        sum = sum + ahead * (speed * inner / length);
        weights += inner;
    }
    return weights > 0.0 ? sum * (1.0 / weights) : Vec3{};
}

std::pair<double, double> DeepWaters::range(const Vec3& centre, double angle, std::span<const std::uint32_t> near,
                                            double cell_m) const {
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const std::uint32_t i : near) widen_by(i, centre, angle, cell_m, low, high);
    return {low, high};
}

DeepWaters::Extent DeepWaters::extent_of(std::uint32_t i) const {
    Extent out;
    if (i >= rivers_.size()) {
        out.most = lakes_[i - rivers_.size()].level_m;  // a lake cuts nothing
        return out;
    }
    for (const auto& [least, most] : arcs_[i].blocks) out.add({least, most, rivers_[i].depth_m});
    return out;
}

bool DeepWaters::Extent::may_widen(double cell_m, double low, double high) const {
    // As widen_by(), of the lowest level and the deepest bed together.
    const double step = cell_m <= kWidestCellM ? cell_m : 0.0;
    return least - bed_depth(deepest, std::min(cell_m, kWidestCellM)) - step < low || most + kFreeboardM > high;
}

void DeepWaters::widen_by(std::uint32_t i, const Vec3& centre, double angle, double cell_m, double& low,
                          double& high) const {
    // The beds under the steps of the water (see shape()), up to a cell lower.
    const double step = cell_m <= kWidestCellM ? cell_m : 0.0;
    cell_m = std::min(cell_m, kWidestCellM);
    if (i >= rivers_.size()) {
        high = std::max(high, lakes_[i - rivers_.size()].level_m + kFreeboardM);
        return;
    }
    // The levels of the part of the arc whose shapes may reach the cap: as
    // far along it from the centre's foot as a circle of that radius around
    // the centre meets it.
    const RiverStretch& r = rivers_[i];
    const GreatArc& arc = arcs_[i].path;
    const double reach = angle + (reach_m(i, cell_m) + warp_bound_m_) / radius_m_;
    const double x = std::asin(std::clamp(centre.dot(arc.normal), -1.0, 1.0));
    const double s = std::atan2(centre.dot(arc.along), centre.dot(r.from));
    const double c = std::cos(reach) / std::cos(x);
    const double half = c >= 1.0 ? 0.0 : std::acos(std::max(c, -1.0)) * 1.0001 + 1e-9;
    const double steps = static_cast<double>(r.levels_m.size() - 1) / arc.angle;
    const double first = std::clamp(std::floor((s - half) * steps), 0.0, steps * arc.angle);
    const double last = std::clamp(std::ceil((s + half) * steps), 0.0, steps * arc.angle);
    const auto [least, most] = levels_between(i, static_cast<std::size_t>(first), static_cast<std::size_t>(last) + 1);
    if (least > most) return;  // none near after all
    low = std::min(low, least - bed_depth(r, cell_m) - step);
    high = std::max(high, most + kFreeboardM);
}

void DeepWaters::widen(const Vec3& centre, double angle, double cell_m, double& low, double& high) const {
    // Whether each reaches the cap is asked only of those that would change
    // the bounds, as few do: the ground's hold most levels already.
    const double cell = std::min(cell_m, kWidestCellM);
    const auto unit = [&](std::uint32_t u) {
        if (!units_[u].extent.may_widen(cell_m, low, high) || !unit_reaches(u, centre, angle, cell)) return;
        for (std::uint32_t i = units_[u].first; i < units_[u].end; ++i) {
            if (extent_of(i).may_widen(cell_m, low, high) && water_reaches(i, centre, angle, cell)) {
                widen_by(i, centre, angle, cell_m, low, high);
            }
        }
    };
    if (const std::vector<std::uint32_t>* some = indexed(centre, angle, cell_m)) {
        for (const std::uint32_t u : *some) unit(u);
        return;
    }
    if (tree_.empty()) return;
    std::vector<std::uint32_t> stack{static_cast<std::uint32_t>(tree_.size() - 1)};
    while (!stack.empty()) {
        const Node& node = tree_[stack.back()];
        stack.pop_back();
        if (!node.extent.may_widen(cell_m, low, high)) continue;
        const double reach =
            std::max(river_reach_m(node.width_m, node.floodplain_m, cell), params_.shore_m + cell) + warp_bound_m_;
        if (angle_between(centre, node.cap.centre) > node.cap.angle + angle + reach / radius_m_ + 1e-9) continue;
        for (std::uint32_t k = node.first; k < node.end; ++k) {
            if (node.leaf) {
                unit(tree_units_[k]);
            } else {
                stack.push_back(k);
            }
        }
    }
}

}  // namespace sphorex::terrain
