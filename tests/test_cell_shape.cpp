// Tests of the shapes of cells: what each collapses, their rests, how they
// are kept, and the faces around them: closed around what is opaque, as
// much of it as the shapes say, and on a chunk's edge only where the cell
// across does not cover them.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

using namespace sphorex;

namespace {

constexpr std::uint8_t kAir = 0;
constexpr std::uint8_t kWater = 1;
constexpr std::uint8_t kRock = 2;

const ContentKinds& kinds() {
    static const ContentKinds k = terrain::deep_material_kinds();
    return k;
}

CellShape shape_of(int k) { return static_cast<CellShape>(k); }

/// A chunk of a ball of 1 km at depth 24 (cells of 2 m).
ChunkGeometry small_chunk(const DeepBall& ball) {
    return ball.geometry(ball.chunk_of(*ball.locate(Vec3{0.2, 0.7, 0.4}.normalized() * 950.0)));
}

/// Air all round a chunk.
ChunkHalo airy_halo(const ChunkGeometry& g) {
    const auto columns = g.columns.size();
    ChunkHalo halo;
    halo.above.assign(columns, kAir);
    halo.below.assign(columns, kAir);
    halo.sides.assign(chunk_topology(g.key.cell_depth() - g.key.triangle_depth()).borders.size() * g.layers(), kAir);
    return halo;
}

Vec3 point(const ChunkMesh& mesh, std::uint32_t i) {
    const auto& p = mesh.vertices[i].position;
    return {p[0], p[1], p[2]};
}

/// The volume a closed list of triangles holds, counter-clockwise from
/// outside.
double enclosed(const ChunkMesh& mesh, const std::vector<std::uint32_t>& list) {
    double v = 0.0;
    for (std::size_t t = 0; t < list.size(); t += 3) {
        v += dot(point(mesh, list[t]), cross(point(mesh, list[t + 1]), point(mesh, list[t + 2])));
    }
    return v / 6.0;
}

double area(const ChunkMesh& mesh, const std::vector<std::uint32_t>& list) {
    double a = 0.0;
    for (std::size_t t = 0; t < list.size(); t += 3) {
        const Vec3 p = point(mesh, list[t]);
        a += cross(point(mesh, list[t + 1]) - p, point(mesh, list[t + 2]) - p).length();
    }
    return a / 2.0;
}

double tetrahedron(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    return std::abs(dot(b - a, cross(c - a, d - a))) / 6.0;
}

/// The volume of a shape in a cell, from its corners: three tetrahedra of
/// its prism, relative to the chunk's origin.
double shape_volume(const ChunkGeometry& g, std::uint32_t column, std::uint32_t layer, CellShape s) {
    const SphericalTri& t = g.columns[column];
    const std::array<Vec3, 3> dirs{t.a, t.b, t.c};
    const CellHeights h = cell_heights(s);
    std::array<Vec3, 3> lo, hi;
    for (std::size_t k = 0; k < 3; ++k) {
        lo[k] = dirs[k] * g.radii[layer + h.bottom[k]] - g.origin;
        hi[k] = dirs[k] * g.radii[layer + h.top[k]] - g.origin;
    }
    return tetrahedron(lo[0], lo[1], lo[2], hi[2]) + tetrahedron(lo[0], lo[1], hi[1], hi[2]) +
           tetrahedron(lo[0], hi[0], hi[1], hi[2]);
}

/// Every triangle has an area and faces the way its normals say.
bool faces_its_normals(const ChunkMesh& mesh) {
    for (const std::vector<std::uint32_t>* list : {&mesh.opaque, &mesh.translucent}) {
        for (std::size_t t = 0; t < list->size(); t += 3) {
            const Vec3 p = point(mesh, (*list)[t]);
            const Vec3 n = cross(point(mesh, (*list)[t + 1]) - p, point(mesh, (*list)[t + 2]) - p);
            if (!(n.length() > 0.0)) return false;
            if (dot(n.normalized(), mesh.vertices[(*list)[t]].normal()) < 0.9) return false;
        }
    }
    return true;
}

}  // namespace

TEST_CASE(cell_shape_collapses_corners) {
    CHECK(kCellShapes == 13 && is_cell_shape(12));
    CHECK(collapsed_corners(CellShape::Normal) == 0u);
    CHECK(collapsed_corners(CellShape::TopA) == 1u && collapsed_corners(CellShape::TopCA) == 5u);
    CHECK(collapsed_corners(CellShape::BottomBC) == 6u);
    CHECK(cell_heights(CellShape::Normal) == CellHeights{});
    CHECK((cell_heights(CellShape::TopB) == CellHeights{{0, 0, 0}, {1, 0, 1}}));
    CHECK((cell_heights(CellShape::BottomCA) == CellHeights{{1, 0, 1}, {1, 1, 1}}));
    for (int k = 1; k < kCellShapes; ++k) {
        const CellShape s = shape_of(k);
        CHECK(is_top_shape(s) != is_bottom_shape(s));
        CHECK(shape_collapsing(collapsed_corners(s), is_top_shape(s)) == s);
        // The rest fills what the shape leaves: its bottom is the shape's
        // top, or its top the shape's bottom, and both make the prism.
        const CellShape r = *rest(s);
        CHECK(*rest(r) == s && is_top_shape(r) == is_bottom_shape(s));
        const CellHeights b = cell_heights(is_top_shape(s) ? s : r);
        const CellHeights c = cell_heights(is_top_shape(s) ? r : s);
        CHECK(b.top == c.bottom && b.bottom == CellHeights{}.bottom && c.top == CellHeights{}.top);
        CHECK(std::abs(volume_share(s) + volume_share(r) - 1.0) < 1e-12);
    }
    // The wet ones: as the top shapes in all but their water.
    for (int k = 0; k < kCellShapes; ++k) {
        const CellShape s = shape_of(k);
        const CellShape wet = wet_shape(s);
        CHECK(!is_wet_shape(s) && dry_shape(s) == s && dry_shape(wet) == s);
        CHECK(is_wet_shape(wet) == is_top_shape(s) && is_cell_shape(static_cast<std::uint8_t>(wet)));
        CHECK(is_top_shape(wet) == is_top_shape(s) && is_bottom_shape(wet) == is_bottom_shape(s));
        CHECK(collapsed_corners(wet) == collapsed_corners(s) && cell_heights(wet) == cell_heights(s));
        CHECK(rest(wet) == rest(s));
    }
    CHECK(!is_cell_shape(kCellShapesWithWet));
    CHECK(!rest(CellShape::Normal));
    CHECK(volume_share(CellShape::TopA) > 0.66 && volume_share(CellShape::BottomAB) < 0.34);
    // The ground by its corners: none under the top, some, or all.
    CHECK(top_shape(0) == CellShape::Normal);
    CHECK(top_shape(2) == CellShape::TopB && top_shape(3) == CellShape::TopAB);
    CHECK(!top_shape(7));
}

TEST_CASE(cell_shape_is_kept_with_the_cells) {
    std::mt19937_64 rng(5);
    ChunkCells cells;
    const std::uint32_t count = 4096;
    cells.cells.resize(count);
    cells.shapes.resize(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        cells.cells[i] = static_cast<std::uint8_t>(i / 700);
        cells.shapes[i] = i % 97 < 10 ? shape_of(static_cast<int>(rng() % kCellShapes)) : CellShape::Normal;
    }
    const PackedCells packed = PackedCells::pack(cells, count);
    const ChunkCells back = packed.unpack();
    CHECK(back.cells == cells.cells && back.shapes == cells.shapes);
    for (std::uint32_t i = 0; i < count; i += 13) CHECK(packed.shape_at(i) == cells.shapes[i]);
    CHECK_THROWS(packed.shape_at(count));
    // All Normal: no shapes kept.
    ChunkCells plain = cells;
    std::fill(plain.shapes.begin(), plain.shapes.end(), CellShape::Normal);
    CHECK(PackedCells::pack(plain, count).shape_values.empty());
    CHECK(!PackedCells::pack(plain, count).unpack().has_shapes());
    plain.compact();
    CHECK(!plain.has_shapes() && !plain.is_uniform());
    // Shapes in a chunk of one content.
    ChunkCells one;
    one.uniform = kRock;
    one.shapes = cells.shapes;
    const ChunkCells one_back = PackedCells::pack(one, count).unpack();
    CHECK(one_back.is_uniform() && one_back.uniform == kRock && one_back.shapes == one.shapes);
    one.compact();
    CHECK(one.has_shapes());
    ChunkCells wrong;
    wrong.shapes.resize(count - 1);
    CHECK_THROWS(PackedCells::pack(wrong, count));
}

TEST_CASE(cell_shape_faces_close_around_what_it_holds) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    std::mt19937_64 rng(17);
    constexpr std::uint32_t kLayer = 10;
    // Each shape alone, rock in air: as much as it says.
    double prism = 0.0;
    for (int k = 0; k < kCellShapes; ++k) {
        ChunkCells cells;
        cells.key = g.key;
        cells.cells.assign(g.cell_count(), kAir);
        cells.shapes.assign(g.cell_count(), CellShape::Normal);
        const std::uint32_t at = kLayer * columns + 1234;
        cells.cells[at] = kRock;
        cells.shapes[at] = shape_of(k);
        const ChunkMesh mesh = build_chunk_mesh(g, cells, airy_halo(g), kinds(), {.skirt_cells = 0});
        CHECK(mesh.translucent.empty() && faces_its_normals(mesh));
        const double v = enclosed(mesh, mesh.opaque);
        if (k == 0) prism = v;
        CHECK(std::abs(v - shape_volume(g, 1234, kLayer, shape_of(k))) < 1e-5 * prism);
        CHECK(std::abs(v / prism - volume_share(shape_of(k))) < 0.02);
        // Triangles: 2 caps and 3 walls of 2. A pyramid: a cap, the slope,
        // a wall and two halves; a tetrahedron: a cap, the slope and two
        // halves of walls.
        const int corners = std::popcount(collapsed_corners(shape_of(k)));
        CHECK(mesh.opaque.size() == 3u * (corners == 0 ? 8u : corners == 1 ? 6u : 4u));
    }
    // A layer of rock of random shapes in air: closed, and as much as all
    // of them.
    for (int trial = 0; trial < 3; ++trial) {
        ChunkCells cells;
        cells.key = g.key;
        cells.cells.assign(g.cell_count(), kAir);
        cells.shapes.assign(g.cell_count(), CellShape::Normal);
        double expected = 0.0;
        for (std::uint32_t j = 0; j < columns; ++j) {
            if (rng() % 4 == 0) continue;
            const CellShape s = shape_of(static_cast<int>(rng() % kCellShapes));
            cells.cells[kLayer * columns + j] = kRock;
            cells.shapes[kLayer * columns + j] = s;
            expected += shape_volume(g, j, kLayer, s);
        }
        const ChunkMesh mesh = build_chunk_mesh(g, cells, airy_halo(g), kinds(), {.skirt_cells = 0});
        CHECK(faces_its_normals(mesh));
        CHECK(std::abs(enclosed(mesh, mesh.opaque) - expected) < 1e-5 * expected);
        // Under water: the rock is as much, and the rests of its top shapes
        // are water.
        for (std::uint32_t j = 0; j < columns; ++j) cells.cells[(kLayer + 1) * columns + j] = kWater;
        const ChunkMesh wet = build_chunk_mesh(g, cells, airy_halo(g), kinds(), {.skirt_cells = 0});
        CHECK(faces_its_normals(wet) && !wet.translucent.empty());
        CHECK(std::abs(enclosed(wet, wet.opaque) - expected) < 1e-5 * expected);
    }
    // Shapes of rock in rock: nothing.
    ChunkCells rock;
    rock.key = g.key;
    rock.uniform = kRock;
    rock.shapes.assign(g.cell_count(), CellShape::TopA);
    ChunkHalo halo = airy_halo(g);
    std::fill(halo.above.begin(), halo.above.end(), kRock);
    std::fill(halo.below.begin(), halo.below.end(), kRock);
    std::fill(halo.sides.begin(), halo.sides.end(), kRock);
    CHECK(build_chunk_mesh(g, rock, halo, kinds()).empty());
    // Over the chunk's top, the rest holds what the halo says is over it.
    std::fill(halo.above.begin(), halo.above.end(), kAir);
    const ChunkMesh topped = build_chunk_mesh(g, rock, halo, kinds(), {.skirt_cells = 0});
    CHECK(!topped.empty() && faces_its_normals(topped));
}

TEST_CASE(cell_shape_holds_two_contents) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const auto count = static_cast<std::uint32_t>(g.cell_count());
    constexpr std::uint8_t kOther = kRock + 1;  // opaque too
    constexpr std::uint32_t kLayer = 10;
    std::mt19937_64 rng(5);
    ContentKinds of = kinds();
    of[kOther] = ContentKind::Opaque;
    // One of two solids in air: the whole prism, and faces of both.
    for (int k = 1; k < kCellShapes; ++k) {
        ChunkCells cells;
        cells.key = g.key;
        cells.set(kLayer * columns + 1234, {kRock, shape_of(k), kOther}, count);
        const ChunkMesh mesh = build_chunk_mesh(g, cells, airy_halo(g), of, {.skirt_cells = 0});
        const double prism = shape_volume(g, 1234, kLayer, CellShape::Normal);
        CHECK(faces_its_normals(mesh) && std::abs(enclosed(mesh, mesh.opaque) - prism) < 1e-5 * prism);
        for (const std::uint8_t c : {kRock, kOther}) {
            CHECK(std::ranges::any_of(mesh.vertices, [&](const ChunkVertex& v) { return v.contents() == c; }));
        }
        // It is kept, packed and not.
        const ChunkCells back = PackedCells::pack(cells, count).unpack();
        CHECK(back.rests == cells.rests && back.fill_at(kLayer * columns + 1234) == cells.fill_at(kLayer * columns + 1234));
        CHECK((PackedCells::pack(cells, count).fill_at(kLayer * columns + 1234) == CellFill{kRock, shape_of(k), kOther}));
        cells.set(kLayer * columns + 1234, {kRock}, count);
        cells.compact();
        CHECK(cells.rests.empty() && !cells.has_shapes());
    }
    // Two layers of random ones, some with air of their own in their rests, so
    // that those one over the other give each other what they have there:
    // closed, and as much as is solid.
    for (int trial = 0; trial < 4; ++trial) {
        ChunkCells cells;
        cells.key = g.key;
        cells.cells.assign(count, kAir);
        double expected = 0.0;
        for (std::uint32_t l = kLayer; l < kLayer + 2; ++l) {
            for (std::uint32_t j = 0; j < columns; ++j) {
                const CellShape s = shape_of(static_cast<int>(rng() % kCellShapes));
                const bool other = rng() % 2 == 0;
                if (s == CellShape::Normal) {
                    cells.set(l * columns + j, {kRock}, count);
                } else {
                    cells.set(l * columns + j, {kRock, s, other ? kOther : kAir}, count);
                }
                expected += shape_volume(g, j, l, s);
                if (other && s != CellShape::Normal) expected += shape_volume(g, j, l, *rest(s));
            }
        }
        const ChunkMesh mesh = build_chunk_mesh(g, cells, airy_halo(g), of, {.skirt_cells = 0});
        CHECK(faces_its_normals(mesh));
        CHECK(std::abs(enclosed(mesh, mesh.opaque) - expected) < 1e-5 * expected);
    }
}

TEST_CASE(cell_shape_skirts_hang_from_the_slopes) {
    // Rock up to a layer, all round, its top cells sloping down at some of
    // their corners: the skirts add walls under the slopes alone.
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    const std::uint32_t layers = g.layers();
    constexpr std::uint32_t kLayer = 7;
    const double cell = g.radii[1] - g.radii[0];
    const auto [j, e] = topology.borders[100];
    const auto [u, v] = g.columns[j].edge(e);
    const auto at_u = static_cast<unsigned>((e + 1) % 3), at_v = static_cast<unsigned>((e + 2) % 3);
    ChunkCells cells;
    cells.key = g.key;
    cells.cells.assign(g.cell_count(), kAir);
    std::fill_n(cells.cells.begin(), std::size_t{kLayer + 1} * columns, kRock);
    ChunkHalo halo = airy_halo(g);
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        std::fill_n(halo.sides.begin() + static_cast<std::ptrdiff_t>(i * layers), kLayer + 1, kRock);
    }
    const double r0 = g.radii[kLayer - 1], r1 = g.radii[kLayer], r2 = g.radii[kLayer + 1];
    const auto quad = [&](double lo, double hi) {
        return cross(v * lo - u * lo, u * hi - u * lo).length() / 2.0 + cross(v * hi - v * lo, u * hi - v * lo).length() / 2.0;
    };
    const double slope = cross(v * r1 - u * r1, v * r2 - u * r1).length() / 2.0;
    const auto skirts = [&](unsigned lowered) {
        cells.shapes.assign(g.cell_count(), CellShape::Normal);
        if (lowered != 0) cells.shapes[kLayer * columns + j] = *shape_collapsing(lowered, true);
        const ChunkMesh with = build_chunk_mesh(g, cells, halo, kinds());
        const ChunkMesh without = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
        for (const ChunkVertex& w : with.vertices) {
            // Those over the edge's lowered ends stand no higher than them.
            const Vec3 at = g.origin + Vec3{w.position[0], w.position[1], w.position[2]};
            const double k = 1.0 / w.normal().length() - 1.0;
            CHECK(at.length() + std::round(k) * cell < r2 + 0.01 * cell);
        }
        return area(with, with.opaque) - area(without, without.opaque);
    };
    const double whole = skirts(0);
    const double tolerance = 1e-3 * quad(r1, r2);
    CHECK(whole > quad(r0, r2));
    CHECK(std::abs(whole - skirts(1u << at_u) - (quad(r1, r2) - slope)) < tolerance);
    CHECK(std::abs(whole - skirts(1u << at_v) - (quad(r1, r2) - slope)) < tolerance);
    CHECK(std::abs(whole - skirts((1u << at_u) | (1u << at_v)) - quad(r1, r2)) < tolerance);
}

TEST_CASE(cell_shape_faces_on_a_chunks_edge) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    const std::uint32_t layers = g.layers();
    constexpr std::uint32_t kLayer = 7;
    for (const std::size_t border : {std::size_t{0}, std::size_t{100}, topology.borders.size() - 1}) {
        const auto [j, e] = topology.borders[border];
        const auto [u, v] = g.columns[j].edge(e);
        ChunkCells cells;
        cells.key = g.key;
        cells.cells.assign(g.cell_count(), kAir);
        cells.cells[kLayer * columns + j] = kRock;
        ChunkHalo halo = airy_halo(g);
        for (std::size_t i = 0; i < topology.borders.size(); ++i) {
            halo.across.push_back(cell_across(ball, g, topology.borders[i].first, topology.borders[i].second));
        }
        const ChunkMesh alone = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
        // The cell across, in its own chunk: its corner at u.
        const ChunkCell& across = halo.across[border];
        const SphericalTri t = ball.geometry(across.key).columns[across.local % across.key.columns()];
        const std::array<Vec3, 3> corners{t.a, t.b, t.c};
        std::size_t at_u = 0;
        for (std::size_t k = 1; k < 3; ++k) {
            if (dot(corners[k], u) > dot(corners[at_u], u)) at_u = k;
        }
        const double ri = g.radii[kLayer], ro = g.radii[kLayer + 1];
        const double wall = cross(v * ri - u * ri, u * ro - u * ri).length() / 2.0 +
                            cross(v * ro - v * ri, u * ro - v * ri).length() / 2.0;
        // Rock across, with its top lowered at u: it covers the triangle of
        // the wall under its slope, (u, v) at the bottom and v at the top.
        halo.sides[border * layers + kLayer] = kRock;
        halo.side_shapes.assign(halo.sides.size(), CellShape::Normal);
        halo.side_rests.assign(halo.sides.size(), kAir);
        halo.side_shapes[border * layers + kLayer] = *shape_collapsing(1u << at_u, true);
        const ChunkMesh covered = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
        const double under_slope = cross(v * ri - u * ri, v * ro - u * ri).length() / 2.0;
        CHECK(faces_its_normals(covered));
        CHECK(std::abs(area(alone, alone.opaque) - area(covered, covered.opaque) - under_slope) < 1e-4 * wall);
        // Normal across: none of the wall.
        halo.side_shapes[border * layers + kLayer] = CellShape::Normal;
        const ChunkMesh closed = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
        CHECK(std::abs(area(alone, alone.opaque) - area(closed, closed.opaque) - wall) < 1e-4 * wall);
        // Its bottom raised at u, and the rest of air: the part of the wall
        // over the slope, (u, v) at the top and v at the bottom.
        halo.side_shapes[border * layers + kLayer] = *shape_collapsing(1u << at_u, false);
        const ChunkMesh hanging = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
        const double over_slope = cross(u * ro - v * ri, v * ro - v * ri).length() / 2.0;
        CHECK(std::abs(area(alone, alone.opaque) - area(hanging, hanging.opaque) - over_slope) < 1e-4 * wall);
    }
    // Shapes across need the cells across and what their rests hold.
    ChunkCells cells;
    cells.key = g.key;
    cells.uniform = kAir;
    ChunkHalo halo = airy_halo(g);
    halo.side_shapes.assign(halo.sides.size(), CellShape::TopA);
    CHECK_THROWS(build_chunk_mesh(g, cells, halo, kinds()));
}
