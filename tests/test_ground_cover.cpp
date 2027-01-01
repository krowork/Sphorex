// Tests of what stands on the ground of a deep planet: where it may, by its
// seed and biome, and the same in a chunk, in its halo and cell by cell, at
// every level.
#include "../src/sphorex/terrain/known_terrain.hpp"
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
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <span>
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
        c.columns.depth = 7;
        c.climate.grid_depth = 5;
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

/// The bare ground, as a cover looks at it, all of it as damp as given.
struct Bare : CoverProbe {
    double damp = 0.0;
    CoverLie lies = {};
    /// The ground rises this much to the east, m per m, whatever it does.
    std::optional<double> steep = {};
    explicit Bare(double damp_everywhere = 0.0) : damp(damp_everywhere) {}
    CoverGround ground(const Vec3& dir, int level) override {
        if (steep) {
            const double east = std::atan2(dir.y, dir.x) * std::hypot(dir.x, dir.y);
            return {1'000.0 + *steep * (east - from) * kEarthM, 0.0, damp, {}};
        }
        return {bare().elevation(dir, level), bare().water_level(dir, level), damp, {}};
    }
    CoverLie lie(const Vec3&) override { return lies; }
    double from = 0.0;  ///< where `steep` ground is 1000 m high
    bool hollow(const Vec3&) override { return false; }
};

bool is_tree(PieceKind kind) {
    using enum PieceKind;
    return kind == GiantTree || kind == JungleTree || kind == Oak || kind == Acacia || kind == Palm || kind == Baobab ||
           kind == Spruce || kind == SnowySpruce || kind == Birch || kind == Banyan || kind == FloweringTree ||
           kind == Cecropia || kind == Beech || kind == Poplar || kind == Pine || kind == Larch ||
           kind == Olive || kind == Willow || kind == Mangrove || kind == Cypress || kind == StonePine ||
           kind == Sequoia || kind == DragonTree;
}

/// How many trees stand at the places around some directions, a place.
double trees_at(const GroundCover& over, const std::vector<Vec3>& dirs, double damp = 0.0) {
    Bare probe(damp);
    int all = 0, trees = 0;
    for (const Vec3& dir : dirs) {
        std::vector<CoverPlace> places;
        over.places(dir, 0.0, places);
        for (const CoverPlace& p : places) {
            ++all;
            const auto kind = over.kind_at(p, probe);
            trees += kind && is_tree(*kind) ? 1 : 0;
        }
    }
    return all > 0 ? static_cast<double>(trees) / all : 0.0;
}

/// Land of a biome, with a moisture in [from, to).
std::vector<Vec3> land_of(surface::Biome biome, double from, double to, std::size_t count) {
    std::vector<Vec3> out;
    for (const Vec3& dir : random_directions(60'000, 91)) {
        const double e = bare().elevation(dir, 0);
        if (e < 10.0) continue;
        const surface::BiomeClimate climate = climate_here()->climate_at(dir, e);
        if (surface::classify_biome(climate) != biome || climate.moisture() < from || climate.moisture() >= to) continue;
        out.push_back(dir);
        if (out.size() == count) break;
    }
    return out;
}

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
                CHECK(!kind || (*kind == PieceKind::Mangrove && at >= GroundCover::kLowShoreM));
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

namespace {

/// Chunks of a covered terrain around places, against the same without its
/// cover, their halos, the chunks around and single cells.
void check_chunks(const DeepTerrain& t, const DeepTerrain& without, const std::vector<Vec3>& dirs) {
    const DeepBall& ball = t.ball();
    std::array<std::size_t, 6> filled{};
    for (const Vec3& dir : dirs) {
        for (int level = 0; level < 6; ++level) {
            const double ground = t.sea_radius() + t.elevation(dir, level);
            const ChunkKey middle = ball.chunk_of(*ball.locate(dir * ground), level);
            for (const int up : {2, 1, 0}) {
                ChunkKey key = middle;
                key.group += static_cast<std::uint32_t>(up);
                const ChunkGeometry g = ball.geometry(key);
                ChunkHalo halo;
                const ChunkCells cells = t.generate(g, halo);
                const ChunkCells plain = without.generate(g);
                const ChunkCells quick = t.generate(g);
                const auto columns = static_cast<std::uint32_t>(g.columns.size());
                std::uint32_t checked = 0;
                for (std::uint32_t local = 0; local < ball.cell_count(key); ++local) {
                    CHECK(quick.at(local) == cells.at(local));
                    const bool its = cells.at(local) != plain.at(local);
                    // Only air is filled (or, from far, the ground coloured).
                    if (its && level < 5) CHECK(plain.at(local) == static_cast<std::uint8_t>(DeepMaterial::Air));
                    if (its) ++filled[static_cast<std::size_t>(level)];
                    if (local % 1009 != 0 && !(its && checked < 40 && local % 7 == 0)) continue;
                    ++checked;
                    CHECK(static_cast<std::uint8_t>(t.material({key, local})) == cells.at(local));
                }
                // The halo over and under, as the chunks there have it.
                ChunkKey over = key;
                ++over.group;
                const ChunkCells above = t.generate(ball.geometry(over));
                for (std::uint32_t j = 0; j < columns; ++j) {
                    CHECK(halo.above[j] == above.at(j));
                }
                ChunkKey under = key;
                --under.group;
                const ChunkCells below = t.generate(ball.geometry(under));
                for (std::uint32_t j = 0; j < columns; ++j) {
                    const std::uint32_t local = (kChunkLayers - 1) * columns + j;
                    CHECK(halo.below[j] == below.at(local));
                }
                // And across.
                std::map<ChunkKey, ChunkCells> around;
                for (std::size_t i = 0; i < halo.across.size(); ++i) {
                    const ChunkCell& c = halo.across[i];
                    auto [it, fresh] = around.try_emplace(c.key);
                    if (fresh) it->second = t.generate(ball.geometry(c.key));
                    for (std::uint32_t l = 0; l < g.layers(); ++l) {
                        CHECK(halo.sides[i * g.layers() + l] == it->second.at(c.local + l * c.key.columns()));
                    }
                }
            }
        }
    }
    for (const std::size_t n : filled) CHECK(n > 0);
}

}  // namespace

TEST_CASE(ground_cover_is_the_same_in_chunks_halos_and_cells) { check_chunks(covered(), bare(), in_the_woods(5)); }

TEST_CASE(ground_cover_is_the_same_by_a_river) {
    // One falling gently over the ground of a savanna.
    const std::vector<Vec3> places = land_of(surface::Biome::Savanna, 0.2, 0.6, 1);
    CHECK(places.size() == 1);
    const Vec3 from = places.at(0);
    const Vec3 side = from.cross(Vec3{0.0, 0.0, 1.0}).normalized();
    const double level = bare().elevation(from, 0) - 2.0;
    const RiverStretch river{from, (from + side * 0.002).normalized(), 60.0, 3.0, {level, level - 1.0}};
    const auto waters = std::make_shared<const DeepWaters>(std::vector{river}, std::vector<LakeArea>{}, kEarthM,
                                                           DeepWaterParams{}, 5, "test");
    const auto with = [&](std::shared_ptr<const DeepCover> over) {
        return DeepTerrain(DeepBall({.radius = kEarthM + 20'000.0, .depth = 45}),
                           deep_terrain_params(PlanetConfig{}.tectonics, *models().climate_planet),
                           std::make_shared<const BiomeSurface>(climate_here()), waters, std::move(over));
    };
    const Vec3 across = river.from.cross(river.to).normalized();
    std::vector<Vec3> banks;
    for (const double x : {45.0, 120.0, 220.0}) {
        banks.push_back(waters->unwarp((slerp(river.from, river.to, 0.3) + across * (x / kEarthM)).normalized()));
    }
    check_chunks(with(cover()), with({}), banks);
}

TEST_CASE(ground_cover_grows_with_the_moisture) {
    const auto over = cover();
    using surface::Biome;
    const std::vector<Vec3> dry = land_of(Biome::Savanna, 0.0, 0.4, 700), wet = land_of(Biome::Savanna, 0.6, 9.0, 700);
    CHECK(dry.size() > 100 && wet.size() > 100);
    CHECK(trees_at(*over, wet) > 1.5 * trees_at(*over, dry));
    // And by the water: woods through the savanna and the grassland, but
    // none where it is too cold for them.
    CHECK(trees_at(*over, dry, 1.0) > 2.0 * trees_at(*over, dry));
    const std::vector<Vec3> grass = land_of(Biome::Grassland, 0.0, 1.0, 700);
    CHECK(grass.size() > 100);
    CHECK(trees_at(*over, grass, 1.0) > 2.0 * trees_at(*over, grass));
    CHECK(trees_at(*over, land_of(Biome::Ice, 0.0, 1e9, 300), 1.0) < 0.01);
    // The canopy and the colour from far follow.
    int crowns = 0, damp_crowns = 0, green = 0, damp_green = 0;
    for (const Vec3& dir : dry) {
        const double e = bare().elevation(dir, 0);
        crowns += over->canopy(dir, {e, 0.0, 0.0}) ? 1 : 0;
        damp_crowns += over->canopy(dir, {e, 0.0, 1.0}) ? 1 : 0;
        green += over->far_top(dir, {e, 0.0, 0.0}, DeepMaterial::DryGrass) != DeepMaterial::DryGrass ? 1 : 0;
        damp_green += over->far_top(dir, {e, 0.0, 1.0}, DeepMaterial::DryGrass) != DeepMaterial::DryGrass ? 1 : 0;
    }
    CHECK(damp_crowns > 2 * crowns);
    CHECK(damp_green > green);
}

TEST_CASE(ground_cover_goes_by_how_the_ground_lies) {
    const auto over = cover();
    using surface::Biome;
    const auto trees_with = [&](const std::vector<Vec3>& dirs, auto&& lie_of) {
        int all = 0, trees = 0;
        double crowns = 0.0;
        for (const Vec3& dir : dirs) {
            Bare probe;
            probe.lies = lie_of(dir);
            std::vector<CoverPlace> places;
            over->places(dir, 0.0, places);
            for (const CoverPlace& p : places) {
                ++all;
                const auto kind = over->kind_at(p, probe);
                trees += kind && is_tree(*kind) ? 1 : 0;
            }
            crowns += over->canopy(dir, {bare().elevation(dir, 0), 0.0, 0.0, probe.lies}) ? 1.0 : 0.0;
        }
        return std::pair{static_cast<double>(trees) / all, crowns / static_cast<double>(dirs.size())};
    };
    for (const Biome biome : {Biome::Savanna, Biome::Grassland, Biome::TemperateForest}) {
        std::vector<Vec3> land = land_of(biome, 0.0, 9.0, 1'500);
        CHECK(land.size() > 300);
        // Denser in the hollows than on the crests, near and from far.
        const auto hollow = trees_with(land, [](const Vec3&) { return CoverLie{-60.0, {}}; });
        const auto level = trees_with(land, [](const Vec3&) { return CoverLie{}; });
        const auto crest = trees_with(land, [](const Vec3&) { return CoverLie{60.0, {}}; });
        // And on the slopes the sun does not face, out of the tropics.
        std::erase_if(land, [](const Vec3& d) { return std::abs(d.z) < 0.4; });
        const auto facing = [](double to_equator) {
            return [to_equator](const Vec3& d) {
                const Vec3 pole = Vec3{0.0, 0.0, d.z > 0.0 ? 1.0 : -1.0};
                return CoverLie{0.0, (pole - d * dot(pole, d)).normalized() * (0.3 * to_equator)};
            };
        };
        const auto sunny = trees_with(land, facing(1.0)), shady = trees_with(land, facing(-1.0));
        std::printf("    %s: trees at %.3f of the places in hollows, %.3f on level ground, %.3f on crests; "
                    "%.3f on sunny slopes, %.3f on shady ones\n",
                    surface::to_string(biome), hollow.first, level.first, crest.first, sunny.first, shady.first);
        CHECK(hollow.first > level.first && level.first > crest.first);
        CHECK(hollow.second > crest.second);
        if (land.size() > 300) CHECK(shady.first > sunny.first);
    }
}

TEST_CASE(ground_cover_thins_out_as_the_ground_steepens) {
    const auto over = cover();
    std::vector<double> share;
    const std::vector<Vec3> land = land_of(surface::Biome::TemperateForest, 0.0, 9.0, 600);
    for (const double steep : {0.0, 0.3, 0.55, 0.7, 0.8, 1.3}) {
        int all = 0, trees = 0;
        for (const Vec3& dir : land) {
            Bare probe;
            probe.steep = steep;
            probe.from = std::atan2(dir.y, dir.x) * std::hypot(dir.x, dir.y);
            std::vector<CoverPlace> places;
            over->places(dir, 0.0, places);
            for (const CoverPlace& p : places) {
                ++all;
                const auto kind = over->kind_at(p, probe);
                trees += kind && is_tree(*kind) ? 1 : 0;
            }
        }
        share.push_back(static_cast<double>(trees) / all);
        std::printf("    %.0f %%: trees at %.3f of the places\n", 100.0 * steep, share.back());
    }
    CHECK(share[1] > 0.8 * share[0]);
    CHECK(share[2] < share[1] && share[3] < share[2] && share[4] < share[3]);
    CHECK(share[3] > 0.15 * share[0]);  // no edge at one slope
    CHECK(share[5] == 0.0);
}

TEST_CASE(deep_relief_tells_how_the_ground_lies) {
    const DeepRelief& relief = bare().relief();
    DeepRelief::LieValues kept;
    double sum = 0.0, size = 0.0, along = 0.0, both = 0.0;
    for (const Vec3& dir : random_directions(400, 23)) {
        const CoverLie lie = relief.lie(dir, kept);
        // The same whatever was asked for before.
        DeepRelief::LieValues fresh;
        const CoverLie again = relief.lie(dir, fresh);
        CHECK(lie.over_m == again.over_m && lie.slope == again.slope);
        CHECK(std::abs(dot(lie.slope, dir)) < 1e-4 * (1.0 + lie.slope.length()));
        sum += lie.over_m;
        size += std::abs(lie.over_m);
        // It rises the way it says.
        const Vec3 up = lie.slope.normalized();
        const double rise = (bare().elevation((dir + up * (60.0 / kEarthM)).normalized(), 5) -
                             bare().elevation((dir - up * (60.0 / kEarthM)).normalized(), 5)) / 120.0;
        along += rise;
        both += lie.slope.length();
    }
    CHECK(size > 0.0 && std::abs(sum) < 0.5 * size);
    CHECK(along > 0.7 * both && along < 1.3 * both);
}

TEST_CASE(ground_cover_is_uneven_along_the_banks) {
    // Ground all as damp has thick woods in some stretches and hardly any
    // trees in others.
    const auto over = cover();
    const std::vector<Vec3> dry = land_of(surface::Biome::Savanna, 0.0, 0.4, 240);
    CHECK(dry.size() > 30);
    int thick = 0, open = 0;
    for (const Vec3& dir : dry) {
        const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, dir).normalized(), north = cross(dir, east);
        std::vector<Vec3> around;
        for (int i = -4; i <= 4; ++i) {
            for (int j = -4; j <= 4; ++j) {
                around.push_back((dir + (east * i + north * j) * (10.0 / kEarthM)).normalized());
            }
        }
        const double trees = trees_at(*over, around, 0.6);
        thick += trees > 0.12 ? 1 : 0;
        open += trees < 0.04 ? 1 : 0;
    }
    CHECK(thick >= static_cast<int>(dry.size()) / 10);
    CHECK(open >= static_cast<int>(dry.size()) / 10);
}

TEST_CASE(ground_cover_keeps_some_kinds_to_their_sites) {
    // Willows by the water alone, mangroves low by the sea, mountain pines
    // high up near the tree line, and olives, cypresses and stone pines where
    // it is warm.
    const auto over = cover();
    std::map<PieceKind, int> dry, damp;
    for (const double wet : {0.0, 1.0}) {
        Bare probe(wet);
        for (const Vec3& dir : random_directions(40'000, 17)) {
            const double e = bare().elevation(dir, 0);
            if (e < 0.0) continue;
            std::vector<CoverPlace> places;
            over->places(dir, 0.0, places);
            for (const CoverPlace& p : places) {
                const auto kind = over->kind_at(p, probe);
                if (!kind) continue;
                ++(wet > 0.0 ? damp : dry)[*kind];
                const double at = bare().elevation(p.foot, 0);
                const surface::BiomeClimate climate = climate_here()->climate_at(p.foot, at);
                if (*kind == PieceKind::Mangrove) CHECK(at < 9.0 && climate.mean_c > 15.0);
                if (*kind == PieceKind::Olive || *kind == PieceKind::Cypress || *kind == PieceKind::StonePine) {
                    CHECK(climate.mean_c > 10.0);
                }
                if (*kind == PieceKind::MountainPine) CHECK(at > 250.0 && std::abs(climate.warmest_c - 10.5) < 3.1);
            }
        }
    }
    // (Not the dragon trees: this planet has no warm desert.)
    for (const PieceKind kind : {PieceKind::Olive, PieceKind::Cypress, PieceKind::StonePine, PieceKind::Sequoia,
                                 PieceKind::Willow, PieceKind::Mangrove, PieceKind::MountainPine}) {
        std::printf("    %s: %d on dry ground, %d on damp\n", to_string(kind), dry[kind], damp[kind]);
        CHECK(damp[kind] > 0);
        CHECK((dry[kind] == 0) == (kind == PieceKind::Willow));
    }
}

TEST_CASE(ground_cover_has_stands_of_its_species) {
    // Two trees next to each other are more often of a species than two of
    // the forest at large.
    const auto over = cover();
    Bare probe;
    std::map<PieceKind, double> all;
    double trees = 0.0, pairs = 0.0, alike = 0.0;
    for (const Vec3& dir : land_of(surface::Biome::TemperateForest, 0.0, 9.0, 150)) {
        std::map<PieceKind, double> here;
        double n = 0.0;
        std::vector<CoverPlace> places;
        over->places(dir, 40.0 / kEarthM, places);
        for (const CoverPlace& p : places) {
            const auto kind = over->kind_at(p, probe);
            if (!kind || !is_tree(*kind)) continue;
            ++here[*kind];
            ++all[*kind];
            ++n;
        }
        for (const auto& [kind, count] : here) alike += count * (count - 1.0);
        pairs += n * (n - 1.0);
        trees += n;
    }
    CHECK(all.size() >= 5);
    double by_chance = 0.0;
    for (const auto& [kind, count] : all) by_chance += (count / trees) * (count / trees);
    CHECK(alike / pairs > 1.2 * by_chance);
}

TEST_CASE(ground_cover_has_trees_of_every_age) {
    // Those of the woods, and the saplings of their clearings.
    using enum TreeAge;
    const auto over = cover();
    Bare probe;
    std::array<double, kTreeAges> ages{};
    double trees = 0.0;
    std::array<double, 2> open{}, young{};  // by whether few trees stand around
    for (const Vec3& dir : land_of(surface::Biome::TemperateForest, 0.0, 9.0, 200)) {
        std::vector<CoverPlace> places;
        over->places(dir, 40.0 / kEarthM, places);
        double here = 0.0, saplings = 0.0, grown = 0.0;
        for (const CoverPlace& p : places) {
            const auto it = over->standing_at(p, probe);
            CHECK(over->kind_at(p, probe) == (it ? std::optional(it->kind) : std::nullopt));
            if (!it) continue;
            if (!has_ages(it->kind)) {
                CHECK(it->age == Mature);
                continue;
            }
            ++ages[static_cast<std::size_t>(it->age)];
            ++here;
            saplings += it->age == Sapling ? 1.0 : 0.0;
            grown += it->age == Mature || it->age == Old ? 1.0 : 0.0;
        }
        trees += here;
        const std::size_t few = grown < 0.12 * static_cast<double>(places.size()) ? 1 : 0;
        open[few] += here;
        young[few] += saplings;
    }
    std::printf("    ");
    for (std::size_t a = 0; a < kTreeAges; ++a) {
        std::printf("%s %.3f  ", to_string(static_cast<TreeAge>(a)), ages[a] / trees);
        CHECK(ages[a] > 0.005 * trees);
    }
    std::printf("\n");
    const auto of = [&](TreeAge age) { return ages[static_cast<std::size_t>(age)]; };
    CHECK(of(Mature) > of(Young) && of(Mature) > of(Old));
    CHECK(of(Old) > of(Dead) && of(Dead) > of(Stump));
    CHECK(open[0] > 0.0 && open[1] > 0.0 && young[1] / open[1] > 1.5 * young[0] / open[0]);
}

TEST_CASE(ground_cover_has_thickets_and_rows_of_hedges) {
    using surface::Biome;
    const auto over = cover();
    Bare probe;
    for (const Biome biome : {Biome::Tundra, Biome::Taiga, Biome::Grassland, Biome::TemperateForest, Biome::Savanna,
                              Biome::TropicalForest}) {
        const std::vector<Vec3> land = land_of(biome, 0.0, 1e9, 60);
        CHECK(land.size() == 60);
        int all = 0, bushes = 0, thick = 0, hedges = 0, in_rows = 0;
        for (const Vec3& dir : land) {
            std::vector<CoverPlace> places;
            over->places(dir, 40.0 / kEarthM, places);
            int here = 0;
            std::vector<Vec3> feet;  // of the hedges
            for (const CoverPlace& p : places) {
                const auto kind = over->kind_at(p, probe);
                if (!kind) continue;
                if (*kind == PieceKind::Hedge) feet.push_back(p.foot);
                here += *kind == PieceKind::Bush || *kind == PieceKind::DryBush || *kind == PieceKind::DwarfShrub ? 1 : 0;
            }
            all += static_cast<int>(places.size());
            bushes += here;
            thick += here > 0.2 * static_cast<double>(places.size()) ? 1 : 0;
            hedges += static_cast<int>(feet.size());
            for (std::size_t i = 0; i < feet.size(); ++i) {
                for (std::size_t j = 0; j < feet.size(); ++j) {
                    if (i == j || (feet[i] - feet[j]).length() * kEarthM > 13.0) continue;
                    ++in_rows;
                    break;
                }
            }
        }
        const double share = static_cast<double>(bushes) / all;
        std::printf("    %s: bushes at %.1f %% of the places, thick in %d of 60, %d hedges, %d by another\n",
                    surface::to_string(biome), 100.0 * share, thick, hedges, in_rows);
        CHECK(share > 0.06 && share < 0.25);
        // Not spread evenly: patches with far more than the biome has.
        CHECK(thick > 0 && thick < 40);
        if (biome == Biome::Grassland || biome == Biome::TemperateForest) {
            CHECK(hedges > 30);
            CHECK(in_rows > 0.6 * hedges);
        }
    }
}

TEST_CASE(ground_cover_keeps_its_pieces_at_every_level) {
    const auto over = cover();
    const DeepBall& ball = covered().ball();
    Bare probe;
    std::map<PieceKind, std::array<int, 2>> trees;  // all, and with a crown
    for (const Vec3& dir : in_the_woods(400)) {
        std::vector<CoverPlace> places;
        over->places(dir, 0.0, places);
        for (const CoverPlace& p : places) {
            const auto it = over->standing_at(p, probe);
            const std::vector<CoverCell> fine = over->grow(ball, kEarthM, p, 0, probe);
            CHECK(fine.empty() == !it);
            if (!it) continue;
            const PieceKind kind = it->kind;
            // A sapling is smaller than the coarser cells; the dead have no crown.
            const bool tree = is_tree(kind) && it->age != TreeAge::Sapling && it->age != TreeAge::Dead &&
                              it->age != TreeAge::Stump;
            for (const int level : {1, 2}) {
                const std::vector<CoverCell> cells = over->grow(ball, kEarthM, p, level, probe);
                CHECK(cells.size() < fine.size());
                CHECK(std::ranges::is_sorted(cells, {}, [](const CoverCell& c) {
                    return std::tuple{c.base, c.path, c.shell};
                }));
                if (!tree) continue;
                ++trees[kind][0];
                // With its crown: some of it is not of its trunk.
                std::set<DeepMaterial> materials;
                for (const CoverCell& c : cells) materials.insert(c.material);
                trees[kind][1] += materials.size() > 1 ? 1 : 0;
            }
        }
    }
    CHECK(trees.size() > 6);
    CHECK(trees[PieceKind::Acacia][0] > 10);
    for (const auto& [kind, n] : trees) {
        // The baobabs have thin crowns: one in five of the coarser ones loses it.
        const double most = kind == PieceKind::Baobab ? 0.6 : 0.9;
        if (n[1] < most * n[0]) std::printf("%s: %d of %d\n", to_string(kind), n[1], n[0]);
        CHECK(n[1] >= most * n[0]);
    }
}

namespace {

/// A cover that counts the times each piece is grown.
class Counted final : public DeepCover {
public:
    explicit Counted(std::shared_ptr<const DeepCover> of) : of_(std::move(of)) {}
    double max_over_m(double highest_m) const override { return of_->max_over_m(highest_m); }
    double reach_m() const override { return of_->reach_m(); }
    void places(const Vec3& centre, double angle, std::vector<CoverPlace>& out) const override {
        of_->places(centre, angle, out);
    }
    std::vector<CoverCell> grow(const DeepBall& ball, double sea_radius, const CoverPlace& place, int level,
                                CoverProbe& probe) const override {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            ++grown_[{place.base, place.depth, place.path, level}];
        }
        return of_->grow(ball, sea_radius, place, level, probe);
    }
    std::optional<CoverCanopy> canopy(const Vec3& corner, const CoverGround& ground) const override {
        return of_->canopy(corner, ground);
    }
    DeepMaterial far_top(const Vec3& dir, const CoverGround& ground, DeepMaterial top) const override {
        return of_->far_top(dir, ground, top);
    }
    std::string name() const override { return of_->name(); }

    std::size_t pieces() const { return grown_.size(); }
    int most_times() const {
        int most = 0;
        for (const auto& [key, times] : grown_) most = std::max(most, times);
        return most;
    }

private:
    std::shared_ptr<const DeepCover> of_;
    mutable std::mutex mutex_;
    mutable std::map<std::tuple<int, int, std::uint64_t, int>, int> grown_;
};

}  // namespace

TEST_CASE(ground_cover_is_grown_once_by_many_threads) {
    // The chunks of some stacks side by side, those of a stack one after the
    // other: many threads want the same ground and the same trees at once.
    const auto counted = std::make_shared<const Counted>(cover());
    const DeepTerrain terrain = planet(counted);
    const DeepBall& ball = terrain.ball();
    const Vec3 dir = in_the_woods(1)[0];
    const double ground = terrain.sea_radius() + bare().elevation(dir, 0);
    const Vec3 aside = cross(dir, Vec3{0.0, 0.0, 1.0}).normalized();
    std::vector<ChunkKey> keys;
    for (int i = 0; i < 6; ++i) {
        for (int up = -1; up < 5; ++up) {
            const Vec3 at = (dir + aside * (8.0 * i / kEarthM)).normalized() * (ground + 8.0 * up);
            const ChunkKey key = ball.chunk_of(*ball.locate(at));
            if (std::ranges::find(keys, key) == keys.end()) keys.push_back(key);
        }
    }
    ChunkStore store(terrain, nullptr, {.threads = 8, .meshes = true});
    store.request(keys);
    store.wait_idle();
    CHECK(counted->pieces() > 10);
    CHECK(counted->most_times() == 1);
    int plants = 0;
    for (const ChunkKey& key : keys) {
        const ChunkCells alone = covered().generate(ball.geometry(key));
        const ChunkStore::Cells held = store.find(key);
        CHECK(held != nullptr);
        if (!held) continue;
        CHECK(held->cells == alone.cells && held->uniform == alone.uniform);
        plants += held->cells != bare().generate(ball.geometry(key)).cells ? 1 : 0;
    }
    CHECK(plants > 0);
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

namespace {

constexpr DeepMaterial kOwnStalk = own_material(0), kOwnCap = own_material(1);
constexpr double kMastM = 60.0;  // higher than any of the library's

/// Nothing of the library's in any biome; masts at the great places and, if
/// so, mushrooms in the woods at the small ones.
PieceCatalogue own_pieces(bool mushrooms = true) {
    namespace m = modelling;
    PieceCatalogue out;
    const PieceKind mast = out.add({.name = "mast",
                                    .design =
                                        [](Random&, std::optional<double>) {
                                            m::Piece p;
                                            p.parts.push_back(m::stem(kOwnStalk, 0.0, kMastM));
                                            p.parts.push_back(m::part(kOwnCap, m::ellipsoid({0.0, 0.0, kMastM}, {5.0, 5.0, 3.0})));
                                            p.reach = 1'000.0;  // cut to reach_m
                                            p.height = kMastM + 3.0;
                                            p.trunk = kMastM;
                                            return p;
                                        },
                                    .reach_m = 20.0,
                                    .height_m = kMastM + 3.0,
                                    .plant = false});
    const PieceKind mushroom =
        out.add({.name = "mushroom",
                 .design =
                     [](Random& random, std::optional<double>) {
                         const double h = random.uniform(5.0, 8.0);
                         m::Piece p;
                         p.parts.push_back(m::stem(kOwnStalk, 0.0, h));
                         p.parts.push_back(m::part(kOwnCap, m::ellipsoid({0.0, 0.0, h}, {4.0, 4.0, 2.0})));
                         p.reach = 4.0;
                         p.height = h + 2.0;
                         p.trunk = h;
                         return p;
                     },
                 .reach_m = 4.0,
                 .height_m = 10.0,
                 .crown = {60.0, 25.0, kOwnCap}});
    for (std::size_t b = 0; b < surface::kBiomeCount; ++b) {
        const auto biome = static_cast<surface::Biome>(b);
        if (biome == surface::Biome::Sea) continue;
        out.clear(biome);
        out.grow(biome, {.kind = mast, .chance = 0.5}, true);
        if (mushrooms) out.grow(biome, {.kind = mushroom, .chance = 0.6, .habit = GrowthHabit::Wood});
    }
    return out;
}

std::shared_ptr<const GroundCover> own_cover(bool mushrooms = true) {
    return std::make_shared<const GroundCover>(climate_here(), GroundCoverParams{.seed = 1}, own_pieces(mushrooms));
}

}  // namespace

TEST_CASE(piece_catalogue_begins_with_the_librarys) {
    PieceCatalogue c;
    CHECK(c.changes().empty());
    for (std::size_t k = 0; k < kPieceKinds; ++k) {
        const auto kind = static_cast<PieceKind>(k);
        CHECK(c.piece(kind).name == to_string(kind));
        // Its bounds hold.
        for (std::uint64_t seed = 0; seed < 50; ++seed) {
            Random random(seed);
            const modelling::Piece p = c.piece(kind).design(random, {});
            CHECK(p.reach <= c.piece(kind).reach_m && p.height <= c.piece(kind).height_m);
        }
    }
    for (std::size_t b = 0; b < surface::kBiomeCount; ++b) {
        const auto biome = static_cast<surface::Biome>(b);
        const auto of = pieces_of(biome);
        for (const bool great : {false, true}) {
            for (const Growth& g : c.growths(biome, great)) CHECK(std::ranges::find(of, g.kind) != of.end());
        }
    }
    using enum surface::Biome;
    GroundPiece piece = c.piece(PieceKind::Oak);
    CHECK_THROWS(c.piece(static_cast<PieceKind>(kFirstOwnPiece)));
    CHECK_THROWS(c.piece(static_cast<PieceKind>(kPieceKinds)));
    CHECK_THROWS(c.add({}));
    piece.reach_m = PieceCatalogue::kMostReachM + 1.0;
    CHECK_THROWS(c.add(piece));
    piece.reach_m = 5.0;
    piece.height_m = std::nan("");
    CHECK_THROWS(c.add(piece));
    piece.height_m = 20.0;
    CHECK_THROWS(c.grow(Taiga, {.kind = static_cast<PieceKind>(kFirstOwnPiece), .chance = 0.1}));
    CHECK_THROWS(c.grow(Sea, {.kind = PieceKind::Oak, .chance = 0.1}));
    CHECK_THROWS(c.grow(Taiga, {.kind = PieceKind::Oak, .chance = 1.1}));
    CHECK_THROWS(c.grow(Taiga, {.kind = PieceKind::Bush, .chance = 0.1, .age = TreeAge::Old}));
    CHECK(c.changes().empty());  // by none of those
    const PieceKind own = c.add(piece);
    CHECK(is_own_piece(own) && std::string(to_string(own)) == "own" && c.piece(own).height_m == 20.0);
    while (c.growths(Taiga, false).size() < PieceCatalogue::kMostGrowths) c.grow(Taiga, {.kind = own, .chance = 0.01});
    CHECK_THROWS(c.grow(Taiga, {.kind = own, .chance = 0.01}));
    c.remove(Taiga, own);
    c.remove(Taiga, PieceKind::Spruce);
    for (const Growth& g : c.growths(Taiga, false)) CHECK(g.kind != own && g.kind != PieceKind::Spruce);
    c.clear(Taiga);
    CHECK(c.growths(Taiga, false).empty() && c.growths(Taiga, true).empty());
    for (int i = 1; i < 256 - kFirstOwnPiece; ++i) (void)c.add(piece);
    CHECK_THROWS(c.add(piece));
}

TEST_CASE(ground_cover_stands_pieces_of_ones_own) {
    const auto over = own_cover();
    // The edits over one cover are not for another.
    CHECK(over->name() != cover()->name() && over->name() == own_cover()->name());
    CHECK(over->name() != own_cover(false)->name());
    const DeepTerrain t = planet(over);
    const std::vector<Vec3> dirs = in_the_woods(40);
    Bare probe;
    int masts = 0, mushrooms = 0, crowns = 0, far = 0;
    for (const Vec3& dir : dirs) {
        std::vector<CoverPlace> places;
        over->places(dir, 0.0, places);
        for (const CoverPlace& p : places) {
            const auto kind = over->kind_at(p, probe);
            if (!kind) continue;
            CHECK(is_own_piece(*kind));
            const bool mast = over->pieces().piece(*kind).name == "mast";
            ++(mast ? masts : mushrooms);
            if (!mast || masts > 6) continue;
            // All of it is in the terrain, to its top.
            double highest = 0.0;
            int caps = 0;
            const double ground = t.sea_radius() + t.elevation(p.foot, 0);
            for (const CoverCell& c : over->grow(t.ball(), t.sea_radius(), p, 0, probe)) {
                CHECK(c.material == kOwnStalk || c.material == kOwnCap);
                highest = std::max(highest, t.ball().boundary(c.shell + 1) - ground);
                caps += c.material == kOwnCap ? 1 : 0;
            }
            CHECK(caps > 0 && std::abs(highest - (kMastM + 3.0)) < 3.0);
            const auto cell = t.ball().locate(p.foot * (ground + kMastM));
            CHECK(cell.has_value());
            const ChunkGeometry g = t.ball().geometry(t.ball().chunk_of(*cell, 0));
            CHECK(std::ranges::count(t.generate(g).cells, static_cast<std::uint8_t>(kOwnCap)) > 0);
        }
        // From far, their crowns alone.
        const double e = bare().elevation(dir, 0);
        if (const auto crown = over->canopy(dir, {e, 0.0, 0.0})) {
            ++crowns;
            CHECK(crown->material == kOwnCap && crown->height_m > 15.0);
        }
        const DeepMaterial top = over->far_top(dir, {e, 0.0, 0.0}, DeepMaterial::Forest);
        CHECK(top == DeepMaterial::Forest || top == kOwnCap);
        far += top == kOwnCap ? 1 : 0;
    }
    CHECK(masts > 5 && mushrooms > 5 && crowns > 3 && far > 3);
}

TEST_CASE(ground_cover_of_own_pieces_is_the_same_in_chunks_halos_and_cells) {
    check_chunks(planet(own_cover()), bare(), in_the_woods(2));
}

TEST_CASE(known_terrain_is_the_terrain_whatever_the_season) {
    const auto leaves = std::make_shared<TreeLeaves>();
    const auto ice = std::make_shared<SeaIce>();
    const DeepTerrain terrain(
        DeepBall({.radius = kEarthM + 20'000.0, .depth = 45}),
        deep_terrain_params(PlanetConfig{}.tectonics, *models().climate_planet),
        std::make_shared<const BiomeSurface>(climate_here()), {},
        std::make_shared<const GroundCover>(climate_here(), GroundCoverParams{.seed = 1}, PieceCatalogue{}, leaves), {},
        ice);
    const DeepBall& ball = terrain.ball();
    KnownTerrain known(terrain);
    // Cells of every level about the tops of the trees, and of the sea's:
    // few of some chunks, and more than are worked out alone of others.
    std::mt19937 random(5);
    std::vector<ChunkCell> cells;
    std::vector<Vec3> places = land_of(surface::Biome::TemperateForest, 0.0, 10.0, 2);
    CHECK(places.size() == 2);
    for (const Vec3& dir : random_directions(200, 8)) {
        if (terrain.elevation(dir, 0) > -200.0) continue;
        places.push_back(dir);
        break;
    }
    CHECK(places.size() == 3);
    for (const Vec3& dir : places) {
        const double ground = std::max(0.0, terrain.elevation(dir, 0));
        for (int level = 0; level <= 4; ++level) {
            const ChunkCell at = ball.cell_of(*ball.locate(dir * (terrain.sea_radius() + ground - 0.1)), level);
            const std::size_t count = level % 2 == 0 ? 2 * KnownTerrain::most_alone(level) : KnownTerrain::most_alone(level) / 4;
            for (std::size_t i = 0; i < count; ++i) {
                cells.push_back({at.key, static_cast<std::uint32_t>(random() % ball.cell_count(at.key))});
            }
            cells.push_back(at);
        }
    }
    std::ranges::shuffle(cells, random);
    const auto check = [&] {
        std::vector<std::uint8_t> expected;
        for (const DeepMaterial m : terrain.materials(cells)) expected.push_back(static_cast<std::uint8_t>(m));
        // A few at a time, all at once, and once known.
        for (std::size_t i = 0; i < cells.size(); i += 7) {
            const std::size_t n = std::min<std::size_t>(7, cells.size() - i);
            const std::vector<std::uint8_t> some = known.values(std::span(cells).subspan(i, n));
            CHECK(std::equal(some.begin(), some.end(), expected.begin() + static_cast<std::ptrdiff_t>(i)));
        }
        CHECK(known.values(cells) == expected);
        CHECK(KnownTerrain(terrain).values(cells) == expected);
        return expected;
    };
    const std::vector<std::uint8_t> summer = check();
    leaves->set([](DeepMaterial, const Vec3&, double) { return 0.0; });
    const std::vector<std::uint8_t> winter = check();
    CHECK(winter != summer);
    ice->set([](const Vec3&) { return 1.0; });
    CHECK(check() != winter);
    leaves->set({});
    ice->set({});
    CHECK(check() == summer);
    CHECK(known.values({}).empty());
}

TEST_CASE(ground_cover_sheds_its_leaves_tree_by_tree_and_the_store_makes_it_again) {
    const auto with = [](std::shared_ptr<const TreeLeaves> leaves) {
        return std::make_shared<const GroundCover>(climate_here(), GroundCoverParams{.seed = 1}, PieceCatalogue{},
                                                   std::move(leaves));
    };
    const auto all_at = [](double share) {
        return [share](DeepMaterial, const Vec3&, double) { return share; };
    };
    const auto leaves = std::make_shared<TreeLeaves>();
    const DeepTerrain terrain = planet(with(leaves));
    const DeepBall& ball = terrain.ball();
    std::vector<ChunkKey> keys;
    for (const Vec3& dir : land_of(surface::Biome::TemperateForest, 0.0, 10.0, 6)) {
        for (int level = 0; level <= terrain.coarsest_piece_level(); ++level) {
            for (int up = 0; up < 3; ++up) {
                ChunkKey key = ball.chunk_of(*ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, level))), level);
                key.group += static_cast<std::uint32_t>(up);
                keys.push_back(key);
            }
        }
    }
    CHECK(!keys.empty());
    ChunkStore store(terrain, nullptr, {.threads = 4, .meshes = true});
    // As a terrain that never had another share has them, and how many cells
    // of leaves that shed there are.
    const auto check = [&](double share) {
        store.wait_idle();
        CHECK(store.pending() == 0);
        const auto fixed = std::make_shared<TreeLeaves>();
        fixed->set(all_at(share));
        const DeepTerrain other = planet(with(fixed));
        std::size_t shed = 0;
        for (const ChunkKey& key : keys) {
            const ChunkStore::Cells held = store.find(key);
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo;
            const ChunkCells alone = other.generate(g, halo);
            CHECK(held != nullptr && held->cells == alone.cells);
            const auto mesh = store.find_mesh(key);
            const auto under = sheltered_layers(other, g, alone, halo);
            CHECK(mesh != nullptr && mesh->opaque ==
                                         build_chunk_mesh(g, alone, halo, deep_material_kinds(), {.sheltered = under}).opaque);
            for (const std::uint8_t c : alone.cells) {
                const auto m = static_cast<DeepMaterial>(c);
                shed += m == DeepMaterial::Leaves || m == DeepMaterial::BeechLeaves || m == DeepMaterial::BirchLeaves ||
                                m == DeepMaterial::PoplarLeaves || m == DeepMaterial::WillowLeaves ||
                                m == DeepMaterial::LarchNeedles
                            ? 1
                            : 0;
            }
        }
        return shed;
    };
    store.request(keys);
    const std::size_t summer = check(1.0);
    CHECK(summer > 0);
    leaves->set(all_at(0.0));
    store.renew();
    CHECK(check(0.0) == 0);
    // Changed again while they are being made.
    leaves->set(all_at(1.0));
    store.renew();
    leaves->set(all_at(0.5));
    store.renew();
    const std::size_t half = check(0.5);
    CHECK(half > 0 && half < summer);
    // Those not wanted are not kept as they were.
    store.request(std::span(keys).first(1));
    leaves->set({});
    store.renew();
    store.request(keys);
    CHECK(check(1.0) == summer);
}
