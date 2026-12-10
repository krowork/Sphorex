// The climate and its clouds, solved together.
#include "sphorex/climate/precipitation.hpp"
#include "detail.hpp"

#include <algorithm>
#include <memory>

namespace sphorex::climate {

namespace {

constexpr detail::Require require{"precipitation"};

}  // namespace

CloudyClimate solve_cloudy_climate(const terrain::VoxelPlanet& planet, const star::StarSystem& star,
                                   const ClimateParams& climate,
                                   const PrecipitationParams& precipitation, const CloudyClimate* warm_start,
                                   std::span<const double> land_ice_m) {
    require(precipitation.feedback_passes >= 0, "feedback_passes must not be negative");
    const ClimateMap* warm_climate = warm_start ? warm_start->climate.get() : nullptr;
    const Precipitation* warm_rain = warm_start ? warm_start->precipitation.get() : nullptr;
    int passes = precipitation.feedback_passes;
    // The warm start's clouds, when they fit this climate's mesh and year.
    std::span<const double> clouds;
    if (passes > 0 && warm_climate && warm_rain && warm_rain->samples_per_year() == climate.steps_per_year &&
        warm_climate->params().grid_depth == climate.grid_depth &&
        warm_climate->mesh_depth() == std::min(climate.grid_depth, planet.grid().depth())) {
        clouds = warm_rain->cloud_cover_samples();
        --passes;
    }
    CloudyClimate out;
    out.climate = std::make_shared<const ClimateMap>(planet, star, climate, warm_climate, land_ice_m, clouds);
    out.precipitation = std::make_shared<const Precipitation>(*out.climate, star, precipitation, warm_rain);
    for (int pass = 0; pass < passes; ++pass) {
        out.climate = std::make_shared<const ClimateMap>(planet, star, climate, out.climate.get(), land_ice_m,
                                                         out.precipitation->cloud_cover_samples());
        out.precipitation = std::make_shared<const Precipitation>(*out.climate, star, precipitation,
                                                                  out.precipitation.get());
    }
    return out;
}

}  // namespace sphorex::climate
