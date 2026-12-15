// Tests of the ground of a deep ball: continuous to the millimetre, the same
// at every level but for its smallest waves, within its bounds, and the
// cells of its chunks as those bounds say.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <random>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr double kEarth = 6.371e6;  // m

/// The Earth at depth 45 (cells of 0.9 m), with 20 km of sky.
const DeepTerrain& earth() {
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    return terrain;
}

/// A point of a triangle, from two numbers in [0, 1).
Vec3 point_in(const SphericalTri& t, double u, double v) {
    if (u + v > 1.0) {
        u = 1.0 - u;
        v = 1.0 - v;
    }
    return (t.a * (1.0 - u - v) + t.b * u + t.c * v).normalized();
}

/// The most the octaves past a level's may add.
double finer_than(const DeepTerrain& terrain, int level) {
    double sum = 0.0;
    double amplitude = terrain.params().detail_amplitude_m;
    for (int k = 0; k < terrain.detail_octaves(0); ++k) {
        if (k >= terrain.detail_octaves(level)) sum += kNoiseBound * amplitude;
        amplitude *= terrain.params().detail_gain;
    }
    return sum;
}

}  // namespace

TEST_CASE(deep_terrain_set_up) {
    const DeepTerrain& terrain = earth();
    CHECK(terrain.tectonic_depth() == 17);  // triangles of 14.7 km
    CHECK(terrain.detail_octaves(0) == 15);  // 50 km down to 3 m, over cells of 0.9 m
    for (int level = 1; level <= kMaxChunkLevel; ++level) {
        CHECK(terrain.detail_octaves(level) == std::max(0, terrain.detail_octaves(level - 1) - 1));
    }
    // The plates never reach past what their parameters allow.
    const auto [low, high] = terrain.tectonic_range_m();
    for (const Vec3& dir : random_directions(20'000, 3)) {
        const double e = terrain.tectonics().sample(dir).elevation_km * 1000.0;
        CHECK(e >= low && e <= high);
    }
    CHECK_THROWS(terrain.detail_octaves(kMaxChunkLevel + 1));
    DeepTerrainParams bad;
    bad.detail_gain = 1.0;
    CHECK_THROWS(DeepTerrain(DeepBall({.radius = kEarth + 1000.0, .depth = 20}), bad));
    CHECK_THROWS(DeepTerrain(DeepBall({.radius = kEarth - 1000.0, .depth = 20}), DeepTerrainParams{}));
}

TEST_CASE(deep_terrain_is_continuous) {
    const DeepTerrain& terrain = earth();
    // Across the edges of the plates' triangles, a nanoradian apart (6 mm).
    std::mt19937_64 rng(4);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (const Vec3& dir : random_directions(300, 5)) {
        const int base = octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir);
        SphericalTri t = base_triangle(base);
        for (int d = 0; d < terrain.tectonic_depth(); ++d) {
            const auto [c0, c1] = t.bisect();
            t = c0.contains(dir) ? c0 : c1;
        }
        const auto [u, v] = t.edge(static_cast<int>(rng() % 3));
        const Vec3 on = slerp(u, v, unit(rng));
        const Vec3 across = cross(u, v).normalized() * 1e-9;
        const double a = terrain.elevation((on + across).normalized(), 0);
        const double b = terrain.elevation((on - across).normalized(), 0);
        CHECK(std::abs(a - b) < 0.01);
    }
    // And across the edges of base triangles and octants.
    for (const Vec3& on : {Vec3{1.0, 1.0, 0.3}, Vec3{1.0, 0.0, 0.4}, Vec3{-0.7, 0.2, 0.0}}) {
        for (const Vec3& off : {Vec3{1.0, -1.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}}) {
            const Vec3 n = on.normalized();
            const double a = terrain.elevation((n + off * 1e-9).normalized(), 0);
            const double b = terrain.elevation((n - off * 1e-9).normalized(), 0);
            CHECK(std::abs(a - b) < 0.01);
        }
    }
}

TEST_CASE(deep_terrain_levels_only_lose_their_smallest_waves) {
    const DeepTerrain& terrain = earth();
    for (const Vec3& dir : random_directions(200, 6)) {
        const double fine = terrain.elevation(dir, 0);
        for (int level = 1; level <= kMaxChunkLevel; level += 3) {
            CHECK(std::abs(terrain.elevation(dir, level) - fine) <= finer_than(terrain, level) + 1e-9);
        }
    }
}

TEST_CASE(deep_terrain_stays_within_its_bounds) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    std::mt19937_64 rng(7);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (const Vec3& dir : random_directions(40, 8)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        const DeepCellId id = *ball.locate(dir * ground);
        for (int level = 0; level <= 20; level += 2) {
            const ChunkBounds b = ball.bounds(ball.chunk_of(id, level));
            const auto [low, high] = terrain.elevation_range(b);
            CHECK(low <= high);
            for (int k = 0; k < 60; ++k) {
                const double e = terrain.elevation(point_in(b.tri, unit(rng), unit(rng)), level);
                CHECK(e >= low && e <= high);
            }
            for (const Vec3& corner : {b.tri.a, b.tri.b, b.tri.c}) {
                const double e = terrain.elevation(corner, level);
                CHECK(e >= low - 1e-6 && e <= high + 1e-6);
            }
        }
    }
}

TEST_CASE(deep_terrain_cells_as_the_bounds_say) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    std::size_t mixed = 0;
    std::size_t uniform = 0;
    for (const Vec3& dir : random_directions(6, 9)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        // A column of chunks from under the ground to over it.
        for (const double offset : {-120.0, -40.0, -5.0, 0.0, 5.0, 40.0, 120.0}) {
            for (const int level : {0, 3}) {
                const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground + offset * (1 << level))), level);
                const ChunkGeometry g = ball.geometry(key);
                const ChunkCells cells = terrain.generate(g);
                CHECK(cells.key == key);
                const std::optional<DeepMaterial> known = terrain.uniform_material(ball.bounds(key));
                CHECK(terrain.classify(ball.bounds(key)) == (known ? ChunkFill::Uniform : ChunkFill::Mixed));
                if (known) {
                    CHECK(cells.is_uniform() && cells.uniform == static_cast<std::uint8_t>(*known));
                    ++uniform;
                    continue;
                }
                if (!cells.is_uniform()) ++mixed;
                // Each cell holds what is at its middle.
                for (std::uint32_t j = 0; j < key.columns(); j += 97) {
                    const SphericalTri& col = g.columns[j];
                    const double surface =
                        terrain.sea_radius() + terrain.elevation((col.a + col.b + col.c).normalized(), level);
                    for (std::uint32_t l = 0; l < g.layers(); ++l) {
                        const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
                        const auto m = static_cast<DeepMaterial>(cells.at(l * key.columns() + j));
                        if (std::abs(middle - surface) < 1e-6) continue;  // too close to tell
                        CHECK((m == DeepMaterial::Rock) == (middle < surface));
                        if (middle >= surface) {
                            CHECK((m == DeepMaterial::Water) == (middle < terrain.sea_radius()));
                        }
                    }
                }
            }
        }
    }
    CHECK(mixed > 0 && uniform > 0);
}

TEST_CASE(deep_terrain_material_of_one_cell) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    for (const Vec3& dir : random_directions(8, 13)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        for (const int level : {0, 1, 4, 9, 15, 20, 26}) {
            const ChunkKey key = ball.chunk_of(*ball.locate(dir * ground), level);
            const ChunkCells cells = terrain.generate(ball.geometry(key));
            std::vector<ChunkCell> some;
            for (std::uint32_t local = 0; local < ball.cell_count(key); local += 2711) some.push_back({key, local});
            const std::vector<DeepMaterial> together = terrain.materials(some);
            for (std::size_t i = 0; i < some.size(); ++i) {
                // To the bit, alone or with others.
                CHECK(static_cast<std::uint8_t>(terrain.material(some[i])) == cells.at(some[i].local));
                CHECK(together[i] == terrain.material(some[i]));
            }
        }
    }
    CHECK_THROWS(terrain.material({ChunkKey{}, kChunkCells}));
}

TEST_CASE(deep_terrain_has_seas) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    bool found = false;
    for (const Vec3& dir : random_directions(200, 10)) {
        if (terrain.elevation(dir, 0) > -200.0) continue;
        // Just under the sea level: water, over it air.
        const ChunkKey key = ball.chunk_of(*ball.locate(dir * (terrain.sea_radius() - 1.0)));
        const ChunkGeometry g = ball.geometry(key);
        const ChunkCells cells = terrain.generate(g);
        const auto has = [&](DeepMaterial m) {
            for (std::uint32_t i = 0; i < g.cell_count(); ++i) {
                if (cells.at(i) == static_cast<std::uint8_t>(m)) return true;
            }
            return false;
        };
        CHECK(has(DeepMaterial::Water));
        CHECK(!has(DeepMaterial::Rock));
        CHECK(has(DeepMaterial::Air) == (g.r_outer() > terrain.sea_radius()));
        CHECK(terrain.uniform_material(ball.bounds(ball.chunk_of(*ball.locate(dir * (terrain.sea_radius() - 150.0)))))
              == DeepMaterial::Water);
        found = true;
        break;
    }
    CHECK(found);
}

TEST_CASE(deep_terrain_is_the_same_every_time) {
    const DeepTerrain& a = earth();
    const DeepTerrain b(a.ball(), a.params());
    for (const Vec3& dir : random_directions(4, 11)) {
        const double ground = a.sea_radius() + a.elevation(dir, 0);
        const ChunkGeometry g = a.ball().geometry(a.ball().chunk_of(*a.ball().locate(dir * ground)));
        const ChunkCells x = a.generate(g);
        const ChunkCells y = b.generate(g);
        CHECK(x.uniform == y.uniform && x.cells == y.cells);
        CHECK(a.elevation(dir, 2) == b.elevation(dir, 2));
    }
}

TEST_CASE(deep_terrain_picks_the_chunks_at_the_ground) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    Vec3 dir;
    for (const Vec3& d : random_directions(100, 12)) {
        dir = d;
        if (terrain.elevation(d, 0) > 200.0) break;  // on land
    }
    ChunkSelection selection(ball, terrain.classifier());
    const Vec3 eye = dir * (terrain.sea_radius() + terrain.elevation(dir, 0) + 2.0);
    const LodSettings settings{pixels_per_radian(std::numbers::pi / 3.0, 1080.0), kDetailPixels, 0.25};
    selection.update(eye, settings);
    const std::vector<ChunkKey>& chunks = selection.chunks();
    CHECK(!chunks.empty() && chunks.size() < 25'000u);  // all round the eye: some 17 000
    // Under the eye, the finest chunk of the ground.
    const ChunkKey under = ball.chunk_of(*ball.locate(eye.normalized() * (eye.length() - 2.0)));
    CHECK(std::binary_search(chunks.begin(), chunks.end(), under));
    // Most of those picked hold the ground; none is known to be uniform.
    std::size_t holding = 0;
    std::size_t tried = 0;
    for (std::size_t i = 0; i < chunks.size(); i += chunks.size() / 25 + 1) {
        CHECK(!terrain.uniform_material(ball.bounds(chunks[i])));
        if (!terrain.generate(ball.geometry(chunks[i])).is_uniform()) ++holding;
        ++tried;
    }
    CHECK(holding * 2 > tried);
    // Asked again, the answers kept make it quick, and nothing changes.
    const ChunkChanges again = selection.update(eye, settings);
    CHECK(again.added.empty() && again.removed.empty());
}
