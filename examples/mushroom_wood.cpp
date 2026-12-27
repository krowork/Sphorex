// Sphorex example — a piece of one's own among the library's trees: giant
// mushrooms in the temperate forests, in place of the oaks.
// See docs/extending.md.
#include <sphorex/procgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <optional>

using namespace sphorex;
using namespace sphorex::terrain;

namespace {

constexpr DeepMaterial kStalk = own_material(0);
constexpr DeepMaterial kCap = own_material(1);

/// One of them: no two alike, by what is drawn from `random`.
procgen::modelling::Piece mushroom(Random& random, std::optional<double>) {
    namespace m = procgen::modelling;
    const double height = random.uniform(7.0, 11.0);
    const double wide = random.uniform(3.5, 5.0);
    const m::Path stalk = m::bent(height, random.uniform(0.0, m::kTurn), random.uniform(0.0, 1.5));
    const Vec3 top = stalk(height);
    m::Piece out;
    out.parts.push_back(m::bent_stem(kStalk, height, stalk));
    out.parts.push_back(m::part(kCap, m::ellipsoid(top, {wide, wide, 1.8})));
    out.reach = wide + 1.5;
    out.height = height + 2.0;
    out.trunk = height;  // also in the coarser cells
    out.path = stalk;
    return out;
}

}  // namespace

int main() {
    // Coarse models and no running water, to be quick.
    procgen::PlanetConfig config;
    config.columns.depth = 5;
    config.climate.grid_depth = 3;
    procgen::DeepPlanetConfig deep;
    deep.carved = false;
    deep.rivers.min_discharge_m3s = -1.0;

    constexpr auto kWoods = surface::Biome::TemperateForest;
    procgen::DeepPlanetParts parts;
    const procgen::PieceKind kind = parts.pieces.add({.name = "mushroom 1",
                                                      .design = mushroom,
                                                      .reach_m = 6.5,
                                                      .height_m = 13.0,
                                                      .crown = {.area_m2 = 55.0, .height_m = 9.0, .material = kCap}});
    parts.pieces.remove(kWoods, procgen::PieceKind::Oak);
    parts.pieces.grow(kWoods, {.kind = kind, .chance = 0.15, .habit = procgen::GrowthHabit::Wood});
    const procgen::DeepPlanet planet = procgen::build_deep_planet(config, deep, {}, nullptr, {}, parts);
    const DeepTerrain& terrain = *planet.terrain;

    // The chunks of cells of a metre over the ground of some woods.
    constexpr int kPlaces = 4'000;
    int woods = 0;
    std::ptrdiff_t cells = 0;
    for (int i = 0; i < kPlaces && woods < 20; ++i) {
        const double z = 1.0 - (2.0 * i + 1.0) / kPlaces;
        const double turn = std::numbers::pi * (3.0 - std::sqrt(5.0)) * i;
        const double r = std::sqrt(1.0 - z * z);
        const Vec3 dir{r * std::cos(turn), r * std::sin(turn), z};
        const double elevation = terrain.elevation(dir, 0);
        if (elevation < 10.0 || planet.climate->biome_at(dir, elevation) != kWoods) continue;
        const std::optional<DeepCellId> cell = terrain.ball().locate(dir * (terrain.sea_radius() + elevation + 5.0));
        if (!cell) return 1;
        const ChunkCells chunk = terrain.generate(terrain.ball().geometry(terrain.ball().chunk_of(*cell, 0)));
        ++woods;
        cells += std::ranges::count(chunk.cells, static_cast<std::uint8_t>(kCap));
    }
    std::printf("%td cells of mushroom caps in %d chunks of temperate forest\n", cells, woods);
    return cells > 0 ? 0 : 1;
}
