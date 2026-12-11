#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <set>
#include <sstream>
#include <unordered_set>

using namespace sphorex;

namespace {

constexpr double kEps = 1e-12;

/// Uniformly distributed random directions on the sphere (fixed seed).
std::vector<Vec3> random_directions(std::size_t count, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::normal_distribution<double> gauss(0.0, 1.0);
    std::vector<Vec3> out;
    out.reserve(count);
    while (out.size() < count) {
        const Vec3 v{gauss(rng), gauss(rng), gauss(rng)};
        if (v.length() > 1e-6) out.push_back(v.normalized());
    }
    return out;
}

double sorted_close(std::array<double, 3> x, std::array<double, 3> y) {
    std::sort(x.begin(), x.end());
    std::sort(y.begin(), y.end());
    double err = 0.0;
    for (std::size_t i = 0; i < 3; ++i) err = std::max(err, std::abs(x[i] - y[i]));
    return err;
}

}  // namespace

// ---------------------------------------------------------------------------
// Vec3 and slerp
// ---------------------------------------------------------------------------

TEST_CASE(vec3_basic_operations) {
    const Vec3 a{1, 2, 3};
    const Vec3 b{-2, 0.5, 4};
    CHECK_NEAR(dot(a, b), -2 + 1 + 12, kEps);
    const Vec3 c = cross(a, b);
    CHECK_NEAR(dot(c, a), 0.0, kEps);
    CHECK_NEAR(dot(c, b), 0.0, kEps);
    CHECK_NEAR(Vec3(3, 4, 0).length(), 5.0, kEps);
    CHECK_NEAR(a.normalized().length(), 1.0, kEps);
    CHECK(Vec3{}.normalized() == Vec3{});
    CHECK_NEAR(triple(Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}), 1.0, kEps);
}

TEST_CASE(latitude_and_tangent_frame) {
    CHECK_NEAR(latitude({1.0, 0.0, 0.0}), 0.0, kEps);
    CHECK_NEAR(latitude({0.0, 0.0, 2.0}), kPi / 2.0, kEps);
    CHECK_NEAR(latitude({0.0, 0.0, -1.0}), -kPi / 2.0, kEps);
    CHECK_NEAR(latitude({1.0, 1.0, std::sqrt(2.0)}), kPi / 4.0, kEps);
    CHECK(latitude(Vec3{}) == 0.0);
    // Near the pole the latitude keeps its precision: 1e-9 rad from it.
    CHECK_NEAR(latitude({1e-9, 0.0, 1.0}), kPi / 2.0 - 1e-9, 1e-15);  // asin(z) is off by 1e-9

    const TangentFrame eq = tangent_frame({2.0, 0.0, 0.0});
    CHECK((eq.up - Vec3{1.0, 0.0, 0.0}).length() < kEps);
    CHECK((eq.east - Vec3{0.0, 1.0, 0.0}).length() < kEps);
    CHECK((eq.north - Vec3{0.0, 0.0, 1.0}).length() < kEps);
    const TangentFrame pole = tangent_frame({0.0, 0.0, 1.0});
    CHECK((pole.east - Vec3{1.0, 0.0, 0.0}).length() < kEps);
    CHECK((pole.north - Vec3{0.0, 1.0, 0.0}).length() < kEps);
    for (const Vec3& d : random_directions(200, 7)) {
        const TangentFrame f = tangent_frame(d * 3.0);
        CHECK_NEAR(f.east.length(), 1.0, kEps);
        CHECK_NEAR(f.north.length(), 1.0, kEps);
        CHECK(std::abs(dot(f.east, f.up)) < kEps && std::abs(dot(f.north, f.up)) < kEps);
        CHECK(triple(f.east, f.north, f.up) > 0.0);  // right-handed
        CHECK(f.east.z == 0.0 && f.north.z >= 0.0);  // east is level, north climbs
        // A small step north raises the latitude by its length.
        CHECK_NEAR(latitude(f.up + f.north * 1e-6) - latitude(f.up), 1e-6, 1e-11);
    }
}

TEST_CASE(slerp_constant_speed_and_midpoint) {
    const Vec3 a = Vec3{1, 0.2, -0.3}.normalized();
    const Vec3 b = Vec3{-0.1, 1, 0.5}.normalized();
    const double theta = angle_between(a, b);
    CHECK_NEAR((slerp(a, b, 0.0) - a).length(), 0.0, 1e-14);
    CHECK_NEAR((slerp(a, b, 1.0) - b).length(), 0.0, 1e-14);
    for (double t = 0.0; t <= 1.0; t += 0.125) {
        const Vec3 p = slerp(a, b, t);
        CHECK_NEAR(p.length(), 1.0, 1e-14);
        CHECK_NEAR(angle_between(a, p), t * theta, 1e-12);
        CHECK_NEAR(triple(a, b, p), 0.0, 1e-14);  // on the great circle
    }
    const Vec3 m = geodesic_midpoint(a, b);
    CHECK_NEAR((m - (a + b).normalized()).length(), 0.0, 1e-15);
    // Nearly parallel: no NaN.
    const Vec3 near = Vec3{1, 1e-12, 0}.normalized();
    CHECK_NEAR(slerp(Vec3{1, 0, 0}, near, 0.5).length(), 1.0, 1e-15);
}

// ---------------------------------------------------------------------------
// Counts and partition geometry
// ---------------------------------------------------------------------------

TEST_CASE(count_8_octants_48_base_triangles) {
    const auto bases = base_triangles();
    CHECK(bases.size() == 48u);
    std::array<double, 8> octant_area{};
    std::set<int> octants;
    for (int k = 0; k < 48; ++k) {
        const int oct = k / 6;
        octants.insert(octant_of(bases[static_cast<std::size_t>(k)].vertex_centroid()));
        octant_area[static_cast<std::size_t>(oct)] += bases[static_cast<std::size_t>(k)].area();
    }
    CHECK(octants.size() == 8u);
    for (const double area : octant_area) CHECK_NEAR(area, 4.0 * kPi / 8.0, 1e-13);
}

TEST_CASE(base_triangles_are_congruent_right_triangles) {
    const auto bases = base_triangles();
    const auto ref_edges = bases[0].edge_lengths();
    for (const SphericalTri& t : bases) {
        CHECK(t.orientation() > 0.0);
        CHECK_NEAR(t.area(), 4.0 * kPi / 48.0, 1e-14);  // π/12
        const auto ang = t.angles();
        CHECK_NEAR(ang[0], kPi / 2.0, 1e-12);            // right angle at a
        CHECK(sorted_close(ang, {kPi / 2.0, kPi / 3.0, kPi / 4.0}) < 1e-12);
        CHECK(sorted_close(t.edge_lengths(), ref_edges) < 1e-12);
        const auto e = t.edge_lengths();
        CHECK(e[0] > e[1] && e[0] > e[2]);               // b–c is the hypotenuse
        CHECK_NEAR(t.a.length(), 1.0, 1e-15);
        CHECK_NEAR(t.b.length(), 1.0, 1e-15);
        CHECK_NEAR(t.c.length(), 1.0, 1e-15);
    }
}

TEST_CASE(subdivision_counts_48_times_2_pow_n) {
    for (int n = 0; n <= 8; ++n) {
        const auto cells = surface_cells(n);
        CHECK(cells.size() == (std::size_t{48} << n));
        double area = 0.0;
        for (const auto& c : cells) {
            area += c.tri.area();
            CHECK(c.tri.orientation() > 0.0);
        }
        CHECK_NEAR(area, 4.0 * kPi, 1e-10);
        CHECK(std::is_sorted(cells.begin(), cells.end(),
                             [](const SurfaceCell& x, const SurfaceCell& y) { return x.id < y.id; }));
    }
    CHECK(subdivide(base_triangle(0), 5).size() == 32u);
    CHECK_THROWS(surface_cells(-1));
}

TEST_CASE(bisection_halves_area_and_moment_is_additive) {
    for (const SurfaceCell& cell : surface_cells(3)) {
        const auto [c0, c1] = cell.tri.bisect();
        CHECK_NEAR(c0.area() + c1.area(), cell.tri.area(), 1e-15);
        CHECK((cell.tri.area_moment() - (c0.area_moment() + c1.area_moment())).length() < 1e-14);
        CHECK(c0.contains(cell.tri.b) && c1.contains(cell.tri.c));
        CHECK(cell.tri.child_containing(c0.centroid()) == 0);
        CHECK(cell.tri.child_containing(c1.centroid()) == 1);
    }
    // The first split (along the hypotenuse) divides the area in the exact
    // proportions of the 90-60-45 triangle, not necessarily in half, but both
    // children must have positive area of the same order.
    const auto [c0, c1] = base_triangle(0).bisect();
    CHECK(c0.area() > 0.3 * base_triangle(0).area() && c1.area() > 0.3 * base_triangle(0).area());
}

TEST_CASE(surface_triangle_matches_enumeration) {
    for (const SurfaceCell& cell : surface_cells(4)) {
        const SphericalTri t = surface_triangle(cell.id);
        CHECK(t.a == cell.tri.a && t.b == cell.tri.b && t.c == cell.tri.c);
    }
}

TEST_CASE(surface_index_is_the_position_in_the_enumeration) {
    for (int n = 0; n <= 5; ++n) {
        const auto cells = surface_cells(n);
        for (std::size_t i = 0; i < cells.size(); ++i) {
            CHECK(surface_index(cells[i].id) == i);
            CHECK(surface_index(cells[i].id.with_shell(7)) == i);  // the shell is ignored
            CHECK(surface_cell_id(i, n) == cells[i].id);
        }
        CHECK_THROWS(surface_cell_id(cells.size(), n));
    }
    CHECK_THROWS(surface_index(CellId{}));
    CHECK_THROWS(surface_cell_id(0, -1));
}

TEST_CASE(surface_mesh_cells_neighbors_and_edges) {
    for (int n = 0; n <= 4; ++n) {
        const SurfaceMesh mesh(n, 2.0);
        const auto cells = surface_cells(n);
        CHECK(mesh.size() == cells.size());
        CHECK(mesh.edges().size() == mesh.size() * 3 / 2);
        double area = 0.0;
        std::vector<int> uses(mesh.edges().size(), 0);
        for (std::size_t i = 0; i < mesh.size(); ++i) {
            CHECK(mesh.id(i) == cells[i].id);
            CHECK((mesh.centroid(i) - cells[i].tri.centroid()).length() < kEps);
            area += mesh.area(i);
            const auto nb = edge_neighbors(mesh.id(i));
            const auto lengths = mesh.tri(i).edge_lengths();
            for (std::size_t e = 0; e < 3; ++e) {
                const std::uint32_t j = mesh.neighbors(i)[e];
                CHECK(j == surface_index(nb[e]));
                const SurfaceMesh::Edge& ed = mesh.edges()[mesh.cell_edges(i)[e]];
                ++uses[mesh.cell_edges(i)[e]];
                CHECK(ed.a < ed.b && std::min<std::size_t>(i, j) == ed.a && std::max<std::size_t>(i, j) == ed.b);
                CHECK_NEAR(ed.length, 2.0 * lengths[e], 1e-12);
                CHECK_NEAR(ed.distance, 2.0 * angle_between(mesh.centroid(i), mesh.centroid(j)), 1e-12);
                CHECK(dot(ed.direction, mesh.centroid(ed.b) - mesh.centroid(ed.a)) > 0.0);
            }
        }
        CHECK_NEAR(area, 4.0 * kPi * 4.0, 1e-10);
        CHECK(std::all_of(uses.begin(), uses.end(), [](int u) { return u == 2; }));  // one edge, two cells
    }
    CHECK_THROWS(SurfaceMesh(-1));
    CHECK_THROWS(SurfaceMesh(2, 0.0));
}

TEST_CASE(surface_mesh_neighbors_on_fine_grids) {
    // Enough cells for several threads, at an even and an odd depth.
    for (const int n : {9, 10}) {
        const SurfaceMesh mesh(n);
        bool right = true;
        for (std::size_t i = 0; i < mesh.size(); ++i) {
            const std::array<CellId, 3> nb = edge_neighbors(mesh.id(i));
            for (std::size_t e = 0; e < 3; ++e) right = right && mesh.neighbors(i)[e] == surface_index(nb[e]);
        }
        CHECK(right);
    }
}

TEST_CASE(surface_tiling_is_the_mesh_without_its_edges) {
    const SurfaceTiling tiling(7, 2.0);
    const SurfaceMesh mesh(7, 2.0);
    CHECK(tiling.depth() == 7 && tiling.radius() == 2.0 && tiling.size() == mesh.size());
    bool same = true;
    for (std::size_t i = 0; i < mesh.size(); ++i) {
        same = same && tiling.id(i) == mesh.id(i) && tiling.area(i) == mesh.area(i) &&
               (tiling.centroid(i) - mesh.centroid(i)).length() == 0.0 && tiling.neighbors(i) == mesh.neighbors(i);
    }
    CHECK(same);
    CHECK_THROWS(SurfaceTiling(-1));
    CHECK_THROWS(SurfaceTiling(2, 0.0));
}

TEST_CASE(surface_mesh_finds_cells) {
    for (const int n : {0, 1, 5, 8}) {
        const SurfaceMesh mesh = SurfaceMesh(n).scaled(3.0);
        auto same = [&](const Vec3& dir) { return mesh.cell_at(dir) == surface_index(locate_surface(dir, n)); };
        bool right = true;
        for (std::size_t i = 0; i < mesh.size(); ++i) {
            right = right && mesh.cell_at(mesh.centroid(i)) == i;
            // On the edges and corners too, where the rounding decides.
            const SphericalTri& t = mesh.tri(i);
            for (const Vec3& dir : {t.a, t.b, t.c, t.a + t.b, t.b + t.c * 0.3, (t.c + t.a).normalized()}) {
                right = right && same(dir);
            }
        }
        for (int i = 0; i < 2000; ++i) {
            const double z = -1.0 + 2.0 * (i + 0.5) / 2000.0;
            const double r = std::sqrt(1.0 - z * z);
            right = right && same(Vec3{r * std::cos(2.4 * i), r * std::sin(2.4 * i), z} * 5.0);
        }
        CHECK(right);
        CHECK(same({0.0, 0.0, 0.0}) && same({0.0, 0.0, -1.0}) && same({1.0, 1.0, 1.0}));
    }
}

TEST_CASE(surface_mesh_vertices) {
    for (int n = 0; n <= 5; ++n) {
        const SurfaceMesh mesh(n);
        CHECK(mesh.vertices().size() == mesh.size() / 2 + 2);  // Euler
        std::vector<double> field(mesh.size());
        double mean = 0.0;
        for (std::size_t i = 0; i < mesh.size(); ++i) {
            const SphericalTri& t = mesh.tri(i);
            const std::array<std::uint32_t, 3>& v = mesh.cell_vertices(i);
            CHECK((mesh.vertices()[v[0]] - t.a).length() < kEps);
            CHECK((mesh.vertices()[v[1]] - t.b).length() < kEps);
            CHECK((mesh.vertices()[v[2]] - t.c).length() < kEps);
            for (const std::uint32_t x : v) {
                const auto around = mesh.vertex_cells(x);
                CHECK(std::count(around.begin(), around.end(), i) == 1);
            }
            field[i] = std::sin(3.0 * static_cast<double>(i));
            mean += mesh.area(i) * field[i];
            // At a vertex only that vertex counts, and on an edge its ends do:
            // the cells on both sides read the same there.
            CHECK_NEAR(mesh.vertex_weights(i, t.b)[1], 1.0, 1e-12);
            const std::array<double, 3> w = mesh.vertex_weights(i, (t.b * 0.3 + t.c * 0.7).normalized());
            CHECK_NEAR(w[0], 0.0, 1e-12);
            CHECK_NEAR(w[0] + w[1] + w[2], 1.0, 1e-12);
        }
        // The vertices keep the field's mean.
        const std::vector<double> at = mesh.at_vertices(field);
        double kept = 0.0;
        for (std::size_t v = 0; v < at.size(); ++v) kept += mesh.vertex_area(v) / 3.0 * at[v];
        CHECK_NEAR(kept, mean, 1e-10);
        CHECK_NEAR(mesh.scaled(10.0).at_vertices(field)[3], at[3], 1e-12);
        CHECK_THROWS(mesh.at_vertices(std::vector<double>(3, 0.0)));
    }
}

TEST_CASE(surface_mesh_scaled_and_gradient) {
    const SurfaceMesh unit(6);
    const SurfaceMesh big = unit.scaled(1000.0);
    CHECK(big.radius() == 1000.0 && big.size() == unit.size());
    CHECK_NEAR(big.area(5), unit.area(5) * 1e6, 1e-9 * big.area(5));
    CHECK_NEAR(big.edges()[7].length, unit.edges()[7].length * 1000.0, 1e-9);
    CHECK(big.neighbors(9) == unit.neighbors(9));

    // A constant field has no gradient.
    const std::vector<double> flat(unit.size(), 3.5);
    double worst = 0.0;
    for (const Vec3& g : unit.gradient(flat)) worst = std::max(worst, g.length());
    CHECK(worst < 1e-9);

    // s = k·n has the gradient k − (k·n) n on the unit sphere, and 1/R of it
    // on a sphere of radius R.
    const Vec3 k{0.3, -0.5, 0.8};
    std::vector<double> s(unit.size());
    for (std::size_t i = 0; i < unit.size(); ++i) s[i] = dot(k, unit.centroid(i));
    const std::vector<Vec3> g = unit.gradient(s);
    const std::vector<Vec3> g_big = big.gradient(s);
    double error = 0.0;
    for (std::size_t i = 0; i < unit.size(); ++i) {
        const Vec3 n = unit.centroid(i);
        CHECK(std::abs(dot(g[i], n)) < 1e-12);  // tangent
        error += (g[i] - (k - n * dot(k, n))).length() / static_cast<double>(unit.size());
        CHECK((g_big[i] * 1000.0 - g[i]).length() < 1e-9);
    }
    CHECK(error < 0.015 * k.length());  // about 1% at depth 6, halving with each two levels
    CHECK_THROWS(unit.gradient(std::vector<double>(3, 0.0)));
}

TEST_CASE(base_triangle_axes_order_the_coordinates) {
    for (int b = 0; b < 48; ++b) {
        const Vec3 d = base_triangle(b).centroid();
        const auto axes = base_triangle_axes(b % 6);
        CHECK(std::abs(d[axes[0]]) > std::abs(d[axes[1]]) && std::abs(d[axes[1]]) > std::abs(d[axes[2]]));
        CHECK(base_triangle_of(d) == b % 6);
    }
    CHECK_THROWS(base_triangle_axes(6));
}

TEST_CASE(edges_match_lengths_and_neighbors) {
    for (const SurfaceCell& cell : surface_cells(3)) {
        const auto lengths = cell.tri.edge_lengths();
        const auto neighbors = edge_neighbors(cell.id);
        for (int e = 0; e < 3; ++e) {
            const auto [u, v] = cell.tri.edge(e);
            CHECK_NEAR(angle_between(u, v), lengths[static_cast<std::size_t>(e)], 1e-15);
            // The neighbour across edge e has both of its ends as corners.
            const SphericalTri o = surface_triangle(neighbors[static_cast<std::size_t>(e)]);
            int shared = 0;
            for (const Vec3& w : {o.a, o.b, o.c}) shared += (w - u).length() < 1e-12 || (w - v).length() < 1e-12;
            CHECK(shared == 2);
        }
    }
}

// ---------------------------------------------------------------------------
// CellId
// ---------------------------------------------------------------------------

TEST_CASE(cell_id_roundtrip) {
    std::mt19937_64 rng(42);
    for (int octant = 0; octant < 8; ++octant) {
        for (int base = 0; base < 6; ++base) {
            for (int depth : {0, 1, 7, 20, CellId::kMaxDepth}) {
                for (std::uint32_t shell : {0u, 1u, 1234u, CellId::kMaxShells - 1}) {
                    const std::uint64_t mask =
                        depth == 0 ? 0 : (~std::uint64_t{0} >> (64 - depth));
                    const std::uint64_t path = rng() & mask;
                    const CellId id = CellId::make(octant, base, depth, path, shell);
                    CHECK(id.is_valid());
                    CHECK(id.octant() == octant);
                    CHECK(id.base_triangle() == base);
                    CHECK(id.base_index() == octant * 6 + base);
                    CHECK(id.depth() == depth);
                    CHECK(id.path() == path);
                    CHECK(id.shell() == shell);
                    CHECK(CellId::from_raw(id.raw()) == id);
                    if (depth > 0) {
                        const CellId parent = id.parent();
                        CHECK(parent.child(id.child_at_level(depth)) == id);
                        CHECK(parent.shell() == shell);
                    }
                }
            }
        }
    }
    CHECK(!CellId{}.is_valid());
    CHECK(CellId{}.to_string() == "CellId(invalid)");
    CHECK(CellId::make(3, 5, 4, 0b0110, 2).to_string() == "O3.T5.D4:0110.S2");
    CHECK_THROWS(CellId::make(8, 0));
    CHECK_THROWS(CellId::make(0, 6));
    CHECK_THROWS(CellId::make(0, 0, 41));
    CHECK_THROWS(CellId::make(0, 0, 2, 0b100));
    CHECK_THROWS(CellId::make(0, 0, 0, 0, CellId::kMaxShells));
    CHECK_THROWS(CellId::make(0, 0).parent());
    // Raw value with out-of-range fields → invalid.
    CHECK(!CellId::from_raw(std::uint64_t{6} << CellId::kBaseShift).is_valid());
    CHECK(!CellId::from_raw((std::uint64_t{2} << CellId::kDepthShift) | 0b111).is_valid());
}

TEST_CASE(cell_ids_unique_per_level) {
    const auto cells = surface_cells(6);
    std::unordered_set<CellId> ids;
    for (const auto& c : cells) ids.insert(c.id);
    CHECK(ids.size() == cells.size());
}

// ---------------------------------------------------------------------------
// Point location: coverage and no overlap
// ---------------------------------------------------------------------------

TEST_CASE(octant_and_base_assignment) {
    for (int oct = 0; oct < 8; ++oct) {
        const Vec3 s{(oct & 1) ? -1.0 : 1.0, (oct & 2) ? -1.0 : 1.0, (oct & 4) ? -1.0 : 1.0};
        CHECK(octant_of(s) == oct);
        // One point in each of the 6 triangles: |x|,|y|,|z| in order (i, j, k).
        const std::array<std::array<double, 3>, 6> mags = {{
            {0.9, 0.5, 0.1}, {0.5, 0.9, 0.1}, {0.1, 0.9, 0.5},
            {0.1, 0.5, 0.9}, {0.5, 0.1, 0.9}, {0.9, 0.1, 0.5},
        }};
        for (int t = 0; t < 6; ++t) {
            const auto& m = mags[static_cast<std::size_t>(t)];
            const Vec3 p{s.x * m[0], s.y * m[1], s.z * m[2]};
            CHECK(base_triangle_of(p) == t);
            CHECK(base_triangle(oct, t).contains(p, -1e-9));  // strict interior
            const CellId id = locate_surface(p, 0);
            CHECK(id.octant() == oct && id.base_triangle() == t);
        }
    }
    // Points on axes and boundaries are assigned to a cell that contains them.
    for (const Vec3 p : {Vec3{1, 0, 0}, Vec3{0, -1, 0}, Vec3{0, 0, -1}, Vec3{1, 1, 0},
                         Vec3{-1, 1, -1}, Vec3{0, 1, 1}}) {
        for (int depth : {0, 3, 10}) {
            CHECK(surface_triangle(locate_surface(p, depth)).contains(p, 1e-12));
        }
    }
}

TEST_CASE(point_location_covers_sphere_without_overlap) {
    const auto dirs = random_directions(4000, 7);
    for (int depth : {0, 2, 4}) {
        const auto cells = surface_cells(depth);
        std::vector<int> hits(cells.size(), 0);
        std::array<int, 8> octant_hits{};
        for (const Vec3& d : dirs) {
            const CellId id = locate_surface(d, depth);
            CHECK(id.is_valid() && id.depth() == depth);
            CHECK(surface_triangle(id).contains(d, 1e-12));  // coverage
            ++octant_hits[static_cast<std::size_t>(id.octant())];
            // No overlap: no other triangle contains d in its strict interior.
            int strict = 0;
            for (std::size_t i = 0; i < cells.size(); ++i) {
                if (cells[i].tri.contains(d, -1e-12)) {
                    ++strict;
                    CHECK(cells[i].id == id);
                }
                if (cells[i].id == id) ++hits[i];
            }
            CHECK(strict <= 1);
        }
        for (const int h : octant_hits) CHECK(h > 0);
        if (depth == 0) {
            for (const int h : hits) CHECK(h > 0);  // all 48 regions receive points
        }
    }
}

TEST_CASE(cell_centroids_locate_back_to_their_cell) {
    for (int depth : {0, 1, 5, 7}) {
        for (const SurfaceCell& cell : surface_cells(depth)) {
            CHECK(locate_surface(cell.tri.centroid(), depth) == cell.id);
            CHECK(locate_surface(cell.tri.vertex_centroid(), depth) == cell.id);
        }
    }
    // High depth: round trip for a few points.
    for (const Vec3& d : random_directions(200, 99)) {
        const CellId id = locate_surface(d, 30);
        CHECK(locate_surface(surface_triangle(id).centroid(), 30) == id);
    }
}

// ---------------------------------------------------------------------------
// Radial shells
// ---------------------------------------------------------------------------

TEST_CASE(radial_constant_volume_and_linear) {
    {
        const RadialLayers layers(0.0, 1.0, 8, RadialMode::ConstantVolume);
        const double expected = 4.0 / 3.0 * kPi / 8.0;
        for (std::uint32_t s = 0; s < 8; ++s) CHECK_NEAR(layers.shell_volume(s), expected, 1e-14);
        CHECK_NEAR(layers.boundary(1), std::cbrt(1.0 / 8.0), 1e-15);
        CHECK(layers.boundary(0) == 0.0 && layers.boundary(8) == 1.0);
    }
    {
        const RadialLayers layers(0.5, 2.0, 5, RadialMode::ConstantVolume);
        const double total = 4.0 / 3.0 * kPi * (8.0 - 0.125);
        for (std::uint32_t s = 0; s < 5; ++s) CHECK_NEAR(layers.shell_volume(s), total / 5.0, 1e-12);
    }
    {
        const RadialLayers layers(0.2, 1.0, 4, RadialMode::Linear);
        for (std::uint32_t k = 0; k <= 4; ++k) CHECK_NEAR(layers.boundary(k), 0.2 + 0.2 * k, 1e-15);
    }
    CHECK_THROWS(RadialLayers(1.0, 1.0, 2, RadialMode::Linear));
    CHECK_THROWS(RadialLayers(-0.1, 1.0, 2, RadialMode::Linear));
    CHECK_THROWS(RadialLayers(0.0, 1.0, 0, RadialMode::Linear));
}

TEST_CASE(radial_shell_lookup_consistent_with_boundaries) {
    for (const RadialMode mode : {RadialMode::Linear, RadialMode::ConstantVolume}) {
        const RadialLayers layers(0.1, 3.0, 37, mode);
        for (std::uint32_t s = 0; s < 37; ++s) {
            const auto [ri, ro] = layers.shell_interval(s);
            CHECK(layers.shell_of(ri) == s);                        // inclusive start
            CHECK(layers.shell_of(0.5 * (ri + ro)) == s);
            CHECK(layers.shell_of(std::nextafter(ro, 0.0)) == s);   // exclusive end
        }
        CHECK(layers.shell_of(3.0) == 36u);                         // r_max included
        CHECK(!layers.shell_of(3.01).has_value());
        CHECK(!layers.shell_of(0.05).has_value());
        CHECK(!layers.shell_of(std::nan("")).has_value());
    }
}

// ---------------------------------------------------------------------------
// Volumetric cells
// ---------------------------------------------------------------------------

TEST_CASE(grid_volume_sum_and_counts) {
    GridConfig config;
    config.depth = 3;
    config.num_shells = 5;
    config.r_min = 0.3;
    config.radius = 2.0;
    const SphorexGrid grid(config);
    const auto cells = grid.cells();
    CHECK(cells.size() == grid.cell_count());
    CHECK(grid.cell_count() == 48u * 8u * 5u);
    CHECK(std::is_sorted(cells.begin(), cells.end(),
                         [](const SphorexCell& a, const SphorexCell& b) { return a.id < b.id; }));
    double volume = 0.0;
    for (const SphorexCell& c : cells) {
        volume += c.volume();
        CHECK(c.contains(c.representative_point()));
        CHECK(grid.point_to_cell(c.representative_point()) == c.id);
        const SphorexCell again = grid.cell(c.id);
        CHECK(again.r_inner == c.r_inner && again.r_outer == c.r_outer && again.tri.a == c.tri.a);
    }
    CHECK_NEAR(volume, 4.0 / 3.0 * kPi * (8.0 - 0.027), 1e-11);
    CHECK_THROWS(grid.cell(CellId::make(0, 0, 3, 0, 5)));
}

TEST_CASE(cell_centroid_matches_children) {
    // The parent's centroid is the volume-weighted mean of its children's.
    const SphorexGrid grid({1.0, 0.4, 3, RadialMode::Linear, 2});
    for (const SphorexCell& cell : grid.cells()) {
        const auto [t0, t1] = cell.tri.bisect();
        const SphorexCell c0{cell.id.child(0), t0, cell.r_inner, cell.r_outer};
        const SphorexCell c1{cell.id.child(1), t1, cell.r_inner, cell.r_outer};
        const Vec3 combined = (c0.centroid() * c0.volume() + c1.centroid() * c1.volume()) /
                              (c0.volume() + c1.volume());
        CHECK((combined - cell.centroid()).length() < 1e-13);
        CHECK(cell.contains(cell.centroid()));
    }
}

TEST_CASE(point_to_cell_3d) {
    std::mt19937_64 rng(3);
    std::uniform_real_distribution<double> radius(0.0, 1.0);
    const auto dirs = random_directions(3000, 11);
    for (const RadialMode mode : {RadialMode::Linear, RadialMode::ConstantVolume}) {
        const SphorexGrid grid({1.0, 0.0, 6, mode, 4});
        for (const Vec3& d : dirs) {
            const Vec3 p = d * radius(rng);
            const auto id = point_to_cell(p, 4, 6, mode);
            CHECK(id.has_value());
            if (!id) continue;
            CHECK(id == grid.point_to_cell(p));
            CHECK(grid.cell(*id).contains(p, 1e-12));
        }
    }
    CHECK(!point_to_cell({2.0, 0.0, 0.0}, 3, 4, RadialMode::Linear).has_value());
    CHECK(!point_to_cell({0.1, 0.0, 0.0}, 3, 4, RadialMode::Linear, 0.5, 1.0).has_value());
    const auto origin = point_to_cell({0.0, 0.0, 0.0}, 3, 4, RadialMode::Linear);
    CHECK(origin.has_value() && origin->shell() == 0u);
}

// ---------------------------------------------------------------------------
// Meshes
// ---------------------------------------------------------------------------

TEST_CASE(surface_mesh_structure) {
    MeshOptions options;
    options.tessellation = 5;
    const SphericalTri tri = base_triangle(2);
    const MeshData mesh = build_surface_mesh(tri, 3.0, options);
    CHECK(mesh.is_valid());
    CHECK(mesh.vertex_count() == 21u);    // (k+1)(k+2)/2
    CHECK(mesh.triangle_count() == 25u);  // k²
    for (std::size_t i = 0; i < mesh.vertex_count(); ++i) {
        CHECK_NEAR(mesh.positions[i].length(), 3.0, 1e-13);
        CHECK_NEAR(mesh.normals[i].length(), 1.0, 1e-14);
        CHECK(dot(mesh.normals[i], mesh.positions[i]) > 0.0);
        CHECK(mesh.uvs[i].u >= 0.0 && mesh.uvs[i].v >= 0.0 && mesh.uvs[i].u + mesh.uvs[i].v <= 1.0 + 1e-15);
    }
    // Counter-clockwise winding as seen from outside.
    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        const Vec3& p0 = mesh.positions[mesh.indices[t]];
        const Vec3& p1 = mesh.positions[mesh.indices[t + 1]];
        const Vec3& p2 = mesh.positions[mesh.indices[t + 2]];
        CHECK(dot(cross(p1 - p0, p2 - p0), p0) > 0.0);
    }
}

TEST_CASE(full_sphere_surface_mesh_area) {
    MeshOptions options;
    options.tessellation = 4;
    options.uv_mode = UvMode::Octahedral;
    const auto cells = surface_cells(3);
    const MeshData mesh = build_surface_mesh(cells, 1.0, options);
    CHECK(mesh.is_valid());
    CHECK(mesh.triangle_count() == cells.size() * 16u);
    for (const Vec2& uv : mesh.uvs) CHECK(uv.u >= 0.0 && uv.u <= 1.0 && uv.v >= 0.0 && uv.v <= 1.0);
    // The inscribed polyhedral mesh has slightly less area than 4π.
    const double area = mesh_area(mesh);
    CHECK(area < 4.0 * kPi && area > 0.998 * 4.0 * kPi);
}

TEST_CASE(cell_mesh_is_closed_and_outward) {
    MeshOptions options;
    options.tessellation = 16;
    for (const double r_inner : {0.0, 0.5}) {
        const SphorexCell cell{CellId::make(5, 3, 2, 0b10, 0), surface_triangle(CellId::make(5, 3, 2, 0b10)),
                               r_inner, 1.2};
        const MeshData mesh = build_cell_mesh(cell, options);
        CHECK(mesh.is_valid());
        // Divergence volume ≈ exact volume (flat facets slightly
        // underestimate it); positive ⇒ faces oriented outwards.
        const double v = mesh_signed_volume(mesh);
        CHECK(v > 0.0);
        CHECK(std::abs(v - cell.volume()) / cell.volume() < 2e-3);
        for (const Vec3& n : mesh.normals) CHECK_NEAR(n.length(), 1.0, 1e-14);
    }
    // A whole shell of closed cells adds up to the shell's volume.
    const SphorexGrid grid({1.0, 0.5, 2, RadialMode::ConstantVolume, 1});
    const auto cells = grid.cells();
    options.tessellation = 8;
    const MeshData all = build_cells_mesh(cells, options);
    CHECK(all.is_valid());
    CHECK_NEAR(mesh_signed_volume(all) / (4.0 / 3.0 * kPi * (1.0 - 0.125)), 1.0, 5e-3);

    std::ostringstream obj;
    write_obj(build_cell_mesh(cells.front(), {}), obj);
    CHECK(obj.str().find("\nf ") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Edge neighbours
// ---------------------------------------------------------------------------

TEST_CASE(edge_neighbors_are_symmetric_and_distinct) {
    for (int depth = 0; depth <= 6; ++depth) {
        for (const SurfaceCell& cell : surface_cells(depth)) {
            const CellId id = cell.id.with_shell(3);
            const auto n = edge_neighbors(id);
            CHECK(n[0] != n[1] && n[1] != n[2] && n[0] != n[2]);
            for (const CellId& other : n) {
                CHECK(other != id);
                CHECK(other.depth() == depth);
                CHECK(other.shell() == 3u);
                const auto back = edge_neighbors(other);
                CHECK(std::count(back.begin(), back.end(), id) == 1);
            }
            // The neighbour across edge b–c shares the vertices b and c.
            const SphericalTri t = surface_triangle(id);
            const SphericalTri across = surface_triangle(n[0]);
            int shared = 0;
            for (const Vec3& p : {across.a, across.b, across.c}) {
                if ((p - t.b).length() < 1e-12 || (p - t.c).length() < 1e-12) ++shared;
            }
            CHECK(shared == 2);
        }
    }
}
