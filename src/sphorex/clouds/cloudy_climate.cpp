// The climate and its clouds, solved together.
#include "sphorex/clouds/cloudy_climate.hpp"
#include "sphorex/clouds/clouds.hpp"
#include "detail.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace sphorex::clouds {

namespace {

constexpr detail::Require require{"cloudy climate"};

}  // namespace

CloudyClimate::CloudyClimate(std::shared_ptr<const climate::ClimateMap> map, std::shared_ptr<const climate::Precipitation> precipitation)
    : map_(std::move(map)), precipitation_(std::move(precipitation)) {
    require(map_ != nullptr && precipitation_ != nullptr, "a climate and its precipitation are required");
    require(map_->cell_count() == precipitation_->cell_count() &&
                map_->samples_per_year() == precipitation_->samples_per_year() &&
                map_->year_days() == precipitation_->year_days(),
            "the precipitation was not solved on this climate");
}

CloudyClimate solve_cloudy_climate(const terrain::VoxelPlanet& planet, const star::StarSystem& star,
                                   const climate::ClimateParams& climate, const climate::PrecipitationParams& precipitation,
                                   const CloudyClimate& warm_start, std::span<const double> land_ice_m,
                                   const CloudParams& cloud_params) {
    require(precipitation.feedback_passes >= 0, "feedback_passes must not be negative");
    // The climate under some clouds and its precipitation, from a solution before.
    // The clouds of a solution: their cover, and how their genera shade and warm.
    // (The cover is that of `solved`'s precipitation, which outlives the solve.)
    struct Clouds {
        const climate::YearlyField<double>* cover = nullptr;
        CloudField::RadiativeCover kinds;
    };
    auto clouds_of = [&](const CloudyClimate& solved) {
        return Clouds{&solved.precipitation().cloud_cover(), CloudField(solved, cloud_params, 0).radiative_cover()};
    };
    auto solve = [&](const CloudyClimate& from, const Clouds& clouds) {
        auto map = std::make_shared<const climate::ClimateMap>(
            planet, star, climate,
            climate::ClimateInputs{.warm_start = from.shared_map().get(),
                          .land_ice_m = land_ice_m,
                          .cloud_cover = clouds.cover,
                          .cloud_shade = clouds.cover ? &clouds.kinds.shade : nullptr,
                          .cloud_greenhouse = clouds.cover ? &clouds.kinds.greenhouse : nullptr});
        auto rain =
            std::make_shared<const climate::Precipitation>(*map, star, precipitation, from.shared_precipitation().get());
        return CloudyClimate(std::move(map), std::move(rain));
    };
    int passes = precipitation.feedback_passes;
    // The warm start's clouds, when they fit this climate's mesh and year.
    Clouds clouds;
    if (passes > 0 && warm_start && warm_start.map().samples_per_year() == climate.steps_per_year &&
        warm_start.map().params().grid_depth == climate.grid_depth &&
        warm_start.map().mesh_depth() == std::min(climate.grid_depth, planet.grid().depth())) {
        clouds = clouds_of(warm_start);
        --passes;
    }
    CloudyClimate out = solve(warm_start, clouds);
    for (int pass = 0; pass < passes; ++pass) out = solve(out, clouds_of(out));
    return out;
}

}  // namespace sphorex::clouds
