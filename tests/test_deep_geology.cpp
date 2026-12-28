// Tests of the rocks under the ground of a deep ball: of the kinds their
// plates give them, in strata, with ores, and the same however they are asked.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

using Province = DeepGeology::Province;

DeepTerrainParams rocky(const DeepGeologyParams& geology = {}) {
    DeepTerrainParams params;
    params.geology = geology;
    return params;
}

/// The Earth at depth 45 (cells of 0.9 m), with its rocks.
const DeepTerrain& earth() {
    static const DeepTerrain terrain(DeepBall({.radius = 6.371e6 + 20'000.0, .depth = 45}), rocky());
    return terrain;
}

/// Another, some of whose continents collide and some open.
const DeepTerrain& crowded() {
    static const DeepTerrain terrain(earth().ball(), [] {
        DeepTerrainParams params = rocky();
        params.tectonics.plate_count = 30;
        params.tectonics.continental_fraction = 0.6;
        return params;
    }());
    return terrain;
}

/// The rock at an elevation (m) of a place, in the finest cells.
DeepMaterial rock_at(const DeepTerrain& terrain, const Vec3& dir, double elevation_m) {
    DeepGeology::Column column;
    return terrain.geology()->rock(column, dir, terrain.sea_radius() + elevation_m, 0.9);
}

bool is_ore(DeepMaterial m) {
    using M = DeepMaterial;
    return m == M::IronOre || m == M::CopperOre || m == M::GoldOre || (m >= M::TinOre && m <= M::Graphite);
}

}  // namespace

TEST_CASE(deep_geology_the_same_every_way) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    std::set<std::uint8_t> seen;
    for (const Vec3& dir : random_directions(8, 51)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        for (const int level : {0, 1, 4}) {
            const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - std::ldexp(12.0, level))), level);
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo;
            const ChunkCells cells = terrain.generate(g, halo);
            const ChunkCells plain = terrain.generate(g);
            CHECK(cells.uniform == plain.uniform && cells.cells == plain.cells);
            std::vector<ChunkCell> some;
            for (std::uint32_t local = 0; local < ball.cell_count(key); local += 211) some.push_back({key, local});
            const std::vector<DeepMaterial> together = terrain.materials(some);
            for (std::size_t i = 0; i < some.size(); ++i) {
                CHECK(static_cast<std::uint8_t>(together[i]) == cells.at(some[i].local));
                CHECK(together[i] == terrain.material(some[i]));
                seen.insert(cells.at(some[i].local));
            }
            for (std::size_t i = 0; i < halo.across.size(); i += 7) {
                for (std::uint32_t l = 0; l < g.layers(); l += 3) {
                    const ChunkCell c{halo.across[i].key, halo.across[i].local + l * halo.across[i].key.columns()};
                    CHECK(halo.sides[i * g.layers() + l] == static_cast<std::uint8_t>(terrain.material(c)));
                }
            }
        }
    }
    CHECK(seen.size() > 6);
}

TEST_CASE(deep_geology_down_a_column_as_cell_by_cell) {
    // A column remembers how far its last rock goes: the same as none did.
    for (const DeepTerrain* terrain : {&earth(), &crowded()}) {
        for (const Vec3& dir : random_directions(200, 58)) {
            const double ground = terrain->elevation(dir, 0);
            for (const double thick : {0.9, 7.0}) {
                DeepGeology::Column column;
                for (double d = 0.0; d < 300.0; d += 0.9) {
                    DeepGeology::Column fresh;
                    const double radius = terrain->sea_radius() + ground - d;
                    CHECK(terrain->geology()->rock(column, dir, radius, thick) ==
                          terrain->geology()->rock(fresh, dir, radius, thick));
                }
            }
        }
    }
}

TEST_CASE(deep_geology_buried_chunks_are_not_drawn_but_have_their_rocks) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    std::size_t mixed = 0;
    for (const Vec3& dir : random_directions(12, 52)) {
        const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
        const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - 1'500.0)));
        const ChunkBounds bounds = ball.bounds(key);
        CHECK(terrain.uniform_material(bounds) == DeepMaterial::Rock);
        CHECK(terrain.classify(bounds) == ChunkFill::Uniform);
        const ChunkCells cells = terrain.generate(ball.geometry(key));
        std::set<std::uint8_t> kinds;
        for (std::uint32_t local = 0; local < ball.cell_count(key); ++local) kinds.insert(cells.at(local));
        for (const std::uint8_t m : kinds) CHECK(is_rock(static_cast<DeepMaterial>(m)));
        CHECK(!kinds.contains(static_cast<std::uint8_t>(DeepMaterial::Rock)));
        if (kinds.size() > 1) ++mixed;
    }
    CHECK(mixed > 5);
}

TEST_CASE(deep_geology_goes_by_the_plates) {
    const DeepTerrain& terrain = crowded();
    const DeepGeology& geology = *terrain.geology();
    std::map<Province, std::map<DeepMaterial, int>> cover, basement;
    int oceans = 0, mantle = 0;
    for (const Vec3& dir : random_directions(4'000, 53)) {
        const TerrainSample plates = terrain.tectonics().sample(dir);
        const Province province = geology.province(dir);
        // Far from any boundary, by the crust alone.
        if (plates.boundary_distance_km > 900.0 && plates.volcano_km < 0.01) {
            CHECK(province == (plates.crust == CrustType::Oceanic ? Province::Ocean : Province::Interior));
            if (province == Province::Ocean) ++oceans;
        }
        const double contact = geology.contact_m(dir);
        for (const double d : {20.0, 90.0, 170.0}) {
            ++cover[province][rock_at(terrain, dir, contact + d)];
            ++basement[province][rock_at(terrain, dir, contact - d)];
        }
        // The mantle, and the ores it has.
        const DeepMaterial deep = rock_at(terrain, dir, contact - 40'000.0);
        CHECK(deep == DeepMaterial::Peridotite || deep == DeepMaterial::Chromite || deep == DeepMaterial::NickelOre ||
              deep == DeepMaterial::CobaltOre || deep == DeepMaterial::PlatinumOre);
        if (deep == DeepMaterial::Peridotite) ++mantle;
    }
    CHECK(oceans > 100);
    CHECK(mantle > 3'800);
    CHECK(cover.size() == 6);  // some of every province
    using M = DeepMaterial;
    CHECK(basement[Province::Ocean][M::Basalt] > 100 && !basement[Province::Ocean].contains(M::Granite));
    CHECK(basement[Province::Interior][M::Granite] > 20 && basement[Province::Interior][M::Gneiss] > 20);
    CHECK(cover[Province::Interior][M::Sandstone] > 20 && !cover[Province::Interior].contains(M::Andesite));
    CHECK(cover[Province::Arc][M::Andesite] > 5 && !cover[Province::Arc].contains(M::Limestone));
    CHECK(cover[Province::Volcano][M::Basalt] > 5 && !cover[Province::Volcano].contains(M::Shale));
    CHECK(basement[Province::Collision][M::Slate] > 5);
}

TEST_CASE(deep_geology_digging_finds_something) {
    // Shafts 100 m deep on land: how many rocks each goes through.
    const DeepTerrain& terrain = earth();
    std::size_t shafts = 0, kinds = 0, single = 0, with_ore = 0;
    std::set<DeepMaterial> all;
    for (const Vec3& dir : random_directions(3'000, 54)) {
        const double ground = terrain.elevation(dir, 0);
        if (ground < 0.0) continue;
        std::set<DeepMaterial> met;
        DeepGeology::Column column;
        for (double d = 1.0; d < 100.0; d += 0.9) {
            met.insert(terrain.geology()->rock(column, dir, terrain.sea_radius() + ground - d, 0.9));
        }
        ++shafts;
        kinds += met.size();
        if (met.size() == 1) ++single;
        if (std::ranges::any_of(met, is_ore)) ++with_ore;
        all.insert(met.begin(), met.end());
    }
    CHECK(shafts > 500);
    CHECK(static_cast<double>(kinds) / static_cast<double>(shafts) > 2.5);
    CHECK(single < shafts / 5);
    // Ores are found, but not everywhere.
    CHECK(with_ore > shafts / 50 && with_ore < shafts / 3);
    for (const DeepMaterial m : {DeepMaterial::Coal, DeepMaterial::RockSalt, DeepMaterial::Quartz, DeepMaterial::GoldOre,
                                 DeepMaterial::Marble, DeepMaterial::Granite, DeepMaterial::Basalt}) {
        CHECK(all.contains(m));
    }
}

TEST_CASE(deep_geology_ores_are_all_somewhere_with_their_rocks) {
    using M = DeepMaterial;
    const DeepTerrain& terrain = crowded();
    std::map<M, int> found;
    std::map<M, std::map<M, int>> around;  // by ore, the rocks next to it
    for (const Vec3& dir : random_directions(6'000, 59)) {
        const double ground = terrain.elevation(dir, 0);
        DeepGeology::Column column;
        M last = M::Rock;
        for (double d = 1.0; d < 1'500.0; d += 3.0) {
            const M m = terrain.geology()->rock(column, dir, terrain.sea_radius() + ground - d, 0.9);
            ++found[m];
            if (is_ore(m) && !is_ore(last) && last != M::Rock) ++around[m][last];
            last = m;
        }
    }
    for (auto m = static_cast<std::uint8_t>(M::Limestone); m <= static_cast<std::uint8_t>(M::Gypsum); ++m) {
        if (!found.contains(static_cast<M>(m))) std::printf("none of %s\n", to_string(static_cast<M>(m)));
        CHECK(found.contains(static_cast<M>(m)));
    }
    // What is dear is rarer.
    CHECK(found[M::IronOre] > 3 * found[M::GoldOre] && found[M::NickelOre] > 2 * found[M::PlatinumOre]);
    // By granite, and by what comes from the mantle.
    CHECK(around[M::TinOre][M::Granite] > 0 && !around[M::TinOre].contains(M::Limestone));
    CHECK(around[M::Chromite][M::Gabbro] > 0 && !around[M::Chromite].contains(M::Granite));
}

TEST_CASE(deep_geology_strata_go_on_from_a_column_to_the_next) {
    const DeepTerrain& terrain = earth();
    std::size_t same = 0, asked = 0;
    for (const Vec3& dir : random_directions(400, 55)) {
        const Vec3 aside = cross(dir, Vec3{0.3, -0.5, 0.8}).normalized();
        const Vec3 next = (dir + aside * (1.0 / terrain.sea_radius())).normalized();
        const double ground = terrain.elevation(dir, 0);
        for (double d = 5.0; d < 60.0; d += 11.0) {
            ++asked;
            if (rock_at(terrain, dir, ground - d) == rock_at(terrain, next, ground - d)) ++same;
        }
    }
    CHECK(static_cast<double>(same) > 0.9 * static_cast<double>(asked));
}

TEST_CASE(deep_geology_parameters) {
    const DeepBall& ball = earth().ball();
    CHECK_THROWS(DeepTerrain(ball, rocky({.stratum_m = 0.0})));
    CHECK_THROWS(DeepTerrain(ball, rocky({.folds = -1.0})));
    CHECK_THROWS(DeepTerrain(ball, rocky({.ores = -1.0})));
    // Without any, all is Rock; from far, too.
    const DeepTerrain plain(ball, DeepTerrainParams{});
    CHECK(plain.geology() == nullptr);
    const DeepTerrain poor(ball, rocky({.ores = 0.0}));
    for (const Vec3& dir : random_directions(300, 56)) {
        DeepGeology::Column column;
        const double radius = poor.sea_radius() + poor.elevation(dir, 0) - 30.0;
        CHECK(!is_ore(poor.geology()->rock(column, dir, radius, 0.9)));
        CHECK(poor.geology()->rock(column, dir, radius, 60.0) == DeepMaterial::Rock);
        const ChunkCell cell = ball.cell_of(*ball.locate(dir * (radius - 200.0)));
        CHECK(plain.material(cell) == DeepMaterial::Rock);
    }
}

TEST_CASE(deep_geology_edits_are_of_their_rocks) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "sphorex_test_geology_edits";
    std::filesystem::remove_all(folder);
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const Vec3 dir = random_directions(1, 57)[0];
    const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 300.0));
    {
        DeepEdits edits(terrain, folder);
        const std::uint8_t was = edits.contents(ball.cell_of(id));
        CHECK(is_rock(static_cast<DeepMaterial>(was)) && was != static_cast<std::uint8_t>(DeepMaterial::Rock));
        CHECK(!edits.set(id, 0).empty() && edits.edit_count() == 1);
        // The walls of what is dug far under the ground are of their rocks.
        ChunkCells cells = terrain.generate(ball.geometry(ball.chunk_of(id)));
        edits.apply(cells);
        CHECK(cells.at(ball.local_index(id)) == 0);
        CHECK(!edits.set(id, was).empty() && edits.edit_count() == 0);  // as it was
        edits.set(id, 0);
        edits.save();
    }
    CHECK_THROWS(DeepEdits(DeepTerrain(ball, DeepTerrainParams{}), folder));
    std::filesystem::remove_all(folder);
}
