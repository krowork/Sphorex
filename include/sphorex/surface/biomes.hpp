// Sphorex surface — the biomes of the land, from its temperature and its rain.
//
// Each land column gets one biome from its climate over the year, in the
// manner of Whittaker's diagram:
//
//  * Warmth. Under an ice sheet, or where no day of the year gets above
//    kIceWarmestC, the ground is ice. Where the warmest season stays under
//    kTreeLineWarmestC no tree grows: tundra. The rest is cold, temperate or
//    warm by its mean temperature (kColdMeanC, kWarmMeanC). The temperatures
//    are those of the surface, so mountains go through the same belts as
//    they rise as the planet does towards its poles.
//  * Moisture. The precipitation over the potential evaporation, which grows
//    with the temperature above 0 °C as that of the rivers does
//    (RiverParams::pet_mm_per_day_per_k): the same rain that keeps a forest
//    in a cool land leaves a hot one dry.
//
//              dry           between        wet
//    warm      desert        savanna        tropical forest
//    temperate cold desert   grassland      temperate forest
//    cold      cold steppe   taiga          taiga
//
// Rates are per day, not per year, so the biomes mean the same on planets
// with years of any length. The seasons of the rain do not count.
//
// classify_biome() draws sharp borders; biome_weights() blends the biomes on
// the two sides of each, to draw them.
#pragma once

#include "sphorex/climate/surface_climate.hpp"
#include "sphorex/surface/rivers.hpp"
#include "sphorex/terrain/column_planet.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::surface {

enum class Biome : std::uint8_t {
    Sea,              ///< flooded column: no land biome
    Ice,              ///< ice sheets and ground that never thaws
    Tundra,           ///< summers too cool for trees
    ColdSteppe,
    Taiga,
    ColdDesert,
    Grassland,
    TemperateForest,
    Desert,
    Savanna,
    TropicalForest,
};
inline constexpr std::size_t kBiomeCount = 11;

[[nodiscard]] const char* to_string(Biome biome);

/// What the biome of a place on land depends on.
struct BiomeClimate {
    double mean_c = 0.0;                ///< annual mean temperature of the surface (°C)
    double warmest_c = 0.0;             ///< of the warmest time of the year (°C)
    double warmth_c = 0.0;              ///< annual mean of the temperature above 0 °C (colder counts as 0)
    double precipitation_mm_day = 0.0;  ///< annual mean, rain and snow
    double evaporation_mm_day = 0.0;    ///< potential evaporation, annual mean
    bool ice_sheet = false;             ///< under an ice sheet

    /// Precipitation over the potential evaporation (infinite where nothing
    /// evaporates).
    [[nodiscard]] double moisture() const;
};

/// Share of each biome (by its number) at a place on land, summing to 1: all
/// of one far from the borders, half and half on them.
using BiomeWeights = std::array<double, kBiomeCount>;
[[nodiscard]] BiomeWeights biome_weights(const BiomeClimate& climate);
/// The one biome of a place on land.
[[nodiscard]] Biome classify_biome(const BiomeClimate& climate);

class Biomes {
public:
    // The borders.
    static constexpr double kIceWarmestC = 0.0;
    static constexpr double kTreeLineWarmestC = 10.0;
    static constexpr double kColdMeanC = 4.0;
    static constexpr double kWarmMeanC = 18.0;
    /// Moisture under which the land is dry, and over which it is wet.
    static constexpr double kDryMoisture = 0.2;
    static constexpr double kColdDryMoisture = 0.35;
    static constexpr double kTemperateWetMoisture = 0.6;
    static constexpr double kWarmWetMoisture = 0.8;
    /// Biomes of `planet` under its `climate`, which may have been solved with
    /// a higher sea (see Rivers). `pet_mm_per_day_per_k`: the potential
    /// evaporation per kelvin above 0 °C, that of the rivers on the planet
    /// (RiverParams::pet_mm_per_day_per_k). Throws std::invalid_argument for
    /// an empty climate, one of a planet with other columns, or a negative
    /// evaporation.
    Biomes(const terrain::ColumnPlanet& planet, const climate::SurfaceClimate& climate,
           double pet_mm_per_day_per_k = RiverParams{}.pet_mm_per_day_per_k);

    [[nodiscard]] std::size_t column_count() const noexcept { return columns_.size(); }

    // Per column (same indices as ColumnPlanet::columns()).
    [[nodiscard]] Biome kind(std::size_t c) const { return columns_[c].kind; }
    /// The climate it comes from (of the sea's surface on sea columns).
    [[nodiscard]] const BiomeClimate& climate(std::size_t c) const { return columns_[c].climate; }
    /// biome_weights() of a land column; all Sea on the others.
    [[nodiscard]] BiomeWeights weights(std::size_t c) const;

private:
    struct Column {
        BiomeClimate climate;
        Biome kind = Biome::Sea;
    };
    std::vector<Column> columns_;
};

}  // namespace sphorex::surface
