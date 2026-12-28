// Tests of the ice on the sea: as much of it as its cover says in cells of
// every size, only in the sea's topmost cells, the same in chunks, in their
// halos and cell by cell, at the sea's level in the meshes, and made again by
// the store when it changes.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;

namespace {

constexpr double kEarth = 6.371e6;  // m
constexpr auto kIce = static_cast<std::uint8_t>(DeepMaterial::SeaIce);
constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);

DeepTerrain planet(std::shared_ptr<const SeaIce> ice) {
    return DeepTerrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{}, {}, {}, {}, {},
                       std::move(ice));
}

std::shared_ptr<SeaIce> covered(double share) {
    auto ice = std::make_shared<SeaIce>();
    ice->set([share](const Vec3&) { return share; });
    return ice;
}

/// Directions far from land, over a deep sea, and some on a shore.
std::vector<Vec3> seas(const DeepTerrain& terrain, std::size_t count, double lowest, double highest) {
    std::mt19937 random(5);
    std::normal_distribution<double> normal;
    std::vector<Vec3> out;
    while (out.size() < count) {
        const Vec3 dir = Vec3{normal(random), normal(random), normal(random)}.normalized();
        const double e = terrain.elevation(dir, 0);
        if (e > lowest && e < highest) out.push_back(dir);
    }
    return out;
}

/// The chunk of a level with the sea's topmost cell towards a direction.
ChunkKey at_sea(const DeepTerrain& terrain, const Vec3& dir, int level) {
    const double cell = std::ldexp(terrain.ball().shell_thickness(), level);
    return terrain.ball().chunk_of(*terrain.ball().locate(dir * (terrain.sea_radius() - 0.5 * cell)), level);
}

}  // namespace

TEST_CASE(sea_ice_covers_as_much_as_it_is_told_in_cells_of_every_size) {
    std::mt19937 random(3);
    std::normal_distribution<double> normal;
    std::vector<Vec3> dirs(40'000);
    for (Vec3& dir : dirs) dir = Vec3{normal(random), normal(random), normal(random)}.normalized();
    for (const double share : {0.0, 0.1, 0.3, 0.5, 0.8, 1.0}) {
        const auto ice = covered(share);
        for (const double cell : {1.0, SeaIce::kFloeCellM, 16.0, 50'000.0}) {
            const auto frozen = std::ranges::count_if(dirs, [&](const Vec3& d) { return ice->frozen(d, kEarth, cell); });
            const double part = static_cast<double>(frozen) / static_cast<double>(dirs.size());
            if (std::abs(part - share) > 0.02) std::printf("  cover %.2f, cells of %.0f m: %.3f\n", share, cell, part);
            CHECK_NEAR(part, share, 0.02);
        }
    }
    CHECK(!SeaIce().frozen({1.0, 0.0, 0.0}, kEarth, 1.0));
    // In floes: a metre away it is mostly the same, a hundred away it may not.
    const auto ice = covered(0.5);
    std::size_t near = 0, far = 0;
    for (const Vec3& dir : dirs) {
        const Vec3 aside = cross(dir, {0.3, 0.5, 0.8}).normalized();
        const bool here = ice->frozen(dir, kEarth, 1.0);
        near += here != ice->frozen((dir + aside / kEarth).normalized(), kEarth, 1.0) ? 1u : 0u;
        far += here != ice->frozen((dir + aside * (100.0 / kEarth)).normalized(), kEarth, 1.0) ? 1u : 0u;
    }
    CHECK(near < dirs.size() / 10 && far > dirs.size() / 3);
}

TEST_CASE(sea_ice_is_the_seas_topmost_cell_alike_in_chunks_halos_and_cells) {
    const DeepTerrain frozen = planet(covered(0.6)), open = planet({});
    const DeepBall& ball = frozen.ball();
    std::vector<Vec3> dirs = seas(open, 2, -3000.0, -1000.0);
    for (const Vec3& shore : seas(open, 2, -4.0, 0.0)) dirs.push_back(shore);
    std::size_t iced = 0, water = 0;
    for (const Vec3& dir : dirs) {
        for (const int level : {0, 2, 4, 8, 13}) {
            const ChunkKey key = at_sea(frozen, dir, level);
            CHECK(frozen.may_freeze(key) && !open.may_freeze(key));
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo, thawed;
            const ChunkCells cells = frozen.generate(g, halo), before = open.generate(g, thawed);
            const auto columns = static_cast<std::uint32_t>(g.columns.size());
            for (std::uint32_t i = 0; i < columns * g.layers(); ++i) {
                const std::uint8_t now = cells.at(i), was = before.at(i);
                CHECK(now == was || (now == kIce && was == kWater));
                const std::uint32_t l = i / columns;
                const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]), thick = g.radii[l + 1] - g.radii[l];
                const bool top = middle < frozen.sea_radius() && middle + thick >= frozen.sea_radius();
                if (now == kIce) CHECK(top);
                if (top && was == kWater) ++(now == kIce ? iced : water);
                if (i % 37 == 0) CHECK(static_cast<std::uint8_t>(frozen.material({key, i})) == now);
            }
            // Across its edges, as the chunks there have it.
            for (std::size_t b = 0; b < halo.across.size(); ++b) {
                for (std::uint32_t l = 0; l < g.layers(); ++l) {
                    if (halo.sides[b * g.layers() + l] != kIce) continue;
                    ChunkCell cell = halo.across[b];
                    cell.local += l * cell.key.columns();
                    CHECK(frozen.material(cell) == DeepMaterial::SeaIce);
                }
            }
        }
    }
    const double part = static_cast<double>(iced) / static_cast<double>(iced + water);
    CHECK(part > 0.4 && part < 0.8);
}

TEST_CASE(sea_ice_has_its_top_where_the_seas_is_in_every_level) {
    const DeepTerrain terrain = planet(covered(0.5));
    const DeepBall& ball = terrain.ball();
    const Vec3 dir = seas(terrain, 1, -5000.0, -2000.0)[0];
    const double top = terrain.sea_radius() + 0.25;
    for (const int level : {3, 8, 11}) {
        const ChunkGeometry g = ball.geometry(at_sea(terrain, dir, level));
        ChunkHalo halo;
        const ChunkCells cells = terrain.generate(g, halo);
        const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, deep_material_kinds(),
                                                {.sea_radius = terrain.sea_radius(), .sea_top = top, .sea_ice = kIce});
        std::size_t tops = 0;
        for (const ChunkVertex& v : mesh.vertices) {
            if (v.contents() != kIce) continue;
            const Vec3 at = mesh.origin + Vec3{v.position[0], v.position[1], v.position[2]};
            if (dot(v.normal(), at.normalized()) < 0.9) continue;
            // (Its vertices are floats from the chunk's middle.)
            CHECK_NEAR(at.length(), top, 1e-3 + 1e-6 * mesh.reach_m);
            ++tops;
        }
        CHECK(tops > 0);
    }
}

TEST_CASE(sea_ice_that_changes_is_made_again_by_the_store) {
    const auto ice = std::make_shared<SeaIce>();
    const DeepTerrain terrain = planet(ice);
    const Vec3 dir = seas(terrain, 1, -5000.0, -2000.0)[0];
    std::vector<ChunkKey> keys;
    for (const int level : {0, 3, 9}) {
        keys.push_back(at_sea(terrain, dir, level));
        if (level > 3) continue;
        keys.push_back(at_sea(terrain, dir, level));
        keys.back().group += 3;  // over the sea
    }
    ChunkStore store(terrain, nullptr, {.threads = 4, .meshes = true});
    store.request(keys);
    const auto check = [&](double share) {
        store.wait_idle();
        const DeepTerrain other = planet(covered(share));
        std::size_t frozen = 0;
        for (const ChunkKey& key : keys) {
            const ChunkStore::Cells held = store.find(key);
            ChunkHalo halo;
            const ChunkCells alone = other.generate(terrain.ball().geometry(key), halo);
            CHECK(held != nullptr && held->cells == alone.cells && held->uniform == alone.uniform);
            frozen += static_cast<std::size_t>(std::ranges::count(alone.cells, kIce));
        }
        return frozen;
    };
    const auto set = [&](double share) {
        ice->set([share](const Vec3&) { return share; });
        store.renew_ice();
    };
    CHECK(check(0.0) == 0);
    const std::size_t made = store.work_done().jobs;
    set(0.0);  // none before or after: nothing to do
    CHECK(check(0.0) == 0 && store.work_done().jobs == made);
    set(0.7);
    const std::size_t winter = check(0.7);
    CHECK(winter > 0 && store.work_done().jobs == made + 3);  // not those over it
    set(0.9);  // and again while they are being made
    set(0.3);
    const std::size_t spring = check(0.3);
    CHECK(spring > 0 && spring < winter);
    set(0.0);
    CHECK(check(0.0) == 0);
}

TEST_CASE(chunk_store_makes_again_those_it_dropped_when_told) {
    const DeepTerrain terrain = planet(covered(0.5));
    const Vec3 dir = seas(terrain, 1, -5000.0, -2000.0)[0];
    std::vector<ChunkKey> keys;
    for (int level = 0; level < 6; ++level) keys.push_back(at_sea(terrain, dir, level));
    ChunkStore store(terrain, nullptr, {.threads = 1, .capacity_bytes = 1, .meshes = true});  // the last one only
    store.request(keys);
    store.wait_idle();
    CHECK(store.held() == 1 && store.find_mesh(keys.front()) == nullptr);
    (void)store.take_ready();
    const std::vector<ChunkKey> lost{keys.front()};
    store.make_again(lost);
    store.wait_idle();
    CHECK(store.find_mesh(keys.front()) != nullptr && store.take_ready() == lost);
    // Not those nobody wants any more.
    store.request(std::span(keys).last(1));
    store.wait_idle();
    store.make_again(lost);
    store.wait_idle();
    CHECK(store.find_mesh(keys.front()) == nullptr);
}
