// Tests of what stands on the ground of a deep planet: where it may, by its
// seed and biome, and the same in a chunk, in its halo and cell by cell, at
// every level.
#include "planet_fixtures.hpp"
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace sphorex;
using namespace sphorex::procgen;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr double kEarthM = 6'371'000.0;

const PlanetModels& models() {
    static const PlanetModels m = [] {
        PlanetConfig c;
        c.voxels.grid.depth = 6;
        c.climate.grid_depth = 4;
        c.star_system = fixed_star_system();
        return build_planet_models(c);
    }();
    return m;
}

std::shared_ptr<const DeepClimate> climate_here() {
    static const auto c = std::make_shared<const DeepClimate>(models());
    return c;
}

std::shared_ptr<const GroundCover> cover(std::uint64_t seed = 1, double density = 1.0) {
    return std::make_shared<const GroundCover>(climate_here(), GroundCoverParams{.seed = seed, .density = density});
}

DeepTerrain planet(std::shared_ptr<const DeepCover> over) {
    return DeepTerrain(DeepBall({.radius = kEarthM + 20'000.0, .depth = 45}),
                       deep_terrain_params(PlanetConfig{}.tectonics, *models().climate_planet),
                       std::make_shared<const BiomeSurface>(climate_here()), {}, std::move(over));
}

const DeepTerrain& covered() {
    static const DeepTerrain t = planet(cover());
    return t;
}
const DeepTerrain& bare() {
    static const DeepTerrain t = planet({});
    return t;
}

/// The bare ground, as a cover looks at it.
struct Bare : CoverProbe {
    CoverGround ground(const Vec3& dir, int level) override {
        return {bare().elevation(dir, level), bare().water_level(dir, level)};
    }
    bool hollow(const Vec3&) override { return false; }
};

/// Dry places in the woods and the savannas.
std::vector<Vec3> in_the_woods(std::size_t count) {
    std::vector<Vec3> out;
    for (const Vec3& dir : random_directions(20'000, 77)) {
        const double e = bare().elevation(dir, 0);
        if (e < 10.0) continue;
        const surface::Biome b = climate_here()->biome_at(dir, e);
        if (b != surface::Biome::TropicalForest && b != surface::Biome::TemperateForest && b != surface::Biome::Taiga &&
            b != surface::Biome::Savanna) {
            continue;
        }
        out.push_back(dir);
        if (out.size() == count) break;
    }
    return out;
}

}  // namespace

TEST_CASE(ground_cover_stands_on_dry_and_gentle_ground) {
    const auto over = cover();
    Bare probe;
    std::map<PieceKind, int> kinds;
    int shores = 0;
    for (const Vec3& dir : random_directions(4'000, 5)) {
        const double e = bare().elevation(dir, 0);
        if (e < -50.0) continue;
        std::vector<CoverPlace> places;
        over->places(dir, 0.0, places);
        CHECK(!places.empty());
        for (const CoverPlace& p : places) {
            const auto kind = over->kind_at(p, probe);
            const double at = bare().elevation(p.foot, 0);
            if (at < GroundCover::kShoreM) {
                ++shores;
                CHECK(!kind);
            }
            if (!kind) continue;
            ++kinds[*kind];
            // Snow lies only where the year is cold.
            if (*kind == PieceKind::SnowySpruce || *kind == PieceKind::SnowyBoulder) {
                CHECK(climate_here()->climate_at(p.foot, at).mean_c < 1.0);
            }
            CHECK(bare().water_level(p.foot, 0) < at);
            // Of a biome of the place, or of one next to it.
            const surface::BiomeWeights weights = climate_here()->weights_at(p.foot, at);
            bool its = false;
            for (std::size_t b = 0; b < weights.size(); ++b) {
                const auto of = pieces_of(static_cast<surface::Biome>(b));
                its = its || (weights[b] > 0.0 && std::ranges::find(of, *kind) != of.end());
            }
            CHECK(its);
        }
    }
    CHECK(shores > 0);
    CHECK(kinds.size() > 10);
}

TEST_CASE(ground_cover_follows_its_seed_and_density) {
    Bare probe;
    const auto a = cover(), again = cover(), other = cover(2), none = cover(1, 0.0), thin = cover(1, 0.3);
    int differ = 0, many = 0, few = 0;
    for (const Vec3& dir : in_the_woods(40)) {
        std::vector<CoverPlace> places, others;
        a->places(dir, 0.0, places);
        other->places(dir, 0.0, others);
        for (const CoverPlace& p : places) {
            const auto kind = a->kind_at(p, probe);
            CHECK(kind == again->kind_at(p, probe));
            CHECK(!none->kind_at(p, probe));
            many += kind ? 1 : 0;
            few += thin->kind_at(p, probe) ? 1 : 0;
        }
        if (places.size() != others.size() || !(places[0].foot == others[0].foot)) ++differ;
    }
    CHECK(differ > 30);
    CHECK(many > 100 && few > 0.1 * many && few < 0.6 * many);
    CHECK(a->name() != other->name() && a->name() != thin->name());
    CHECK_THROWS(GroundCover(nullptr, {}));
    CHECK_THROWS(cover(1, -1.0));
}

TEST_CASE(ground_cover_is_the_same_in_chunks_halos_and_cells) {
    const DeepTerrain& t = covered();
    const DeepBall& ball = t.ball();
    std::array<std::size_t, 6> filled{};
    std::size_t bottoms = 0;
    for (const Vec3& dir : in_the_woods(5)) {
        for (int level = 0; level < 6; ++level) {
            const double ground = t.sea_radius() + t.elevation(dir, level);
            const ChunkKey middle = ball.chunk_of(*ball.locate(dir * ground), level);
            for (const int up : {2, 1, 0}) {
                ChunkKey key = middle;
                key.group += static_cast<std::uint32_t>(up);
                const ChunkGeometry g = ball.geometry(key);
                ChunkHalo halo;
                const ChunkCells cells = t.generate(g, halo);
                const ChunkCells plain = bare().generate(g);
                const ChunkCells quick = t.generate(g);
                const auto columns = static_cast<std::uint32_t>(g.columns.size());
                const auto shape_of = [](const ChunkCells& c, std::uint32_t local) {
                    return c.has_shapes() ? c.shapes[local] : CellShape::Normal;
                };
                std::uint32_t checked = 0;
                for (std::uint32_t local = 0; local < ball.cell_count(key); ++local) {
                    CHECK(quick.at(local) == cells.at(local));
                    CHECK(shape_of(quick, local) == shape_of(cells, local));
                    const bool its = cells.at(local) != plain.at(local);
                    // Only air is filled (or, from far, the ground coloured).
                    if (its && level < 5) CHECK(plain.at(local) == static_cast<std::uint8_t>(DeepMaterial::Air));
                    if (its) ++filled[static_cast<std::size_t>(level)];
                    if (local % 1009 != 0 && !(its && checked < 40 && local % 7 == 0)) continue;
                    ++checked;
                    const auto [holds, shape] = t.material_and_shape({key, local});
                    CHECK(static_cast<std::uint8_t>(holds) == cells.at(local));
                    CHECK(shape == shape_of(cells, local));
                }
                // The halo over and under, as the chunks there have it.
                ChunkKey over = key;
                ++over.group;
                const ChunkCells above = t.generate(ball.geometry(over));
                for (std::uint32_t j = 0; j < columns; ++j) {
                    CHECK(halo.above[j] == above.at(j));
                    if (!halo.above_shapes.empty()) CHECK(halo.above_shapes[j] == shape_of(above, j));
                }
                ChunkKey under = key;
                --under.group;
                const ChunkCells below = t.generate(ball.geometry(under));
                for (std::uint32_t j = 0; j < columns; ++j) {
                    const std::uint32_t local = (kChunkLayers - 1) * columns + j;
                    CHECK(halo.below[j] == below.at(local));
                    if (!halo.below_shapes.empty()) CHECK(halo.below_shapes[j] == shape_of(below, local));
                }
                // And across, with what the rests of the shapes hold.
                std::map<ChunkKey, std::array<ChunkCells, 3>> around;
                for (std::size_t i = 0; i < halo.across.size(); ++i) {
                    const ChunkCell& c = halo.across[i];
                    auto [it, fresh] = around.try_emplace(c.key);
                    if (fresh) {
                        for (int k = 0; k < 3; ++k) {
                            ChunkKey there = c.key;
                            there.group += static_cast<std::uint32_t>(k - 1);
                            it->second[static_cast<std::size_t>(k)] = t.generate(ball.geometry(there));
                        }
                    }
                    const std::uint32_t across = c.key.columns();
                    const auto holds = [&](std::uint32_t l) {  // l: from the chunk under
                        return it->second[l / kChunkLayers].at(c.local + (l % kChunkLayers) * across);
                    };
                    for (std::uint32_t l = 0; l < g.layers(); ++l) {
                        const std::size_t at = i * g.layers() + l;
                        const CellShape shape = shape_of(it->second[1], c.local + l * across);
                        CHECK(halo.sides[at] == holds(kChunkLayers + l));
                        if (halo.side_shapes.empty()) continue;
                        CHECK(halo.side_shapes[at] == shape);
                        if (shape == CellShape::Normal) continue;
                        const bool bottom = is_bottom_shape(shape);
                        bottoms += bottom ? 1 : 0;
                        CHECK(halo.side_rests[at] == holds(kChunkLayers + l + (bottom ? -1u : 1u)));
                    }
                }
            }
        }
    }
    for (const std::size_t n : filled) CHECK(n > 0);
    CHECK(bottoms > 0);
}

TEST_CASE(ground_cover_keeps_its_pieces_at_every_level) {
    const auto over = cover();
    const DeepBall& ball = covered().ball();
    Bare probe;
    std::map<PieceKind, std::array<int, 2>> trees;  // all, and with a crown
    for (const Vec3& dir : in_the_woods(60)) {
        std::vector<CoverPlace> places;
        over->places(dir, 0.0, places);
        for (const CoverPlace& p : places) {
            const auto kind = over->kind_at(p, probe);
            const std::vector<CoverCell> fine = over->grow(ball, kEarthM, p, 0, probe);
            CHECK(fine.empty() == !kind);
            if (!kind) continue;
            const bool tree = *kind == PieceKind::GiantTree || *kind == PieceKind::JungleTree || *kind == PieceKind::Oak ||
                              *kind == PieceKind::Acacia || *kind == PieceKind::Palm ||
                              *kind == PieceKind::Baobab || *kind == PieceKind::Spruce || *kind == PieceKind::SnowySpruce || *kind == PieceKind::Birch;
            for (const int level : {1, 2}) {
                const std::vector<CoverCell> cells = over->grow(ball, kEarthM, p, level, probe);
                CHECK(cells.size() < fine.size());
                CHECK(std::ranges::is_sorted(cells, {}, [](const CoverCell& c) {
                    return std::tuple{c.base, c.path, c.shell};
                }));
                if (!tree) continue;
                ++trees[*kind][0];
                // With its crown: some of it is not of its trunk.
                std::set<DeepMaterial> materials;
                for (const CoverCell& c : cells) materials.insert(c.material);
                trees[*kind][1] += materials.size() > 1 ? 1 : 0;
            }
        }
    }
    CHECK(trees.size() > 6);
    CHECK(trees[PieceKind::Acacia][0] > 10);
    for (const auto& [kind, n] : trees) {
        if (n[1] < 0.9 * n[0]) std::printf("%s: %d of %d\n", to_string(kind), n[1], n[0]);
        CHECK(n[1] >= 0.9 * n[0]);
    }
}

TEST_CASE(ground_cover_is_known_to_the_edits) {
    // Edits over one cover are not for another.
    const std::filesystem::path folder = std::filesystem::temp_directory_path() /
                                         ("sphorex_cover_edits_" + std::to_string(std::random_device{}()));
    {
        DeepEdits edits(covered(), folder);
        const Vec3 dir = in_the_woods(1)[0];
        const DeepBall& ball = covered().ball();
        edits.set(*ball.locate(dir * (covered().sea_radius() + covered().elevation(dir, 0) + 60.0)),
                  static_cast<std::uint8_t>(DeepMaterial::Rock));
        edits.save();
    }
    CHECK_THROWS(DeepEdits(bare(), folder));
    {
        const DeepEdits again(covered(), folder);
    }
    std::filesystem::remove_all(folder);
}
