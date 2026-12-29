// Tests of the ground of a deep ball: continuous to the millimetre, the same
// at every level but for its smallest waves, within its bounds, and the
// cells of its chunks as those bounds say.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <optional>
#include <memory>
#include <random>
#include <string>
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

/// The same without plains or old massifs: hills out of the mountains.
const DeepTerrain& hilly_earth() {
    static const DeepTerrain terrain(earth().ball(), [] {
        DeepTerrainParams params;
        params.regions.plains = 1.0;
        params.regions.massifs = 0.0;
        return params;
    }());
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

/// The most the octaves past a level's may add (`mountains`: in them too,
/// ridged, whose octaves reach 0.5 − 1.5·kNoiseBound, and scaled up).
double finer_than(const DeepTerrain& terrain, int level, bool mountains = false) {
    double sum = 0.0;
    double amplitude = terrain.params().detail_amplitude_m;
    const double bound = mountains ? std::max(kNoiseBound, 1.5 * kNoiseBound - 0.5) : kNoiseBound;
    const double gain = mountains ? std::max(terrain.params().detail_gain, terrain.params().mountains.gain)
                                  : terrain.params().detail_gain;
    for (int k = 0; k < terrain.detail_octaves(0); ++k) {
        if (k >= terrain.detail_octaves(level)) sum += bound * amplitude;
        amplitude *= gain;
    }
    return sum * (mountains ? std::max(1.0, terrain.params().mountains.amplitude) : 1.0);
}

/// Directions in the mountains of a terrain: some wholly (uplift at least
/// mountains.uplift_km), some partly.
std::vector<Vec3> mountain_directions(const DeepTerrain& terrain, std::size_t wholly, std::size_t partly) {
    std::vector<Vec3> whole, part;
    const double full = terrain.params().mountains.uplift_km;
    for (const Vec3& dir : random_directions(200'000, 77)) {
        const double uplift = terrain.tectonics().sample(dir).uplift_km;
        if (uplift >= 1.2 * full && whole.size() < wholly) whole.push_back(dir);
        if (uplift > 0.2 * full && uplift < 0.8 * full && part.size() < partly) part.push_back(dir);
        if (whole.size() == wholly && part.size() == partly) break;
    }
    whole.insert(whole.end(), part.begin(), part.end());
    return whole;
}

/// A surface of two halves, and silt under the sea.
class Halves : public DeepSurface {
public:
    GroundLayers layers(const Vec3& dir, double elevation_m, const Vec3&) const override {
        if (elevation_m < 0.0) return {DeepMaterial::Silt, DeepMaterial::Silt, 1.0};
        return dir.x > 0.0 ? GroundLayers{DeepMaterial::Grass, DeepMaterial::Soil, 2.0}
                           : GroundLayers{DeepMaterial::Sand, DeepMaterial::Sand, 0.5};
    }
    double max_under_m() const override { return 2.0; }
    std::string name() const override { return "halves"; }
};

/// The same three metres under a skin everywhere.
class AllOf : public DeepSurface {
public:
    explicit AllOf(DeepMaterial m) : material_(m) {}
    GroundLayers layers(const Vec3&, double, const Vec3&) const override { return {material_, material_, 3.0}; }
    double max_under_m() const override { return 3.0; }
    std::string name() const override { return "all of one"; }

private:
    DeepMaterial material_;
};

/// The ground of a column, as its cells have it: as high as at the highest
/// of its corners (m from the centre).
double column_surface(const DeepTerrain& terrain, const SphericalTri& column, int level) {
    return terrain.sea_radius() + std::max({terrain.elevation(column.a, level), terrain.elevation(column.b, level),
                                            terrain.elevation(column.c, level)});
}

/// The shape of a cell of the ground of a column, its middle at a radius:
/// its top lowered at the corners whose ground is not over its middle.
CellShape expected_shape(const DeepTerrain& terrain, const SphericalTri& column, int level, double middle) {
    unsigned low = 0;
    const std::array<Vec3, 3> corners{column.a, column.b, column.c};
    for (std::size_t k = 0; k < 3; ++k) {
        if (!(terrain.sea_radius() + terrain.elevation(corners[k], level) > middle)) low |= 1u << k;
    }
    return top_shape(low).value_or(CellShape::Normal);
}

const DeepTerrain& layered() {
    static const DeepTerrain terrain(earth().ball(), DeepTerrainParams{}, std::make_shared<const Halves>());
    return terrain;
}

}  // namespace

TEST_CASE(deep_terrain_layers_at_the_top_of_the_ground) {
    const DeepTerrain& terrain = layered();
    const DeepBall& ball = terrain.ball();
    std::size_t tops = 0, unders = 0;
    for (const Vec3& dir : random_directions(8, 31)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        for (const int level : {0, 2, 5}) {
            const double thick = std::ldexp(ball.shell_thickness(), level);
            const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - 0.5 * thick)), level);
            const ChunkGeometry g = ball.geometry(key);
            const ChunkCells cells = terrain.generate(g);
            for (std::uint32_t j = 0; j < key.columns(); j += 37) {
                const SphericalTri& col = g.columns[j];
                const Vec3 c = (col.a + col.b + col.c).normalized();
                const double surface = column_surface(terrain, col, level);
                const GroundLayers expect = terrain.layers(c, surface - terrain.sea_radius());
                for (std::uint32_t l = 0; l < g.layers(); ++l) {
                    const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
                    const double depth = surface - middle;
                    if (std::abs(depth) < 1e-6 || std::abs(depth - thick) < 1e-6 ||
                        std::abs(depth - thick - expect.under_m) < 1e-6) {
                        continue;  // too close to tell
                    }
                    const auto m = static_cast<DeepMaterial>(cells.at(l * key.columns() + j));
                    if (depth < 0.0) {
                        CHECK(m == DeepMaterial::Air || m == DeepMaterial::Water);
                    } else if (depth < thick) {
                        CHECK(m == expect.top);  // the topmost cell of ground, at every level
                        ++tops;
                    } else if (depth < thick + expect.under_m) {
                        CHECK(m == expect.under);
                        ++unders;
                    } else {
                        // Rock, but in a cave.
                        CHECK(m == (terrain.in_cave(c * middle, depth, level) ? DeepMaterial::Air : DeepMaterial::Rock));
                    }
                }
            }
        }
    }
    CHECK(tops > 20 && unders > 5);
}

TEST_CASE(deep_terrain_layers_the_same_every_way) {
    const DeepTerrain& terrain = layered();
    const DeepBall& ball = terrain.ball();
    for (const Vec3& dir : random_directions(6, 32)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        for (const int level : {0, 3}) {
            const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - std::ldexp(3.0, level))), level);
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo;
            const ChunkCells cells = terrain.generate(g, halo);
            const ChunkCells plain = terrain.generate(g);
            CHECK(cells.uniform == plain.uniform && cells.cells == plain.cells);
            // One cell at a time, to the bit.
            std::vector<ChunkCell> some;
            for (std::uint32_t local = 0; local < ball.cell_count(key); local += 523) some.push_back({key, local});
            const std::vector<DeepMaterial> together = terrain.materials(some);
            for (std::size_t i = 0; i < some.size(); ++i) {
                CHECK(static_cast<std::uint8_t>(together[i]) == cells.at(some[i].local));
            }
            // The halo as the chunks around have it.
            const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.triangle_depth());
            for (std::size_t i = 0; i < halo.across.size(); i += 7) {
                for (std::uint32_t l = 0; l < g.layers(); l += 3) {
                    const ChunkCell c{halo.across[i].key, halo.across[i].local + l * halo.across[i].key.columns()};
                    CHECK(halo.sides[i * g.layers() + l] == static_cast<std::uint8_t>(terrain.material(c)));
                }
            }
            CHECK(halo.across.size() == topology.borders.size());
            ChunkKey over = key;
            ++over.group;
            ChunkKey under = key;
            --under.group;
            for (std::uint32_t j = 0; j < key.columns(); j += 97) {
                CHECK(halo.above[j] == static_cast<std::uint8_t>(terrain.material({over, j})));
                CHECK(halo.below[j] ==
                      static_cast<std::uint8_t>(terrain.material({under, (kChunkLayers - 1) * key.columns() + j})));
            }
        }
    }
}

TEST_CASE(deep_terrain_rock_under_the_layers) {
    const DeepTerrain& terrain = layered();
    const DeepBall& ball = terrain.ball();
    std::size_t rock = 0;
    for (const Vec3& dir : random_directions(10, 33)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        for (const int level : {0, 2, 6}) {
            for (const double down : {1.0, 2.0, 3.0}) {
                const double drop = down * kChunkLayers * std::ldexp(ball.shell_thickness(), level);
                const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - drop)), level);
                if (terrain.uniform_material(ball.bounds(key)) != DeepMaterial::Rock) continue;
                ++rock;
                ChunkHalo halo;  // no shortcut: every cell sampled
                const ChunkCells cells = terrain.generate(ball.geometry(key), halo);
                CHECK(cells.is_uniform() && cells.uniform == static_cast<std::uint8_t>(DeepMaterial::Rock));
            }
        }
    }
    CHECK(rock > 5);
}

TEST_CASE(deep_terrain_stacks_share_their_ground) {
    // The chunks of a stack over one footprint share their columns' ground
    // (made once), and those wholly over it are air without a cell sampled:
    // to the bit what the cells and their halo are one by one, whichever of
    // the stack comes first.
    const DeepTerrain& warm = layered();
    const DeepBall& ball = warm.ball();
    std::size_t air = 0;
    for (const Vec3& dir : random_directions(6, 34)) {
        const double ground = warm.sea_radius() + warm.elevation(dir, 0);
        for (const int level : {0, 3}) {
            const double chunk_m = kChunkLayers * std::ldexp(ball.shell_thickness(), level);
            for (const double r : {ground, warm.sea_radius() + 0.3 * chunk_m}) {
                const ChunkKey key = ball.chunk_of(*ball.locate(dir * r), level);
                const DeepTerrain cold(ball, DeepTerrainParams{}, std::make_shared<const Halves>());
                for (const int up : {3, 2, 1, 0, -1}) {
                    ChunkKey k = key;
                    k.group = static_cast<std::uint32_t>(static_cast<int>(k.group) + up);
                    if (!ball.is_chunk(k)) continue;
                    const ChunkGeometry g = ball.geometry(k);
                    ChunkHalo halo, cold_halo;
                    const ChunkCells cells = warm.generate(g, halo);
                    const ChunkCells first = cold.generate(g, cold_halo);
                    CHECK(cells.uniform == first.uniform && cells.cells == first.cells);
                    CHECK(halo.below == cold_halo.below && halo.above == cold_halo.above &&
                          halo.sides == cold_halo.sides);
                    if (cells.is_uniform() && cells.uniform == static_cast<std::uint8_t>(DeepMaterial::Air)) ++air;
                    std::vector<ChunkCell> some;
                    for (std::uint32_t local = 0; local < ball.cell_count(k); local += 263) some.push_back({k, local});
                    const std::vector<DeepMaterial> one_by_one = warm.materials(some);
                    for (std::size_t i = 0; i < some.size(); ++i) {
                        CHECK(static_cast<std::uint8_t>(one_by_one[i]) == cells.at(some[i].local));
                    }
                    ChunkKey under = k;
                    --under.group;
                    for (std::uint32_t j = 0; j < k.columns() && !halo.below.empty(); j += 61) {
                        CHECK(halo.below[j] ==
                              static_cast<std::uint8_t>(warm.material({under, (kChunkLayers - 1) * k.columns() + j})));
                    }
                    for (std::size_t i = 0; i < halo.across.size(); i += 11) {
                        const ChunkCell c{halo.across[i].key, halo.across[i].local};
                        CHECK(halo.sides[i * g.layers()] == static_cast<std::uint8_t>(warm.material(c)));
                    }
                }
            }
        }
    }
    CHECK(air > 5);
}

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
        // No jump: no more than it changes over as long a step on one side
        // (in the mountains the ground may be steep).
        const double c = terrain.elevation((on + across * 3.0).normalized(), 0);
        CHECK(std::abs(a - b) < 0.01 + 1.5 * std::abs(c - a));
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
    const DeepTerrain& terrain = hilly_earth();
    for (const Vec3& dir : random_directions(200, 6)) {
        const double fine = terrain.elevation(dir, 0);
        // Near the mountains (within a triangle of the plates of them), theirs.
        const bool mountains = terrain.tectonics().sample(dir).uplift_km > 0.0;
        for (int level = 1; level <= kMaxChunkLevel; level += 3) {
            CHECK(std::abs(terrain.elevation(dir, level) - fine) <= finer_than(terrain, level, mountains) + 1e-9);
            // With its regions, anywhere may be partly a mountain.
            CHECK(std::abs(earth().elevation(dir, level) - earth().elevation(dir, 0)) <=
                  finer_than(earth(), level, true) + 1e-9);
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

TEST_CASE(deep_terrain_mountains_are_higher_and_ridged_and_within_the_bounds) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const std::vector<Vec3> dirs = mountain_directions(terrain, 25, 15);
    CHECK(dirs.size() == 40);
    // Without mountains: the same ground out of them, to the bit, and
    // another in them.
    DeepTerrainParams flat_params;
    flat_params.regions = hilly_earth().params().regions;
    flat_params.mountains.amplitude = 1.0;
    flat_params.mountains.ridges = 0.0;
    flat_params.mountains.gain = flat_params.detail_gain;
    flat_params.mountains.fine_gain = flat_params.detail_gain;
    const DeepTerrain flat(ball, flat_params);
    for (const Vec3& dir : random_directions(300, 78)) {
        if (terrain.tectonics().sample(dir).uplift_km == 0.0) {
            CHECK(hilly_earth().elevation(dir, 0) == flat.elevation(dir, 0));
        }
    }
    // The detail of the mountains: higher, its crests sharper. Measured by
    // the spread of the ground around its mean over a few kilometres.
    double spread = 0.0, flat_spread = 0.0;
    std::size_t differ = 0;
    std::mt19937_64 rng(79);
    std::uniform_real_distribution<double> unit(-1.0, 1.0);
    for (std::size_t i = 0; i < 25; ++i) {
        const Vec3& dir = dirs[i];
        const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, dir).normalized();
        const Vec3 north = cross(dir, east);
        std::vector<double> mine, theirs;
        for (int k = 0; k < 200; ++k) {
            const Vec3 p = (dir + (east * unit(rng) + north * unit(rng)) * (3'000.0 / kEarth)).normalized();
            mine.push_back(terrain.elevation(p, 0));
            theirs.push_back(flat.elevation(p, 0));
            if (mine.back() != theirs.back()) ++differ;
        }
        const auto deviation = [](const std::vector<double>& v) {
            double mean = 0.0;
            for (const double e : v) mean += e / static_cast<double>(v.size());
            double sum = 0.0;
            for (const double e : v) sum += (e - mean) * (e - mean);
            return std::sqrt(sum / static_cast<double>(v.size()));
        };
        spread += deviation(mine);
        flat_spread += deviation(theirs);
    }
    CHECK(differ > 4'000);
    CHECK(spread > 1.5 * flat_spread);
    // Under the feet no steeper than over a hundred metres, by much: with
    // a gain over 0.5 down to the metre, each octave steeper than the one
    // before, their slopes over 1 m were four times those over 100 m.
    double slope_1 = 0.0, slope_100 = 0.0;
    for (std::size_t i = 0; i < 25; ++i) {
        const Vec3& dir = dirs[i];
        const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, dir).normalized();
        const Vec3 north = cross(dir, east);
        for (int k = 0; k < 40; ++k) {
            const Vec3 p = (dir + (east * unit(rng) + north * unit(rng)) * (3'000.0 / kEarth)).normalized();
            const Vec3 along = (east * unit(rng) + north * unit(rng)).normalized();
            const double here = terrain.elevation(p, 0);
            for (const double step : {1.0, 100.0}) {
                const double there = terrain.elevation((p + along * (step / kEarth)).normalized(), 0);
                (step == 1.0 ? slope_1 : slope_100) += std::abs(there - here) / step;
            }
        }
    }
    CHECK(slope_1 < 1.5 * slope_100);
    CHECK(slope_1 / 1'000.0 < 0.45);  // a mean under 24°
    // Within the bounds of their chunks, at every level; the levels lose only
    // their smallest waves; and the cells of a chunk are those of material().
    for (const Vec3& dir : dirs) {
        const double fine = terrain.elevation(dir, 0);
        for (int level = 1; level <= kMaxChunkLevel; level += 3) {
            CHECK(std::abs(terrain.elevation(dir, level) - fine) <= finer_than(terrain, level, true) + 1e-9);
        }
        const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + fine));
        for (int level = 0; level <= 20; level += 2) {
            const ChunkBounds b = ball.bounds(ball.chunk_of(id, level));
            const auto [low, high] = terrain.elevation_range(b);
            CHECK(low <= high);
            for (int k = 0; k < 60; ++k) {
                const double e = terrain.elevation(point_in(b.tri, 0.5 * (unit(rng) + 1.0), 0.5 * (unit(rng) + 1.0)),
                                                   level);
                CHECK(e >= low && e <= high);
            }
        }
        for (const int level : {0, 3, 9}) {
            const ChunkKey key = ball.chunk_of(id, level);
            const ChunkCells cells = terrain.generate(ball.geometry(key));
            for (std::uint32_t local = 0; local < ball.cell_count(key); local += 4099) {
                CHECK(static_cast<std::uint8_t>(terrain.material({key, local})) == cells.at(local));
            }
        }
    }
    DeepTerrainParams bad;
    bad.mountains.ridges = 1.5;
    CHECK_THROWS(DeepTerrain(ball, bad));
    bad = DeepTerrainParams{};
    bad.mountains.uplift_km = 0.0;
    CHECK_THROWS(DeepTerrain(ball, bad));
    bad = DeepTerrainParams{};
    bad.mountains.fine_gain = 1.0;
    CHECK_THROWS(DeepTerrain(ball, bad));
    bad = DeepTerrainParams{};
    bad.mountains.fine_wavelength_m = 0.0;
    CHECK_THROWS(DeepTerrain(ball, bad));
}

TEST_CASE(deep_terrain_has_plains_hills_and_old_massifs) {
    const DeepTerrain& terrain = earth();
    const DeepTerrain& hills = hilly_earth();
    const DeepBall& ball = terrain.ball();
    std::mt19937_64 rng(80);
    std::uniform_real_distribution<double> unit(-1.0, 1.0);
    // How far the ground goes up and down within 3 km.
    const auto relief = [&](const DeepTerrain& of, const Vec3& dir, const std::vector<Vec3>& off) {
        double low = of.elevation(dir, 0), high = low;
        for (const Vec3& o : off) {
            const double e = of.elevation((dir + o).normalized(), 0);
            low = std::min(low, e);
            high = std::max(high, e);
        }
        return high - low;
    };
    std::size_t places = 0, plains = 0, same = 0, massifs = 0;
    for (const Vec3& dir : random_directions(600, 81)) {
        if (terrain.tectonics().sample(dir).uplift_km > 0.0) continue;
        std::vector<Vec3> off;
        for (int k = 0; k < 40; ++k) off.push_back(Vec3{unit(rng), unit(rng), unit(rng)} * (3'000.0 / kEarth));
        const double mine = relief(terrain, dir, off), theirs = relief(hills, dir, off);
        ++places;
        plains += mine < 0.4 * theirs ? 1 : 0;
        same += mine > 0.8 * theirs && mine < 1.25 * theirs ? 1 : 0;
        massifs += mine > 1.7 * theirs ? 1 : 0;
        // Within the bounds of its chunks.
        const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0)));
        for (int level = 0; level <= 20; level += 5) {
            const ChunkBounds b = ball.bounds(ball.chunk_of(id, level));
            const auto [low, high] = terrain.elevation_range(b);
            for (int k = 0; k < 10; ++k) {
                const double e = terrain.elevation(point_in(b.tri, 0.5 * (unit(rng) + 1.0), 0.5 * (unit(rng) + 1.0)),
                                                   level);
                CHECK(e >= low && e <= high);
            }
        }
    }
    std::printf("    of %zu places: %zu plains, %zu hills, %zu massifs\n", places, plains, same, massifs);
    CHECK(places > 300);
    // A good share of each.
    CHECK(10 * plains > places && 10 * same > places && 10 * massifs > places);

    DeepTerrainParams bad;
    bad.regions.wavelength_km = 0.0;
    CHECK_THROWS(DeepTerrain(ball, bad));
    bad = DeepTerrainParams{};
    bad.regions.plains = 0.0;
    CHECK_THROWS(DeepTerrain(ball, bad));
    bad = DeepTerrainParams{};
    bad.regions.massifs = 1.5;
    CHECK_THROWS(DeepTerrain(ball, bad));
}

TEST_CASE(deep_terrain_cells_as_the_bounds_say) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    std::size_t mixed = 0;
    std::size_t uniform = 0;
    std::size_t shaped = 0;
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
                // Each cell holds what is at its middle, under the ground of
                // the highest of its corners, and is shaped by them.
                for (std::uint32_t j = 0; j < key.columns(); j += 97) {
                    const SphericalTri& col = g.columns[j];
                    const Vec3 c = (col.a + col.b + col.c).normalized();
                    const double surface = column_surface(terrain, col, level);
                    for (std::uint32_t l = 0; l < g.layers(); ++l) {
                        const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
                        const auto m = static_cast<DeepMaterial>(cells.at(l * key.columns() + j));
                        if (std::abs(middle - surface) < 1e-6) continue;  // too close to tell
                        const bool cave = middle < surface && terrain.in_cave(c * middle, surface - middle, level);
                        CHECK((m == DeepMaterial::Rock) == (middle < surface && !cave));
                        if (cave) CHECK(m == DeepMaterial::Air);
                        const CellShape shape = cells.shape_at(l * key.columns() + j);
                        CHECK(shape == (m == DeepMaterial::Rock ? expected_shape(terrain, col, level, middle)
                                                                : CellShape::Normal));
                        if (shape != CellShape::Normal) ++shaped;
                        if (middle >= surface) {
                            CHECK((m == DeepMaterial::Water) == (middle < terrain.sea_radius()));
                        }
                    }
                }
            }
        }
    }
    CHECK(mixed > 0 && uniform > 0 && shaped > 0);
}

TEST_CASE(deep_terrain_shelters_its_caves_and_not_its_ground) {
    // Floors of caves whose roof is in the same chunk or in one over it, the
    // ground under the open air and that under the sea.
    DeepTerrainParams params;
    params.caves.region_threshold = -1.0;  // caves everywhere
    const DeepTerrain terrain(earth().ball(), params, std::make_shared<const Halves>());
    const DeepBall& ball = terrain.ball();
    std::size_t caves = 0, open = 0, wet = 0;
    for (const Vec3& dir : random_directions(10, 41)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        for (const double offset : {-60.0, -35.0, -10.0, 0.0}) {
            const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground + offset)), 0);
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo;
            const ChunkCells cells = terrain.generate(g, halo);
            const std::vector<std::int32_t> under = sheltered_layers(terrain, g, cells, halo);
            CHECK(under.size() == key.columns());
            for (std::uint32_t j = 0; j < key.columns(); j += 3) {
                const double surface = column_surface(terrain, g.columns[j], 0);
                for (std::uint32_t l = 0; l < g.layers(); ++l) {
                    const auto m = static_cast<DeepMaterial>(cells.at(l * key.columns() + j));
                    if (l + 1 == g.layers() && halo.above.empty()) continue;
                    const auto over = static_cast<DeepMaterial>(
                        l + 1 < g.layers() ? cells.at((l + 1) * key.columns() + j) : halo.above[j]);
                    if (m == DeepMaterial::Air || m == DeepMaterial::Water) continue;
                    const bool sheltered = static_cast<std::int32_t>(l) < under[j];
                    const double depth = surface - g.radii[l + 1];
                    if (over == DeepMaterial::Water) {
                        CHECK(sheltered);
                        ++wet;
                    } else if (over == DeepMaterial::Air && depth > 8.0) {
                        CHECK(sheltered);
                        ++caves;
                    } else if (over == DeepMaterial::Air && depth < 0.4) {
                        CHECK(!sheltered);
                        ++open;
                    }
                }
            }
        }
    }
    CHECK(caves > 50 && open > 1000 && wet > 100);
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

TEST_CASE(deep_terrain_keeps_shallow_seas_in_coarse_cells) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    // Cells of some 7 km: thicker than the sea is deep in most places.
    const int level = 13;
    const double sea = terrain.sea_radius();
    std::size_t wet = 0, shallow = 0;
    for (const Vec3& dir : random_directions(400, 14)) {
        const ChunkCell cell = ball.cell_of(*ball.locate(dir * (sea - 1.0)), level);
        const ChunkGeometry g = ball.geometry(cell.key);
        const auto columns = static_cast<std::uint32_t>(g.columns.size());
        const double floor = column_surface(terrain, g.columns[cell.local % columns], level) - sea;
        if (floor >= 0.0) continue;
        ++wet;
        // The highest cell whose middle is under the sea level is water.
        const ChunkCells cells = terrain.generate(g);
        std::uint32_t top = cell.local / columns;
        if (0.5 * (g.radii[top] + g.radii[top + 1]) >= sea) {
            CHECK(top > 0);
            if (top == 0) continue;
            --top;
        }
        CHECK(cells.at(top * columns + cell.local % columns) == static_cast<std::uint8_t>(DeepMaterial::Water));
        // Of which some over a floor higher than its middle.
        if (sea + floor > 0.5 * (g.radii[top] + g.radii[top + 1])) ++shallow;
    }
    std::printf("    %zu columns under the sea, %zu shallower than their cell's middle\n", wet, shallow);
    CHECK(wet > 0 && shallow > 0);
}

TEST_CASE(deep_terrain_under_a_planets_sea) {
    const TectonicParams tectonics;
    const ColumnPlanet planet(TectonicPlanet(tectonics), ColumnTerrainParams{}, SeaLevel::ocean_fraction(0.7));
    const DeepTerrainParams params = deep_terrain_params(tectonics, planet);
    CHECK(params.sea_level_m == planet.sea_level_km() * 1000.0);
    CHECK(params.sea_level_m > 0.0);  // more sea than the plates' own
    CHECK(std::isinf(params.lowest_relief_m) && std::isinf(params.highest_relief_m));  // no fixed range
    const DeepTerrain terrain(earth().ball(), params);
    CHECK(terrain.sea_radius() == earth().sea_radius());

    // The same ground, lower by the sea's height.
    for (const Vec3& dir : random_directions(50, 11)) {
        for (const int level : {0, 8, 20}) {
            CHECK_NEAR(terrain.elevation(dir, level), earth().elevation(dir, level) - params.sea_level_m, 1e-6);
        }
    }
    const auto [low, high] = terrain.tectonic_range_m();
    CHECK_NEAR(low, earth().tectonic_range_m().first - params.sea_level_m, 1e-6);
    CHECK_NEAR(high, earth().tectonic_range_m().second - params.sea_level_m, 1e-6);

    // As much sea as the planet, and the same coasts: its columns are under
    // the sea where the plates' relief is.
    std::size_t wet = 0, agree = 0;
    const std::vector<Vec3> dirs = random_directions(3000, 12);
    for (const Vec3& dir : dirs) {
        const bool deep_wet = terrain.elevation(dir, 12) < 0.0;
        if (deep_wet) ++wet;
        const Column& column = planet.columns()[planet.column_at(dir)];
        if (deep_wet == (planet.is_sea(column))) ++agree;
    }
    const double fraction = static_cast<double>(wet) / static_cast<double>(dirs.size());
    CHECK(std::abs(fraction - planet.ocean_fraction()) < 0.05);
    // The planet's columns are some 200 km wide: near the coasts they differ.
    CHECK(static_cast<double>(agree) > 0.85 * static_cast<double>(dirs.size()));
}

TEST_CASE(deep_terrain_clamps_the_relief) {
    const TectonicParams tectonics;
    const ColumnTerrainParams columns{.fit_elevation_range = false, .min_elevation_km = -1.5, .max_elevation_km = 0.8};
    const ColumnPlanet planet(TectonicPlanet(tectonics), columns, SeaLevel::at_elevation(0.0));
    DeepTerrainParams params = deep_terrain_params(tectonics, planet);
    CHECK(params.lowest_relief_m == -1500.0);
    CHECK(params.highest_relief_m == 800.0);
    params.detail_amplitude_m = 0.0;
    const DeepTerrain terrain(earth().ball(), params);
    const DeepBall& ball = terrain.ball();
    bool low = false, high = false;
    for (const Vec3& dir : random_directions(400, 13)) {
        const double e = terrain.elevation(dir, 0);
        CHECK(e >= -1500.0 - params.sea_level_m - 1e-6 && e <= 800.0 - params.sea_level_m + 1e-6);
        if (e < -1400.0 - params.sea_level_m) low = true;
        if (e > 700.0 - params.sea_level_m) high = true;
        // Within the bounds of the chunks, as ever.
        const ChunkBounds b = ball.bounds(ball.chunk_of(*ball.locate(dir * terrain.sea_radius()), 12));
        const auto [lo, hi] = terrain.elevation_range(b);
        CHECK(e >= lo - 1e-6 && e <= hi + 1e-6);
    }
    CHECK(low && high);

    DeepTerrainParams wrong = params;
    wrong.lowest_relief_m = 900.0;
    CHECK_THROWS(DeepTerrain(earth().ball(), wrong));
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

TEST_CASE(deep_terrain_caves_under_dry_ground) {
    const DeepTerrain& terrain = earth();
    const DeepCaveParams& caves = terrain.params().caves;
    CHECK(terrain.cave_level() == 1);  // cells of 0.9 and 1.8 m
    std::size_t open = 0, dry = 0, entrances = 0;
    for (const Vec3& dir : random_directions(4000, 77)) {
        const double ground = terrain.elevation(dir, 0);
        const Vec3 at = dir * (terrain.sea_radius() + ground);
        if (ground <= 0.0) {  // under the sea: none
            for (const double depth : {10.0, 40.0}) CHECK(!terrain.in_cave(dir * (terrain.sea_radius() + ground - depth), depth, 0));
            continue;
        }
        ++dry;
        for (const double depth : {10.0, 25.0, 40.0, 60.0, 90.0}) {
            const Vec3 point = dir * (terrain.sea_radius() + ground - depth);
            const bool cave = terrain.in_cave(point, depth, 0);
            open += cave ? 1u : 0u;
            // Out of the regions, at coarse levels and under their depth: none.
            if (!terrain.caves_may_reach(SphericalTri(dir, dir, dir))) CHECK(!cave);
        }
        CHECK(!terrain.in_cave(at * 1.0, caves.depth_m + 1.0, 0));
        CHECK(!terrain.in_cave(at, 30.0, terrain.cave_level() + 1));
        entrances += terrain.in_cave(dir * (terrain.sea_radius() + ground - 1.0), 1.0, 0) ? 1u : 0u;
    }
    // Some of the rock is caves, a little; a few open to the sky.
    CHECK(dry > 500 && open > dry / 100 && open < dry * 5 / 10);
    CHECK(entrances < open / 4);
}

TEST_CASE(deep_terrain_soil_falls_into_caves_too_wide_for_it) {
    // Caves everywhere, all of them open to the top.
    DeepTerrainParams params;
    params.caves.region_threshold = -1.0;
    params.caves.entrance_threshold = -1.0;
    const DeepBall& ball = earth().ball();
    const DeepTerrain soil(ball, params, std::make_shared<AllOf>(DeepMaterial::Soil));
    const DeepTerrain ice(ball, params, std::make_shared<AllOf>(DeepMaterial::Ice));
    const double cell = ball.shell_thickness();
    std::size_t open = 0, held = 0;
    for (const Vec3& to : random_directions(20'000, 79)) {
        if (soil.elevation(to, 0) <= 5.0) continue;
        // As its cells have it: at its column's middle, under its highest corner.
        const DeepCellId top = *ball.locate(to * (soil.sea_radius() + soil.elevation(to, 0)));
        const SphericalTri column = ball.triangle(top);
        const Vec3 dir = (column.a + column.b + column.c).normalized();
        const double ground = column_surface(soil, column, 0);
        const auto cave = [&](double depth) { return soil.in_cave(dir * (ground - depth), depth, 0); };
        const std::optional<DeepCellId> under = ball.locate(dir * (ground - 1.5 * cell));
        const double depth = ground - 0.5 * (ball.boundary(under->shell) + ball.boundary(under->shell + 1));
        const bool fell = soil.material(ball.cell_of(*under)) == DeepMaterial::Air;
        const bool own = cave(depth);
        // The same in ice, which bears sixty times more, holds.
        CHECK((ice.material(ball.cell_of(*under)) == DeepMaterial::Air) == own);
        if (own) continue;
        // The nearest cave under it, if in its soil.
        double roof = depth;
        while (roof < cell + 3.0 && !cave(roof)) roof += 0.05;
        if (roof >= cell + 3.0) {
            CHECK(!fell);
        } else {
            (fell ? open : held) += 1;
        }
    }
    // Tunnels are some 6 m wide: soil 2 m thick bears less than 3.
    CHECK(open > 20 && open > 5 * held);
}

TEST_CASE(deep_terrain_caves_only_where_the_bounds_say) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    std::size_t mixed = 0, rock = 0;
    for (const Vec3& dir : random_directions(40, 78)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        if (ground <= terrain.sea_radius()) continue;
        for (const double depth : {35.0, 70.0, 200.0}) {
            const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - depth)), 0);
            const ChunkBounds bounds = ball.bounds(key);
            const std::optional<DeepMaterial> known = terrain.uniform_material(bounds);
            const ChunkCells cells = terrain.generate(ball.geometry(key));
            if (known) {
                ++rock;
                CHECK(*known == DeepMaterial::Rock && cells.is_uniform());
            } else {
                ++mixed;
                // For the caves, or as the ground may come near: on a steep
                // slope it falls tens of metres across a chunk.
                const double low = terrain.elevation_range(bounds).first;
                CHECK(terrain.caves_may_reach(bounds.tri) || depth < 60.0 ||
                      bounds.r_outer > terrain.sea_radius() + low);
            }
            // Under the caves' depth, rock.
            if (depth > terrain.params().caves.depth_m + 50.0) CHECK(known == DeepMaterial::Rock);
        }
    }
    CHECK(rock > 0 && mixed > 0);
    // Without caves, the same chunks all rock under the ground's bounds.
    DeepTerrainParams none;
    none.caves.depth_m = 0.0;
    const DeepTerrain solid(ball, none);
    CHECK(solid.cave_level() == -1);
}
