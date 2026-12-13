// Sphorex clouds — a climate and its water cycle, solved together.
//
// The clouds of Precipitation shade and warm the surface whose temperatures
// (ClimateMap) make them. solve_cloudy_climate() solves both in turns, and
// CloudyClimate keeps the two together for the models that come after:
// CloudField and Rivers.
#pragma once

#include "sphorex/climate/climate_map.hpp"
#include "sphorex/clouds/cloud_params.hpp"
#include "sphorex/climate/precipitation.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <memory>
#include <span>

namespace sphorex::clouds {

/// A climate and the precipitation solved on it: both, or neither (by
/// default). Copies share the models, and are equal when they do.
class CloudyClimate {
public:
    CloudyClimate() = default;
    /// Throws std::invalid_argument if either is null, or if they differ in
    /// mesh, samples per year or length of the year.
    CloudyClimate(std::shared_ptr<const climate::ClimateMap> map, std::shared_ptr<const climate::Precipitation> precipitation);

    /// Whether it holds the models: the references below need them.
    [[nodiscard]] explicit operator bool() const noexcept { return map_ != nullptr; }

    /// The temperatures and the ice, on the planet's surface.
    [[nodiscard]] const climate::ClimateMap& map() const noexcept { return *map_; }
    /// The winds, the moisture, the clouds and the rain.
    [[nodiscard]] const climate::Precipitation& precipitation() const noexcept { return *precipitation_; }
    /// The same, to share (null without models).
    [[nodiscard]] const std::shared_ptr<const climate::ClimateMap>& shared_map() const noexcept { return map_; }
    [[nodiscard]] const std::shared_ptr<const climate::Precipitation>& shared_precipitation() const noexcept {
        return precipitation_;
    }

    friend bool operator==(const CloudyClimate&, const CloudyClimate&) = default;

private:
    std::shared_ptr<const climate::ClimateMap> map_;
    std::shared_ptr<const climate::Precipitation> precipitation_;
};

/// Solves the climate with its clouds: the climate (under the clouds of
/// `warm_start`, when it has models on the same mesh and year, otherwise
/// under the reference cover), its precipitation, and then
/// precipitation.feedback_passes times the climate again under the clouds
/// just found (one pass fewer when it started from the warm start's clouds)
/// and its precipitation. Every solve starts from the previous one. The
/// precipitation returned is that of the climate returned; the climate's
/// clouds are those of the pass before (they differ little). With
/// feedback_passes = 0 the clouds never enter the climate. `land_ice_m`: as
/// ClimateInputs::land_ice_m. `clouds`: the clouds whose genera shade and warm
/// the climate (CloudField::radiative_cover(); only lowest_base_km,
/// water_content_g_m3, high_depth_km and genus_feedback matter).
[[nodiscard]] CloudyClimate solve_cloudy_climate(const terrain::VoxelPlanet& planet, const star::StarSystem& star,
                                                 const climate::ClimateParams& climate,
                                                 const climate::PrecipitationParams& precipitation,
                                                 const CloudyClimate& warm_start = {},
                                                 std::span<const double> land_ice_m = {},
                                                 const CloudParams& clouds = {});

}  // namespace sphorex::clouds
