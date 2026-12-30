// Tests of the deep ball: its shells and depths at any depth,
// its cells located to the metre on a planet, and its chunks at every level.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex_test;

namespace {

constexpr double kEarth = 6.371e6;  // m

/// Every cell of the ball: each shell's triangles at its depth.
std::vector<DeepCellId> all_cells(const DeepBall& ball) {
    std::vector<DeepCellId> cells;
    for (int d = 0; d <= ball.depth(); ++d) {
        const auto [first, end] = ball.band(d);
        for (std::uint32_t shell = first; shell < end; ++shell) {
            for (int base = 0; base < quad_bases(d); ++base) {
                for (std::uint64_t path = 0; path < (std::uint64_t{1} << quad_bits(d)); ++path) {
                    cells.push_back({path, shell, static_cast<std::uint8_t>(base), static_cast<std::uint8_t>(d)});
                }
            }
        }
    }
    return cells;
}

/// A triangle of a depth down a random path.
SphericalTri random_triangle(int depth, std::mt19937_64& rng) {
    SphericalTri tri = base_triangle(static_cast<int>(rng() % 48));
    for (int d = 0; d < depth; ++d) {
        const auto [c0, c1] = tri.bisect();
        tri = (rng() & 1u) != 0 ? c1 : c0;
    }
    return tri;
}

}  // namespace

TEST_CASE(fine_triangle_area_keeps_its_digits) {
    for (int d = 0; d <= 10; ++d) {
        for (const SphericalTri& t : subdivide(base_triangle(5), std::min(d, 6))) {
            CHECK_NEAR(fine_triangle_area(t) / t.area(), 1.0, 1e-12);
        }
    }
    // Deep down, the two halves still add up to the whole, to 1e-8 (with the
    // triple product of the corners, 0.6 % off at depth 45 and 50 % at 52).
    std::mt19937_64 rng(3);
    for (const int depth : {30, 40, 45, 50, kMaxDeepDepth}) {
        for (int k = 0; k < 50; ++k) {
            const SphericalTri t = random_triangle(depth, rng);
            const auto [c0, c1] = t.bisect();
            const double whole = fine_triangle_area(t);
            CHECK(whole > 0.0);
            CHECK_NEAR((fine_triangle_area(c0) + fine_triangle_area(c1)) / whole, 1.0, 2e-8);
            CHECK_NEAR(whole / (4.0 * kPi / 48.0 * std::ldexp(1.0, -depth)), 1.0, 0.5);
        }
    }
}

TEST_CASE(path_quad_walks_as_cell_ids_do) {
    std::mt19937_64 rng(7);
    for (int depth = 0; depth <= 20; ++depth) {
        for (int i = 0; i < 20; ++i) {
            const int base = static_cast<int>(rng() % static_cast<unsigned>(quad_bases(depth)));
            const std::uint64_t path = rng() & ((std::uint64_t{1} << quad_bits(depth)) - 1);
            CHECK(path_quad(base, depth, path).at == surface_quad(CellId::make(base, depth, path)).at);
        }
    }
    CHECK(path_triangle(3, kMaxDeepDepth, (std::uint64_t{1} << kMaxDeepDepth) - 1).a.length() > 0.0);
    CHECK_THROWS(path_triangle(-1, 0, 0));
    CHECK_THROWS(path_triangle(kBaseTriangles, 0, 0));
    CHECK_THROWS(path_triangle(0, kMaxDeepDepth + 1, 0));
    CHECK_THROWS(path_triangle(0, 3, 8));
}

TEST_CASE(deep_ball_bounds_with_a_known_quad) {
    const DeepBall ball({.radius = 6.371e6, .depth = 45});
    const DeepCellId id = *ball.locate(Vec3{0.3, -0.8, 0.5}.normalized() * 6.37e6);
    for (int level = 0; level <= kMaxChunkLevel; level += 5) {
        const ChunkKey key = ball.chunk_of(id, level);
        const ChunkBounds a = ball.bounds(key);
        const ChunkBounds b = ball.bounds(key, path_quad(key.base, key.quad_depth(), key.path));
        CHECK(a.key == b.key && a.first_shell == b.first_shell && a.end_shell == b.end_shell);
        CHECK(a.r_inner == b.r_inner && a.r_outer == b.r_outer);
        CHECK(a.quad.at == b.quad.at && a.quad.apex == b.quad.apex);
    }
    ChunkKey bad = ball.chunk_of(id, 0);
    bad.group = ball.band_chunks(bad.depth, 0);
    CHECK_THROWS(ball.bounds(bad, path_quad(0, 0, 0)));
}

TEST_CASE(deep_ball_locates_its_cells) {
    const DeepBall ball({.radius = 2.0, .depth = 9});
    std::mt19937_64 rng(5);
    std::uniform_real_distribution<double> radius(0.0, 2.0);
    for (const Vec3& dir : random_directions(3000, 17)) {
        const double r = radius(rng);
        const std::optional<DeepCellId> id = ball.locate(dir * r);
        CHECK(id && ball.is_cell(*id));
        CHECK(id && r >= ball.boundary(id->shell) && r <= ball.boundary(id->shell + 1));
        CHECK(id && std::ranges::any_of(ball.quad(*id).halves(), [&](const SphericalTri& t) { return t.contains(dir, 1e-9); }));
    }
    CHECK(!ball.locate({0.0, 0.0, 2.1}).has_value());
    const std::optional<DeepCellId> centre = ball.locate({0.0, 0.0, 0.0});
    CHECK(centre && centre->shell == 0 && centre->depth == 0);
}

TEST_CASE(deep_ball_cells_of_a_metre_on_the_earth) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    const std::uint32_t m = ball.num_shells();
    CHECK(m > 7'000'000u && m < 7'200'000u);
    CHECK(ball.shell_thickness() > 0.85 && ball.shell_thickness() < 0.95);
    CHECK(ball.shell_depth(m - 1) == 45);
    // The cells stay at depth 45 down to R/2^¼ (1013 km), where depth 44's
    // edges get nearer by ratio, and those stay at 44 down to R/2^¾.
    const auto [first, end] = ball.band(45);
    CHECK(end == m);
    CHECK(std::abs(static_cast<double>(first) / m - std::pow(2.0, -0.25)) < 0.005);
    CHECK(std::abs(static_cast<double>(ball.band(44).first) / m - std::pow(2.0, -0.75)) < 0.005);

    std::mt19937_64 rng(9);
    std::uniform_real_distribution<double> height(-5000.0, 0.0);
    for (const Vec3& dir : random_directions(500, 23)) {
        const double r = kEarth + height(rng);
        const std::optional<DeepCellId> id = ball.locate(dir * r);
        CHECK(id.has_value());
        if (!id) continue;
        CHECK(ball.is_cell(*id));
        CHECK(id->depth == 45);
        CHECK(ball.boundary(id->shell) <= r && r < ball.boundary(id->shell + 1));
        const SphericalQuad quad = ball.quad(*id);
        CHECK(fine_contains(quad, dir));
        for (int e = 0; e < 4; ++e) {
            const auto [from, to] = quad.edge(e);
            CHECK((to - from).length() * kEarth > 0.5 && (to - from).length() * kEarth < 1.3);
        }

        // Its chunk holds it, at the same local index both ways.
        const ChunkKey key = ball.chunk_of(*id);
        CHECK(ball.is_chunk(key));
        const std::uint32_t local = ball.local_index(*id);
        CHECK(local < kChunkCells);
        CHECK(ball.cell_at(key, local) == *id);
        const ChunkGeometry g = ball.geometry(key);
        CHECK(g.columns.size() == kChunkColumns);
        CHECK(g.columns[local % key.columns()].at == quad.at);
        const std::uint32_t layer = local / key.columns();
        CHECK(g.radii[layer] <= r && r < g.radii[layer + 1]);
        // Local positions: small, and as far apart as the cell is wide.
        const Vec3 at = g.local(dir, r);
        CHECK(at.length() < 200.0);
        CHECK(std::abs((g.local(quad.at[0], r) - g.local(quad.at[1], r)).length() - (quad.at[0] - quad.at[1]).length() * r) < 1e-6);
    }
}

TEST_CASE(deep_ball_chunks_of_every_level) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    std::mt19937_64 rng(13);
    std::uniform_real_distribution<double> height(-20000.0, 0.0);
    for (const Vec3& dir : random_directions(100, 29)) {
        const double r = kEarth + height(rng);
        const DeepCellId id = *ball.locate(dir * r);
        for (int level = 0; level <= kMaxChunkLevel; ++level) {
            const ChunkKey key = ball.chunk_of(id, level);
            CHECK(ball.is_chunk(key));
            CHECK(key.cell_depth() == std::max(1, 45 - 2 * level));
            const ChunkGeometry g = ball.geometry(key);
            CHECK(g.cell_shells == (1u << level));
            const std::uint32_t local = ball.local_index(id, level);
            CHECK(local < g.cell_count());
            CHECK(fine_contains(g.columns[local % key.columns()], dir));
            const std::uint32_t layer = local / key.columns();
            CHECK(g.radii[layer] <= r && r < g.radii[layer + 1]);
            // Each level's chunk holds the finer one's.
            if (level > 0) {
                const ChunkGeometry finer = ball.geometry(ball.chunk_of(id, level - 1));
                CHECK(fine_contains(g.quad, finer.quad.middle()));
                CHECK(g.first_shell <= finer.first_shell && finer.end_shell <= g.end_shell);
            }
        }
        CHECK_THROWS(ball.chunk_of(id, kMaxChunkLevel + 1));
    }
}

TEST_CASE(deep_ball_chunks_partition_the_ball) {
    // Every cell in exactly one chunk of level 0, at its own local index.
    const DeepBall ball({.radius = 1.0, .depth = 8});
    const std::vector<DeepCellId> every = all_cells(ball);
    std::set<std::pair<ChunkKey, std::uint32_t>> places;
    std::unordered_set<ChunkKey> chunks;
    for (const DeepCellId& id : every) {
        const ChunkKey key = ball.chunk_of(id);
        const std::uint32_t local = ball.local_index(id);
        CHECK(places.insert({key, local}).second);
        chunks.insert(key);
        CHECK(ball.cell_at(key, local) == id);
    }
    // And the chunks of each level, cell by cell, fill the whole ball.
    for (int level = 0; level <= 4; ++level) {
        std::size_t cells = 0;
        double volume = 0.0;
        std::size_t count = 0;
        for (int d = 0; d <= ball.depth(); ++d) {
            if (ball.band(d).first == ball.band(d).second) continue;
            const int t = std::max(d & 1, d - 2 * level - kChunkColumnDepth);  // as quad_depth()
            for (std::uint32_t group = 0; group < ball.band_chunks(d, level); ++group) {
                for (int base = 0; base < quad_bases(t); ++base) {
                    for (std::uint64_t path = 0; path < (std::uint64_t{1} << quad_bits(t)); ++path) {
                        const ChunkKey key{path, group, static_cast<std::uint8_t>(base), static_cast<std::uint8_t>(d),
                                           static_cast<std::uint8_t>(level)};
                        CHECK(ball.is_chunk(key));
                        const ChunkGeometry g = ball.geometry(key);
                        cells += g.cell_count();
                        ++count;
                        for (const SphericalQuad& col : g.columns) {
                            const double ro = g.r_outer(), ri = g.r_inner();
                            volume += col.area() * (ro * ro * ro - ri * ri * ri) / 3.0;
                        }
                    }
                }
            }
        }
        CHECK_NEAR(volume, 4.0 / 3.0 * kPi, 1e-10);
        if (level == 0) {
            CHECK(cells == every.size());
            CHECK(count == chunks.size());
        }
    }
}

TEST_CASE(deep_ball_cells_of_every_level) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    std::mt19937_64 rng(31);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::set<std::size_t> sizes;
    for (const Vec3& dir : random_directions(30, 32)) {
        // Near the top, in the middle and in the core.
        for (const double r : {kEarth * (1.0 - 1e-5 * unit(rng)), kEarth * 0.6 * unit(rng), 1000.0 * unit(rng)}) {
            const DeepCellId id = *ball.locate(dir * r);
            ChunkCell cell = ball.cell_of(id);
            CHECK(ball.first_cell(cell) == id);
            for (int level = 1; level <= kMaxChunkLevel; ++level) {
                const ChunkCell parent = ball.parent_cell(cell);
                CHECK(parent == ball.cell_of(id, level));
                CHECK(ball.cell_of(ball.first_cell(parent), level) == parent);
                // Its shells: from its first cell's, 2^level of them or fewer
                // at the top of the band, among them the cell's.
                const auto [first, end] = ball.cell_shells(parent);
                CHECK(first == ball.first_cell(parent).shell);
                CHECK(first <= id.shell && id.shell < end);
                CHECK(end - first <= (1u << level) && end <= ball.band(id.depth).second);
                CHECK(end - first == (1u << level) || end == ball.band(id.depth).second);
                // Its children are those whose parent it is, among them the
                // one the cell is in.
                const std::vector<ChunkCell> children = ball.child_cells(parent);
                sizes.insert(children.size());
                CHECK(std::is_sorted(children.begin(), children.end()));
                CHECK(std::binary_search(children.begin(), children.end(), cell));
                std::uint32_t shells = 0;
                for (const ChunkCell& child : children) {
                    CHECK(ball.parent_cell(child) == parent);
                    const auto [cf, ce] = ball.cell_shells(child);
                    CHECK(cf >= first && ce <= end);
                    if (ball.first_cell(child).path == ball.first_cell(children.front()).path) {
                        shells += ce - cf;  // those of one column
                    }
                }
                CHECK(shells == end - first);
                cell = parent;
            }
            CHECK_THROWS(ball.parent_cell(cell));
            CHECK_THROWS(ball.cell_shells({cell.key, ball.cell_count(cell.key)}));
        }
    }
    CHECK(sizes.contains(8u) && sizes.contains(4u));  // where a band ends, of one layer
    // Every child cell of a chunk's cells, once: they are its children's cells.
    const ChunkKey key = ball.chunk_of(*ball.locate(Vec3{0.3, 0.4, 0.5}.normalized() * kEarth * 0.999), 1);
    std::size_t total = 0;
    for (std::uint32_t local = 0; local < ball.cell_count(key); ++local) {
        total += ball.child_cells({key, local}).size();
    }
    std::size_t expected = 0;
    for (const ChunkKey& child : ball.child_chunks(key)) expected += ball.cell_count(child);
    CHECK(total == expected);
    CHECK(ball.cell_count(key) == ball.geometry(key).cell_count());
    CHECK(!ball.is_chunk_cell({key, ball.cell_count(key)}));
    CHECK_THROWS(ball.child_cells({ball.chunk_of(*ball.locate(Vec3{1, 0, 0} * kEarth * 0.5)), 0}));
}

TEST_CASE(deep_ball_checks) {
    CHECK_THROWS(DeepBall({.depth = kMaxDeepDepth + 1}));
    CHECK_THROWS(DeepBall({.radius = 0.0}));
    CHECK(DeepBall({.radius = kEarth, .depth = kMaxDeepDepth}).num_shells() > 50'000'000u);
    const DeepBall ball({.radius = 1.0, .depth = 30});
    const std::uint32_t top = ball.num_shells() - 1;
    CHECK(ball.is_cell({0, top, 0, 30}));
    CHECK(!ball.is_cell({0, top, 0, 29}));
    CHECK(!ball.is_cell({0, top, 24, 30}));
    CHECK(!ball.is_cell({std::uint64_t{1} << 30, top, 0, 30}));
    CHECK(!ball.is_cell({0, top + 1, 0, 30}));
    CHECK(!ball.is_chunk({0, 0, 0, 30, kMaxChunkLevel + 1}));
    CHECK(!ball.is_chunk({0, ball.band_chunks(30, 0), 0, 30, 0}));
    CHECK(!ball.is_chunk({std::uint64_t{1} << 18, 0, 0, 30, 0}));
    CHECK(ball.is_chunk({(std::uint64_t{1} << 18) - 1, 0, 0, 30, 0}));
    const ChunkKey coarse = ball.chunk_of({0, top, 0, 30}, 2);
    CHECK_THROWS(ball.cell_at(coarse, 0));
    CHECK_THROWS(ball.cell_at(ball.chunk_of({0, top, 0, 30}), kChunkCells));
    CHECK_THROWS(ball.quad({0, top, 0, 29}));
    CHECK_THROWS(ball.shell_depth(top + 1));
}
