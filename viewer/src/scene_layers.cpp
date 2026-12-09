// Sphorex viewer — the layers drawn over the planet: clouds, rivers and the
// climate colours that change with time.

#include "scene.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::viewer {

void build_cloud_layer(Scene& scene, const Scene* previous) {
    const ViewSettings& s = scene.settings;
    CloudLayer& layer = scene.cloud_layer;
    const int depth = s.depth;  // the planet's columns
    const bool same_mesh = previous && !previous->cloud_layer.empty() && previous->cloud_layer.depth == depth &&
                           previous->settings.radius == s.radius && previous->settings.r_min == s.r_min &&
                           previous->settings.num_shells == s.num_shells &&
                           previous->settings.radial_mode == s.radial_mode && previous->climate &&
                           previous->climate->mesh_depth() == scene.climate->mesh_depth();
    if (same_mesh) {
        layer = previous->cloud_layer;
        layer.t_days = std::numeric_limits<double>::quiet_NaN();
        layer.weather_days = layer.t_days;
        return;
    }
    layer = CloudLayer{};
    layer.depth = depth;
    // Floor above the surface, one shell of the planet thick (its top one).
    const RadialLayers& radial = scene.planet->grid().layers();
    const auto [top_in, top_out] = radial.shell_interval(s.num_shells - 1);
    const double ri = s.radius * (1.0 + CloudLayer::kLift);
    const double ro = ri + (top_out - top_in);
    const std::vector<SurfaceCell> cells = surface_cells(depth);
    constexpr std::size_t kVerticesPerCell = 3 * (2 + 3 * 2);  // two caps, three walls of two triangles
    layer.positions.reserve(cells.size() * kVerticesPerCell * 3);
    layer.normals.reserve(cells.size() * kVerticesPerCell * 3);
    layer.vertex_cell.reserve(cells.size() * kVerticesPerCell);
    layer.vertex_neighbor.reserve(cells.size() * kVerticesPerCell);
    layer.probes.reserve(cells.size());

    // The cell across each edge: edges are keyed by their two corners.
    auto key = [](const Vec3& v) {
        const Vec3 n = v.normalized();
        auto q = [](double x) { return static_cast<std::uint64_t>(std::llround((x + 1.0) * 1.0e6)) & 0x1FFFFFu; };
        return q(n.x) | (q(n.y) << 21) | (q(n.z) << 42);
    };
    auto edge_key = [&](const Vec3& p, const Vec3& q) {
        const std::uint64_t kp = key(p), kq = key(q);
        return std::pair{std::min(kp, kq), std::max(kp, kq)};
    };
    struct PairHash {
        std::size_t operator()(const std::pair<std::uint64_t, std::uint64_t>& k) const {
            return std::hash<std::uint64_t>{}(k.first * 0x9E3779B97F4A7C15ull ^ k.second);
        }
    };
    std::unordered_map<std::pair<std::uint64_t, std::uint64_t>, std::array<std::uint32_t, 2>, PairHash> edges;
    edges.reserve(cells.size() * 3 / 2);
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        const SphericalTri& t = cells[i].tri;
        for (const auto& [p, q] : {std::pair{t.a, t.b}, std::pair{t.b, t.c}, std::pair{t.c, t.a}}) {
            auto [it, added] = edges.try_emplace(edge_key(p, q), std::array{i, CloudLayer::kNoNeighbor});
            if (!added) it->second[1] = i;
        }
    }

    // A flat triangle facing `n` (outwards), of cell `cell`.
    auto triangle = [&](Vec3 a, Vec3 b, Vec3 c, const Vec3& n, std::uint32_t cell, std::uint32_t neighbor) {
        if (dot(cross(b - a, c - a), n) < 0.0) std::swap(b, c);
        for (const Vec3& p : {a, b, c}) {
            for (const double v : {p.x, p.y, p.z}) layer.positions.push_back(static_cast<float>(v));
            for (const double v : {n.x, n.y, n.z}) layer.normals.push_back(static_cast<float>(v));
            layer.vertex_cell.push_back(cell);
            layer.vertex_neighbor.push_back(neighbor);
        }
    };
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        const SphericalTri& t = cells[i].tri;
        const Vec3 a = t.a.normalized(), b = t.b.normalized(), c = t.c.normalized();
        const Vec3 up = (a + b + c).normalized();
        layer.probes.push_back(scene.clouds->probe(up));
        triangle(a * ro, b * ro, c * ro, up, i, CloudLayer::kNoNeighbor);
        triangle(a * ri, b * ri, c * ri, up * -1.0, i, CloudLayer::kNoNeighbor);
        for (const auto& [p, q] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
            // The wall lies in the great circle's plane; it faces away from the cell.
            Vec3 n = cross(p, q).normalized();
            if (dot(n, up) > 0.0) n = n * -1.0;
            const auto& across = edges.at(edge_key(p, q));
            const std::uint32_t neighbor = across[0] == i ? across[1] : across[0];
            triangle(p * ri, q * ri, q * ro, n, i, neighbor);
            triangle(p * ri, q * ro, p * ro, n, i, neighbor);
        }
    }
    layer.colors.assign(layer.vertex_count() * 4, 0);
}

bool clouds_fit(const ViewSettings& s) {
    return s.planet && s.cut == HemisphereCut::None && s.explode == 0.0 && s.shrink == 1.0 && s.shell_filter < 0 &&
           s.octant_mask == 0xFF;
}

Rgba cloud_color(const procgen::CloudField::Sample& sample) {
    // Rain clouds are thicker and a little greyer.
    const double grey = 1.0 - 0.14 * (1.0 - std::exp(-std::max(0.0, sample.rain_mm_day) / 8.0));
    auto channel = [&](double c) { return static_cast<std::uint8_t>(std::lround(c * grey)); };
    return {channel(246.0), channel(247.0), channel(252.0),
            static_cast<std::uint8_t>(std::lround(215.0 * std::clamp(sample.cover, 0.0, 1.0)))};
}

bool update_clouds(Scene& scene, double t_days, double weather_days) {
    CloudLayer& layer = scene.cloud_layer;
    if (layer.empty() || !scene.clouds) return false;
    const procgen::CloudField::Frame frame = scene.clouds->frame(t_days, weather_days);
    // Each cell is independent: split them over a few threads.
    std::vector<Rgba> color(layer.probes.size());
    const procgen::CloudField& clouds = *scene.clouds;
    auto run = [&](std::size_t from, std::size_t to) {
        for (std::size_t v = from; v < to; ++v) color[v] = cloud_color(clouds.sample(layer.probes[v], frame));
    };
    const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 8);
    const std::size_t chunk = (color.size() + threads - 1) / threads;
    std::vector<std::thread> pool;
    for (std::size_t t = 1; t < threads && t * chunk < color.size(); ++t) {
        pool.emplace_back(run, t * chunk, std::min(color.size(), (t + 1) * chunk));
    }
    run(0, std::min(color.size(), chunk));
    for (std::thread& th : pool) th.join();
    for (std::size_t i = 0; i < layer.vertex_cell.size(); ++i) {
        Rgba c = color[layer.vertex_cell[i]];
        // A wall shows how much cloudier this cell is than the one across it.
        const std::uint32_t across = layer.vertex_neighbor[i];
        if (across != CloudLayer::kNoNeighbor) c.a = static_cast<std::uint8_t>(std::max(0, c.a - color[across].a));
        std::uint8_t* out = &layer.colors[i * 4];
        out[0] = c.r;
        out[1] = c.g;
        out[2] = c.b;
        out[3] = c.a;
    }
    layer.t_days = t_days;
    layer.weather_days = weather_days;
    return true;
}

double river_width(double discharge_m3s, double min_m3s) {
    const double x = discharge_m3s / std::max(min_m3s, 1e-9);
    if (!(x > 0.0)) return 0.03;
    return std::clamp(0.06 + 0.06 * std::log(x), 0.03, 0.4);
}

bool update_rivers(Scene& scene, double t_days) {
    RiverLayer& layer = scene.river_layer;
    layer = RiverLayer{};
    layer.t_days = t_days;
    if (!scene.rivers || !scene.planet || !clouds_fit(scene.settings)) return false;
    const procgen::Rivers& rivers = *scene.rivers;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const auto& columns = planet.columns();
    const ViewSettings& s = scene.settings;
    const RadialLayers& radial = planet.grid().layers();
    const double lift = RiverLayer::kLift * (s.radius - s.r_min) / static_cast<double>(s.num_shells);
    // Radius of the top of a column as drawn (water shown or not).
    auto top = [&](std::size_t c) {
        const procgen::Column& col = columns[c];
        const std::uint32_t shells = col.rock_shells + (s.show_water ? col.water_shells : 0u);
        return radial.shell_interval(std::max(shells, 1u) - 1u).second + lift;
    };
    auto push = [&](const Vec3& p, const Vec3& n, Rgba color) {
        for (const double v : {p.x, p.y, p.z}) layer.positions.push_back(static_cast<float>(v));
        for (const double v : {n.x, n.y, n.z}) layer.normals.push_back(static_cast<float>(v));
        layer.colors.insert(layer.colors.end(), {color.r, color.g, color.b, color.a});
    };
    auto quad = [&](const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& n, Rgba color) {
        push(a, n, color), push(b, n, color), push(c, n, color);
        push(a, n, color), push(c, n, color), push(d, n, color);
    };
    // A flat ribbon from a to b (same height above the sphere), `w` wide.
    auto ribbon = [&](const Vec3& a, const Vec3& b, double w, Rgba color) {
        const Vec3 up = (a + b).normalized();
        Vec3 along = b - a;
        if (along.length() < 1e-12) return;
        along = along.normalized();
        const Vec3 side = cross(up, along).normalized() * (0.5 * w);
        const Vec3 a0 = a - along * (0.5 * w), b0 = b + along * (0.5 * w);  // overlap at the joints
        quad(a0 - side, b0 - side, b0 + side, a0 + side, up, color);
    };
    const double t = t_days;
    const double min_q = rivers.params().river_min_discharge_m3s;
    const bool has_climate = scene.climate != nullptr;
    auto is_river = [&](std::size_t c) { return rivers.kind(c) == procgen::WaterKind::River; };
    // Where each river leaves its column: the middle of the edge it shares
    // with the column it drains to.
    std::unordered_map<std::uint32_t, Vec3> out_edge;
    std::unordered_map<std::uint32_t, std::vector<Vec3>> in_edges;
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const std::uint32_t r = rivers.receiver(c);
        if (!is_river(c) || r == procgen::Rivers::kNone) continue;
        const SphericalTri& from = columns[c].surface.tri;
        const SphericalTri& to = columns[r].surface.tri;
        Vec3 edge{};
        int shared = 0;
        for (const Vec3& p : {from.a, from.b, from.c}) {
            for (const Vec3& q : {to.a, to.b, to.c}) {
                if ((p - q).length() < 1e-9) edge = edge + p, ++shared;
            }
        }
        const Vec3 de = shared == 2 ? edge.normalized() : (from.centroid() + to.centroid()).normalized();
        out_edge.emplace(static_cast<std::uint32_t>(c), de);
        in_edges[r].push_back(de);
    }
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const procgen::WaterKind kind = rivers.kind(c);
        const SurfaceCell& cell = columns[c].surface;
        const double size = std::sqrt(cell.tri.area());  // on the unit sphere
        const bool frozen = has_climate && scene.climate->surface_temperature(t, c) < -2.0;
        if (kind == procgen::WaterKind::Lake || kind == procgen::WaterKind::DryLake) {
            const double r = top(c);
            const Rgba color = kind == procgen::WaterKind::DryLake ? Rgba{226, 216, 190, 255}
                               : frozen                           ? river_color(0.0, true)
                                                                  : Rgba{38, 104, 178, 255};
            const Vec3 a = cell.tri.a.normalized() * r, b = cell.tri.b.normalized() * r, cc = cell.tri.c.normalized() * r;
            const Vec3 n = (a + b + cc).normalized();
            push(a, n, color), push(b, n, color), push(cc, n, color);
            continue;
        }
        const auto out = out_edge.find(static_cast<std::uint32_t>(c));
        if (out == out_edge.end()) continue;
        const std::uint32_t r = rivers.receiver(c);
        const Vec3 de = out->second;
        const double rc = top(c), rr = top(r);
        // Rivers keep a visible width on fine grids (at most half a column).
        const double w = std::min(river_width(rivers.discharge_at(t, c), min_q) * std::max(size, 0.04), 0.5 * size) *
                         s.radius;
        const Rgba color = river_color(rivers.snowmelt_share(c), frozen);
        // Across the column: from where its rivers come in (or from its
        // middle, at a source) straight to where it leaves.
        const auto in = in_edges.find(static_cast<std::uint32_t>(c));
        if (in == in_edges.end()) {
            ribbon(cell.tri.centroid() * rc, de * rc, w, color);
        } else {
            for (const Vec3& from : in->second) ribbon(from * rc, de * rc, w, color);
        }
        if (std::abs(rc - rr) > 1e-12) {
            // The waterfall down the step, facing downstream.
            const Vec3 dr = columns[r].surface.tri.centroid();
            Vec3 flow = dr - cell.tri.centroid();
            flow = (flow - de * dot(flow, de)).normalized();
            const Vec3 side = cross(de, flow).normalized() * (0.5 * w);
            const Vec3 hi = de * rc, lo = de * rr;
            const Vec3 face = rr < rc ? flow : flow * -1.0;
            quad(hi - side, lo - side, lo + side, hi + side, face, color);
        }
        // Into a lake: on to its middle (a river column draws its own way).
        const procgen::WaterKind next = rivers.kind(r);
        if (next == procgen::WaterKind::Lake || next == procgen::WaterKind::DryLake || next == procgen::WaterKind::Land) {
            ribbon(de * rr, columns[r].surface.tri.centroid() * rr, w, color);
        }
    }
    return !layer.empty();
}

bool recolor_climate(Scene& scene, double t_days) {
    if (!is_climate_color(scene.settings.color_mode) || !scene.planet || !scene.climate) return false;
    const procgen::VoxelPlanet& planet = *scene.planet;
    const std::vector<double> rain = rain_field(scene, scene.settings.color_mode, t_days);
    for (SceneCell& sc : scene.cells) {
        sc.color = climate_cell_color(planet, *scene.climate, sc.column, sc.cell.id.shell(), t_days,
                                      scene.settings.color_mode, rain);
        const std::size_t first = sc.first_triangle * 12;  // 3 vertices × rgba
        const std::size_t last = (sc.first_triangle + sc.triangle_count) * 12;
        for (std::size_t i = first; i < last; i += 4) {
            scene.colors[i] = sc.color.r;
            scene.colors[i + 1] = sc.color.g;
            scene.colors[i + 2] = sc.color.b;
            scene.colors[i + 3] = sc.color.a;
        }
    }
    scene.color_time_days = t_days;
    return true;
}

}  // namespace sphorex::viewer
