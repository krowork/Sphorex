// The climate and its clouds, solved together.
#include "sphorex/climate/cloudy_climate.hpp"
#include "detail.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace sphorex::climate {

namespace {

constexpr detail::Require require{"cloudy climate"};

}  // namespace

CloudyClimate::CloudyClimate(std::shared_ptr<const ClimateMap> map, std::shared_ptr<const Precipitation> precipitation)
    : map_(std::move(map)), precipitation_(std::move(precipitation)) {
    require(map_ != nullptr && precipitation_ != nullptr, "a climate and its precipitation are required");
    require(map_->cell_count() == precipitation_->cell_count() &&
                map_->samples_per_year() == precipitation_->samples_per_year() &&
                map_->year_days() == precipitation_->year_days(),
            "the precipitation was not solved on this climate");
}

CloudyClimate solve_cloudy_climate(const terrain::VoxelPlanet& planet, const star::StarSystem& star,
                                   const ClimateParams& climate, const PrecipitationParams& precipitation,
                                   const CloudyClimate& warm_start, std::span<const double> land_ice_m) {
    require(precipitation.feedback_passes >= 0, "feedback_passes must not be negative");
    // The climate under some clouds and its precipitation, from a solution before.
    auto solve = [&](const CloudyClimate& from, std::span<const double> clouds) {
        auto map = std::make_shared<const ClimateMap>(
            planet, star, climate,
            ClimateInputs{.warm_start = from.shared_map().get(), .land_ice_m = land_ice_m, .cloud_cover = clouds});
        auto rain =
            std::make_shared<const Precipitation>(*map, star, precipitation, from.shared_precipitation().get());
        return CloudyClimate(std::move(map), std::move(rain));
    };
    int passes = precipitation.feedback_passes;
    // The warm start's clouds, when they fit this climate's mesh and year.
    std::span<const double> clouds;
    if (passes > 0 && warm_start && warm_start.map().samples_per_year() == climate.steps_per_year &&
        warm_start.map().params().grid_depth == climate.grid_depth &&
        warm_start.map().mesh_depth() == std::min(climate.grid_depth, planet.grid().depth())) {
        clouds = warm_start.precipitation().cloud_cover().samples();
        --passes;
    }
    CloudyClimate out = solve(warm_start, clouds);
    for (int pass = 0; pass < passes; ++pass) out = solve(out, out.precipitation().cloud_cover().samples());
    return out;
}

}  // namespace sphorex::climate
