// Sphorex procgen — the climate of a planet's models at any place and height,
// for the ground of a DeepTerrain.
//
// The climate is worked out on the planet's columns, some hundreds of
// kilometres wide, and each column has the temperatures of its own height.
// DeepClimate carries them down to any place as SphereFields over the
// columns, at the sea level: the mean temperature of the year and half its
// swing, the precipitation and the ice sheets. At a place and a height, the
// temperature is that at the sea level less the lapse rate over the height
// and the ice on it, so a peak a kilometre over the column around it is
// 6.5 °C colder than it, and the biome follows (Biomes' rules).
//
// What the year does to a place is taken as a sine between its coldest and
// warmest times: the mean of what it has over 0 °C (BiomeClimate::warmth_c),
// which the evaporation grows with, comes from it (sinusoid_warmth()).
//
// The fields are continuous, so the biomes' borders run across the columns
// rather than along their edges.
#pragma once

#include "sphorex/procgen/planet_models.hpp"
#include "sphorex/sphere_field.hpp"
#include "sphorex/surface/biomes.hpp"

namespace sphorex::procgen {

/// The mean over a year of max(0, T), for T going as a sine around `mean_c`
/// by `half_range_c` either way (°C).
[[nodiscard]] double sinusoid_warmth(double mean_c, double half_range_c);

class DeepClimate {
public:
    /// Ice thinner than this (m), as the field thins out at the edges of the
    /// sheets, is not a sheet.
    static constexpr double kIceSheetM = 10.0;

    /// Throws std::invalid_argument for models without a planet, a climate
    /// or biomes.
    explicit DeepClimate(const PlanetModels& models);

    /// At the sea level of the climate (that of `climate_planet`).
    [[nodiscard]] const SphereField& mean_c() const noexcept { return mean_c_; }
    /// Half the difference between the warmest and coldest times of the year.
    [[nodiscard]] const SphereField& half_range_c() const noexcept { return half_range_c_; }
    /// Rain and snow, mean of the year.
    [[nodiscard]] const SphereField& precipitation_mm_day() const noexcept { return precipitation_; }
    /// Thickness of the ice sheets.
    [[nodiscard]] const SphereField& ice_m() const noexcept { return ice_m_; }
    [[nodiscard]] double lapse_rate_k_per_km() const noexcept { return lapse_; }
    [[nodiscard]] double pet_mm_per_day_per_k() const noexcept { return pet_; }

    /// The climate of a place on land (a direction from the centre), its
    /// ground `elevation_m` over the sea level (under it counts as at it).
    [[nodiscard]] surface::BiomeClimate climate_at(const Vec3& dir, double elevation_m) const;
    [[nodiscard]] surface::Biome biome_at(const Vec3& dir, double elevation_m) const {
        return surface::classify_biome(climate_at(dir, elevation_m));
    }
    [[nodiscard]] surface::BiomeWeights weights_at(const Vec3& dir, double elevation_m) const {
        return surface::biome_weights(climate_at(dir, elevation_m));
    }

private:
    struct Built;
    explicit DeepClimate(Built built);

    SphereField mean_c_;
    SphereField half_range_c_;
    SphereField precipitation_;
    SphereField ice_m_;
    double lapse_ = 0.0;
    double pet_ = 0.0;
};

}  // namespace sphorex::procgen
