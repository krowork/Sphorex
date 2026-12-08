// Tests for the viewer's scene model (no window or GPU required).
#include "scene.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

int g_failures = 0;

#define EXPECT(cond)                                                                   \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::cerr << "  FAIL " << __FILE__ << ':' << __LINE__ << ": " #cond "\n"; \
        }                                                                              \
    } while (0)

void test_counts_and_filters() {
    ViewSettings s;  // depth 2, 3 shells
    Scene scene = build_scene(s);
    EXPECT(scene.cells_per_shell == 192u);
    EXPECT(scene.total_cells == 576u);
    EXPECT(scene.cells.size() == 576u);
    EXPECT(scene.positions.size() == scene.normals.size());
    EXPECT(scene.colors.size() / 4 == scene.positions.size() / 3);
    EXPECT(scene.triangle_count() > 0u);

    s.octant_mask = 0x01;
    EXPECT(build_scene(s).cells.size() == 72u);  // 6 · 4 · 3

    s.octant_mask = 0xFF;
    s.shell_filter = 1;
    EXPECT(build_scene(s).cells.size() == 192u);

    s.shell_filter = -1;
    s.cut = HemisphereCut::PositiveZ;
    scene = build_scene(s);
    EXPECT(scene.cells.size() == 288u);
    for (const SceneCell& c : scene.cells) EXPECT(c.pivot.z <= 0.0);
}

void test_kites_and_pairs() {
    // Each kite / pair groups exactly two base triangles of the same octant.
    int kite_members[24] = {};
    int pair_members[24] = {};
    for (int b = 0; b < 48; ++b) {
        const CellId id = CellId::from_base_index(b);
        ++kite_members[kite_index(id)];
        ++pair_members[pair_index(id)];
    }
    for (int k = 0; k < 24; ++k) EXPECT(kite_members[k] == 2 && pair_members[k] == 2);
    // Kite partners share the hypotenuse (edge b–c of the base triangles).
    for (int oct = 0; oct < 8; ++oct) {
        const SphericalTri t0 = base_triangle(oct, 0);
        const SphericalTri t5 = base_triangle(oct, 5);
        const bool shared = (t0.b == t5.b && t0.c == t5.c) || (t0.b == t5.c && t0.c == t5.b);
        EXPECT(shared);
    }
}

void test_picking_agrees_with_core() {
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
                EXPECT(verify_pick(scene, *hit));
                if (explode == 0.0 && shrink == 1.0) {
                    // Looking straight at the ball, the outer shell is hit first.
                    EXPECT(scene.cells[hit->cell_index].cell.id.shell() == 3u);
                }
            }
            // Exploded / shrunk cells leave gaps that some rays pass through.
            EXPECT(hits > (shrink < 1.0 || explode > 0.0 ? 50 : 299));
        }
    }
    // A ray that misses everything.
    const Scene scene = build_scene({});
    EXPECT(!pick(scene, {0, 0, 5}, {1, 0, 0}).has_value());
}

void test_budget() {
    ViewSettings s;
    s.depth = 8;
    s.num_shells = 4;
    s.tessellation = 16;
    const Scene scene = build_scene(s);
    EXPECT(scene.tessellation_used < 16);
    EXPECT(scene.triangle_count() <= kTriangleBudget);

    s.depth = kMaxDepth;
    s.num_shells = kMaxShells;
    bool threw = false;
    try {
        (void)build_scene(s);
    } catch (const std::length_error&) {
        threw = true;
    }
    EXPECT(threw);
}

void test_edges_and_description() {
    const Scene scene = build_scene({});
    std::vector<Vec3> edges;
    append_cell_edges(scene.cells.back(), 3, edges);
    EXPECT(edges.size() % 2 == 0);
    EXPECT(edges.size() == 2u * (3 * 3 * 2 + 3));  // two caps of 3 arcs + 3 radial edges
    const auto lines = describe_cell(scene.cells.back(), scene);
    EXPECT(!lines.empty() && lines[0].find(scene.cells.back().cell.id.to_string()) != std::string::npos);
}

}  // namespace

int main() {
    test_counts_and_filters();
    test_kites_and_pairs();
    test_picking_agrees_with_core();
    test_budget();
    test_edges_and_description();
    if (g_failures == 0) {
        std::cout << "viewer scene tests passed\n";
        return EXIT_SUCCESS;
    }
    std::cout << g_failures << " viewer scene check(s) failed\n";
    return EXIT_FAILURE;
}
