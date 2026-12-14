#include "sphorex/surface/biomes.hpp"

#include "detail.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <limits>

namespace sphorex::surface {

namespace {

constexpr detail::Require require{"biomes"};

/// Half the width of the blend across the borders: of the temperatures (K),
/// and of the moistures as a share of each.
constexpr double kBlendK = 1.5;
constexpr double kBlendMoisture = 0.2;

/// How far `x` is over the border at `at`: 0 under it, 1 over it and, with a
/// blend, a smooth step `half_width` to each side.
double over(double x, double at, double half_width, bool blend) {
    if (!blend) return x >= at ? 1.0 : 0.0;
    return detail::smoothstep(at - half_width, at + half_width, x);
}

BiomeWeights weigh(const BiomeClimate& climate, bool blend) {
    BiomeWeights out{};
    auto add = [&](Biome biome, double share) { out[static_cast<std::size_t>(biome)] += share; };
    auto warmer = [&](double t, double at) { return over(t, at, kBlendK, blend); };
    const double moisture = climate.moisture();
    auto wetter = [&](double at) { return over(moisture, at, kBlendMoisture * at, blend); };

    const double thaws = climate.ice_sheet ? 0.0 : warmer(climate.warmest_c, Biomes::kIceWarmestC);
    const double trees = thaws * warmer(climate.warmest_c, Biomes::kTreeLineWarmestC);
    add(Biome::Ice, 1.0 - thaws);
    add(Biome::Tundra, thaws - trees);

    const double mild = trees * warmer(climate.mean_c, Biomes::kColdMeanC);
    const double warm = mild * warmer(climate.mean_c, Biomes::kWarmMeanC);
    const double cold = trees - mild;
    const double temperate = mild - warm;

    const double cold_wet = wetter(Biomes::kColdDryMoisture);
    add(Biome::ColdSteppe, cold * (1.0 - cold_wet));
    add(Biome::Taiga, cold * cold_wet);

    // Over the second border only once over the first.
    const double damp = wetter(Biomes::kDryMoisture);
    const double temperate_wet = damp * wetter(Biomes::kTemperateWetMoisture);
    add(Biome::ColdDesert, temperate * (1.0 - damp));
    add(Biome::Grassland, temperate * (damp - temperate_wet));
    add(Biome::TemperateForest, temperate * temperate_wet);

    const double warm_wet = damp * wetter(Biomes::kWarmWetMoisture);
    add(Biome::Desert, warm * (1.0 - damp));
    add(Biome::Savanna, warm * (damp - warm_wet));
    add(Biome::TropicalForest, warm * warm_wet);
    return out;
}

}  // namespace

const char* to_string(Biome biome) {
    switch (biome) {
        case Biome::Sea: return "sea";
        case Biome::Ice: return "ice";
        case Biome::Tundra: return "tundra";
        case Biome::ColdSteppe: return "cold steppe";
        case Biome::Taiga: return "taiga";
        case Biome::ColdDesert: return "cold desert";
        case Biome::Grassland: return "grassland";
        case Biome::TemperateForest: return "temperate forest";
        case Biome::Desert: return "desert";
        case Biome::Savanna: return "savanna";
        case Biome::TropicalForest: return "tropical forest";
    }
    return "?";
}

double BiomeClimate::moisture() const {
    return evaporation_mm_day > 0.0 ? precipitation_mm_day / evaporation_mm_day
                                    : std::numeric_limits<double>::infinity();
}

BiomeWeights biome_weights(const BiomeClimate& climate) { return weigh(climate, true); }

Biome classify_biome(const BiomeClimate& climate) {
    // Without a blend one of them has it all.
    const BiomeWeights all = weigh(climate, false);
    return static_cast<Biome>(std::max_element(all.begin(), all.end()) - all.begin());
}

Biomes::Biomes(const terrain::VoxelPlanet& planet, const climate::SurfaceClimate& climate,
               double pet_mm_per_day_per_k) {
    require(static_cast<bool>(climate), "they need a climate");
    require(pet_mm_per_day_per_k >= 0.0, "the potential evaporation must not be negative");
    const climate::ClimateMap& map = climate.map();
    const auto& columns = planet.columns();
    require(map.column_count() == columns.size(), "the climate must be of a planet with the same columns");
    // Per year of the planet → per day.
    const double to_mm_day = 1000.0 / map.year_days();
    const VertexField<double> rain = map.mesh().at_vertices(climate.precipitation().annual_precipitation_m());
    columns_.resize(columns.size());
    detail::in_parallel(columns.size(), [&](const detail::Part& part) {
        for (ColumnIndex c{part.first()}; c < part.last(); ++c) {
            const climate::ClimateMap::ColumnYear year = map.column_year(c);
            Column& out = columns_[c];
            out.climate = {year.mean, year.max, year.warmth, to_mm_day * map.column_vertex_field(c, rain),
                           pet_mm_per_day_per_k * year.warmth, map.land_ice_m(map.column_cell(c)) > 0.0};
            if (planet.water_shells(columns[c]) == 0) out.kind = classify_biome(out.climate);
        }
    });
}

BiomeWeights Biomes::weights(std::size_t c) const {
    if (columns_[c].kind != Biome::Sea) return biome_weights(columns_[c].climate);
    BiomeWeights sea{};
    sea[static_cast<std::size_t>(Biome::Sea)] = 1.0;
    return sea;
}

}  // namespace sphorex::surface
