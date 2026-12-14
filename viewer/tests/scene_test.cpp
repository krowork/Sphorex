// Tests of the viewer's scene model on a plain grid (no window or GPU required).
#include "scene.hpp"
#include "scene_colors.hpp"
#include "scene_layers.hpp"
#include "scene_pick.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

TEST_CASE(counts_and_filters) {
    ViewSettings s;  // depth 2, 3 shells
    Scene scene = build_scene(s);
    CHECK(scene.geometry.cells_per_shell == 192u);
    CHECK(scene.geometry.total_cells == 576u);
    CHECK(scene.geometry.cells.size() == 576u);
    CHECK(scene.geometry.positions.size() == scene.geometry.normals.size());
    CHECK(scene.colors.size() == scene.geometry.cells.size());
    CHECK(scene.geometry.triangle_count() > 0u);

    s.octant_mask = 0x01;
    CHECK(build_scene(s).geometry.cells.size() == 72u);  // 6 · 4 · 3

    s.octant_mask = 0xFF;
    s.shell_filter = 1;
    CHECK(build_scene(s).geometry.cells.size() == 192u);

    s.shell_filter = -1;
    s.cut = HemisphereCut::PositiveZ;
    scene = build_scene(s);
    CHECK(scene.geometry.cells.size() == 288u);
    for (const SceneCell& c : scene.geometry.cells) CHECK(c.pivot.z <= 0.0);
}

TEST_CASE(kites_and_pairs) {
    // Each kite / pair groups exactly two base triangles of the same octant.
    int kite_members[24] = {};
    int pair_members[24] = {};
    for (int b = 0; b < 48; ++b) {
        const CellId id = CellId::from_base_index(b);
        ++kite_members[kite_index(id)];
        ++pair_members[pair_index(id)];
    }
    for (int k = 0; k < 24; ++k) CHECK(kite_members[k] == 2 && pair_members[k] == 2);
    // Kite partners share the hypotenuse (edge b–c of the base triangles).
    for (int oct = 0; oct < 8; ++oct) {
        const SphericalTri t0 = base_triangle(oct, 0);
        const SphericalTri t5 = base_triangle(oct, 5);
        const bool shared = (t0.b == t5.b && t0.c == t5.c) || (t0.b == t5.c && t0.c == t5.b);
        CHECK(shared);
    }
}

TEST_CASE(picking_agrees_with_core) {
    std::mt19937_64 rng(5);
    std::normal_distribution<double> g(0.0, 1.0);
    for (const double explode : {0.0, 0.6}) {
        for (const double shrink : {1.0, 0.7}) {
            ViewSettings s;
            s.depth = 4;
            s.num_shells = 4;
            s.r_min = 0.2;
            s.explode = explode;
            s.shrink = shrink;
            const Scene scene = build_scene(s);
            int hits = 0;
            for (int i = 0; i < 300; ++i) {
                const Vec3 d = Vec3{g(rng), g(rng), g(rng)}.normalized();
                const auto hit = pick(scene, d * 6.0, -d);
                if (!hit) continue;
                ++hits;
                CHECK(verify_pick(scene, *hit));
                if (explode == 0.0 && shrink == 1.0) {
                    // Looking straight at the ball, the outer shell is hit first.
                    CHECK(scene.geometry.cells[hit->cell_index].cell.id.shell() == 3u);
                }
            }
            // Exploded / shrunk cells leave gaps that some rays pass through.
            CHECK(hits > (shrink < 1.0 || explode > 0.0 ? 50 : 299));
        }
    }
    // A ray that misses everything.
    const Scene scene = build_scene({});
    CHECK(!pick(scene, {0, 0, 5}, {1, 0, 0}).has_value());
}

TEST_CASE(picking_by_blocks_finds_the_same_cells) {
    ViewSettings whole;
    whole.depth = 7;
    ViewSettings exploded = whole;
    exploded.explode = 0.3;
    exploded.shrink = 0.8;
    ViewSettings cut = whole;
    cut.cut = HemisphereCut::PositiveY;
    cut.octant_mask = 0xB7;
    ViewSettings planet;
    planet.planet = true;
    apply_planet_grid_defaults(planet);
    planet.config.climate.grid_depth = 2;
    ViewSettings cut_planet = planet;
    cut_planet.cut = HemisphereCut::PositiveX;
    std::mt19937_64 rng(5);
    std::normal_distribution<double> g(0.0, 1.0);
    for (const ViewSettings& s : {whole, exploded, cut, planet, cut_planet}) {
        const Scene scene = build_scene(s);
        CHECK(scene.geometry.cell_blocks.size() > 10 && scene.geometry.cell_blocks.back().end == scene.geometry.cells.size());
        // Without blocks to skip, every cell is looked at.
        Scene slow = scene;
        slow.geometry.cell_blocks = {{0, scene.geometry.cells.size(), {}, 1e6}};
        int hits = 0;
        bool same = true;
        for (int i = 0; i < 400; ++i) {
            // From outside, and some from among the cells.
            const Vec3 eye = Vec3{g(rng), g(rng), g(rng)}.normalized() * (i % 4 == 0 ? 0.8 : 3.0);
            const Vec3 target = Vec3{g(rng), g(rng), g(rng)}.normalized() * 0.95;
            const auto hit = pick(scene, eye, target - eye);
            const auto expected = pick(slow, eye, target - eye);
            same = same && hit.has_value() == expected.has_value();
            if (!hit || !expected) continue;
            ++hits;
            same = same && hit->cell_index == expected->cell_index && hit->distance == expected->distance;
        }
        CHECK(same && hits > 100);
    }
}

TEST_CASE(planet_picking_agrees_with_core) {
    // A rough planet exposes the side walls of the columns. The flat mesh of a
    // wall dips below the exact shell along its lower edge (a chord of the
    // inner arc), so a hit there must still verify against the exact cell.
    ViewSettings s;
    s.planet = true;
    apply_planet_grid_defaults(s);
    s.config.tectonics.seed = 3;
    s.config.sea = terrain::SeaLevel::ocean_fraction(0.7);
    s.config.climate.grid_depth = 3;
    const Scene scene = build_scene(s);
    // The viewer's limits leave the planet's default grid as it is.
    CHECK(scene.models.planet->grid().config().num_shells == s.num_shells);
    std::mt19937_64 rng(11);
    std::normal_distribution<double> g(0.0, 1.0);
    int hits = 0;
    int walls = 0;
    int failures = 0;
    for (int i = 0; i < 4000; ++i) {
        // Oblique rays from the camera distance aimed near the limb and the
        // centre, so both caps and walls get hit.
        const Vec3 eye = Vec3{g(rng), g(rng), g(rng)}.normalized() * 3.2;
        const Vec3 target = Vec3{g(rng), g(rng), g(rng)}.normalized() * 0.9;
        const auto hit = pick(scene, eye, target - eye);
        if (!hit) continue;
        ++hits;
        const SceneCell& c = scene.geometry.cells[hit->cell_index];
        const double r = hit->point.length();
        if (r < c.cell.r_outer - 1e-7) ++walls;
        if (!verify_pick(scene, *hit) && ++failures <= 5) {
            std::cerr << "  planet pick mismatch: cell " << c.cell.id.to_string() << " r=" << r << " shell ["
                      << c.cell.r_inner << ", " << c.cell.r_outer << "]\n";
        }
    }
    CHECK(failures == 0);
    CHECK(hits > 2000);
    CHECK(walls > 20);  // the test must actually exercise the walls
}

TEST_CASE(budget) {
    ViewSettings s;
    s.depth = 4;
    s.num_shells = 32;
    s.tessellation = 16;
    s.explode = 0.1;  // every face of every cell
    const Scene scene = build_scene(s);
    CHECK(scene.geometry.tessellation_used < useful_tessellation(s.depth, s.tessellation));
    CHECK(scene.geometry.triangle_count() <= kTriangleBudget);

    s.depth = kMaxDepth;
    s.num_shells = kMaxShells;
    bool threw = false;
    try {
        (void)build_scene(s);
    } catch (const std::length_error&) {
        threw = true;
    }
    CHECK(threw);
}

TEST_CASE(tessellation_is_no_finer_than_useful) {
    CHECK(useful_tessellation(0, 1) == 1);
    CHECK(useful_tessellation(2, 3) == 3);  // coarse grids keep what is asked for
    CHECK(useful_tessellation(7, 3) == 3);
    CHECK(useful_tessellation(10, 3) == 1);
    for (int depth = 1; depth <= kMaxDepth; ++depth) {
        CHECK(useful_tessellation(depth, 16) <= useful_tessellation(depth - 1, 16));
    }
}

/// Every edge of the scene's opaque triangles (not the water's) belongs to as
/// many triangles one way as the other: the drawn faces close a surface, with
/// no hole.
bool watertight(const Scene& scene) {
    // Neighbours compute a shared corner each on their own: corners this close
    // are one. They are looked up by x, in order.
    constexpr float kWeld = 2e-6f;
    std::multimap<float, std::pair<std::array<float, 3>, int>> corners;
    auto corner = [&](const float* p) {
        for (auto it = corners.lower_bound(p[0] - kWeld); it != corners.end() && it->first <= p[0] + kWeld; ++it) {
            const auto& [q, id] = it->second;
            if (std::abs(q[1] - p[1]) <= kWeld && std::abs(q[2] - p[2]) <= kWeld) return id;
        }
        const int id = static_cast<int>(corners.size());
        corners.insert({p[0], {{p[0], p[1], p[2]}, id}});
        return id;
    };
    std::map<std::pair<int, int>, int> balance;
    const std::size_t opaque = scene.geometry.first_water_cell < scene.geometry.cells.size()
                                   ? scene.geometry.cells[scene.geometry.first_water_cell].first_triangle
                                   : scene.geometry.triangle_count();
    for (std::size_t t = 0; t < opaque; ++t) {
        std::array<int, 3> ids{};
        for (std::size_t v = 0; v < 3; ++v) ids[v] = corner(&scene.geometry.positions[9 * t + 3 * v]);
        for (std::size_t v = 0; v < 3; ++v) {
            const int a = ids[v], b = ids[(v + 1) % 3];
            balance[{std::min(a, b), std::max(a, b)}] += a < b ? 1 : -1;
        }
    }
    if (balance.empty()) return false;  // nothing drawn
    return std::all_of(balance.begin(), balance.end(), [](const auto& edge) { return edge.second == 0; });
}

TEST_CASE(faces_in_sight) {
    // A whole ball shows its outer shell only; a hollow one, its inside too.
    ViewSettings s;  // depth 2, 3 shells
    s.tessellation = 1;
    CHECK(build_scene(s).geometry.triangle_count() == 192u);
    s.r_min = 0.3;
    CHECK(build_scene(s).geometry.triangle_count() == 2u * 192u);
    // Cells pulled apart show every face: 2 caps and 3 walls of 2 triangles.
    s.explode = 0.5;
    CHECK(build_scene(s).geometry.triangle_count() == 576u * 8u);
    s.explode = 0.0;
    s.shrink = 0.9;
    CHECK(build_scene(s).geometry.triangle_count() == 576u * 8u);
    s.shrink = 1.0;

    // Whatever is left out of the view uncovers the faces next to it.
    auto closed = [](ViewSettings v, HemisphereCut cut, int shell) {
        v.cut = cut;
        v.shell_filter = shell;
        return watertight(build_scene(v));
    };
    CHECK(closed(s, HemisphereCut::None, -1));
    CHECK(closed(s, HemisphereCut::PositiveX, -1));
    CHECK(closed(s, HemisphereCut::None, 1));
    s.octant_mask = 0x2D;
    CHECK(closed(s, HemisphereCut::None, -1));
    ViewSettings p;
    p.planet = true;
    apply_planet_grid_defaults(p);
    p.depth = 6;
    p.num_shells = 24;
    p.tessellation = 2;
    p.config.climate.grid_depth = 3;
    // The ground is seen through the sea: where its floor is the bottom
    // shell, only the exposed cells of it are drawn, with their undersides,
    // as without the sea below. The cut draws them all.
    CHECK(closed(p, HemisphereCut::PositiveX, -1));
    CHECK(closed(p, HemisphereCut::None, 4));
    // The water comes after the rest, and the ground under it is drawn too.
    const Scene wet = build_scene(p);
    CHECK(wet.geometry.first_water_cell < wet.geometry.cells.size());
    bool water_last = true, floor_drawn = false;
    for (std::size_t i = 0; i < wet.geometry.cells.size(); ++i) {
        const SceneCell& c = wet.geometry.cells[i];
        const procgen::CellKind kind = cell_kind(wet, c.column, c.cell.id.shell());
        water_last = water_last && (i >= wet.geometry.first_water_cell) == drawn_as_water(kind) &&
                     (c.water_shells > 0) == drawn_as_water(kind);
        const std::uint32_t above = c.cell.id.shell() + 1;
        floor_drawn = floor_drawn || (!drawn_as_water(kind) && c.faces.outer && above < p.num_shells &&
                                      cell_kind(wet, c.column, above) == procgen::CellKind::Sea);
    }
    CHECK(water_last);
    CHECK(floor_drawn);
    // Without its sea only the exposed cells of the bottom shell are drawn,
    // with their undersides: the cut draws them all.
    p.show_water = false;
    CHECK(closed(p, HemisphereCut::PositiveX, -1));
}

TEST_CASE(edges_and_description) {
    const Scene scene = build_scene({});
    std::vector<Vec3> edges;
    append_cell_edges(scene.geometry.cells.back(), 3, edges);
    CHECK(edges.size() % 2 == 0);
    CHECK(edges.size() == 2u * (3 * 3 * 2 + 3));  // two caps of 3 arcs + 3 radial edges
    const auto lines = describe_cell(scene.geometry.cells.back(), scene);
    CHECK(!lines.empty() && lines[0].find(scene.geometry.cells.back().cell.id.to_string()) != std::string::npos);
}

TEST_CASE(shared_edges_are_listed_once) {
    ViewSettings s;
    s.depth = 2;
    s.num_shells = 3;
    s.tessellation = 1;
    s.r_min = 0.5;
    const Scene whole = build_scene(s);
    const SceneEdges edges = scene_edges(whole);
    // 192 triangles have 288 sides and, by Euler's formula, 98 corners: the
    // sides on 4 boundaries and the corners through 3 shells.
    CHECK(edges.points.size() == 2u * (288 * 4 + 98 * 3));
    // Only the outside and the hollow in the middle are drawn.
    CHECK(edges.exposed == 2u * 288 * 2);
    bool outside = true;
    for (std::size_t i = 0; i < edges.exposed; ++i) {
        const double r = edges.points[i].length();
        outside = outside && (std::abs(r - 1.0) < 1e-9 || std::abs(r - 0.5) < 1e-9);
    }
    CHECK(outside);
    // Cells pulled apart share none, and show them all.
    s.shrink = 0.8;
    const SceneEdges apart = scene_edges(build_scene(s));
    CHECK(apart.points.size() == 2u * 192 * 3 * 9 && apart.exposed == apart.points.size());
}
