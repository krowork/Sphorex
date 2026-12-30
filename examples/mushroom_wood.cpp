// Sphorex example — a piece of one's own among the library's trees: giant
// mushrooms in the temperate forests, in place of the oaks.
// See docs/extending.md.
#include "mushrooms.hpp"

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

int main() {
    // Coarse models and no running water, to be quick.
    procgen::PlanetConfig config;
    config.columns.depth = 6;
    config.climate.grid_depth = 4;
    procgen::DeepPlanetConfig deep;
    deep.carved = false;
    deep.rivers.min_discharge_m3s = -1.0;

    procgen::DeepPlanetParts parts;
    parts.pieces = mushrooms::pieces();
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
        if (elevation < 10.0 || planet.climate->biome_at(dir, elevation) != mushrooms::kWoods) continue;
        const std::optional<DeepCellId> cell = terrain.ball().locate(dir * (terrain.sea_radius() + elevation + 5.0));
        if (!cell) return 1;
        const ChunkCells chunk = terrain.generate(terrain.ball().geometry(terrain.ball().chunk_of(*cell, 0)));
        ++woods;
        cells += std::ranges::count(chunk.cells, static_cast<std::uint8_t>(mushrooms::kCap));
    }
    std::printf("%td cells of mushroom caps in %d chunks of temperate forest\n", cells, woods);
    return cells > 0 ? 0 : 1;
}
