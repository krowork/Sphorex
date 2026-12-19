// The climate and its clouds, solved together.
#include "sphorex/clouds/cloudy_climate.hpp"
#include "sphorex/clouds/cloud_genera.hpp"
#include "detail.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace sphorex::clouds {

namespace {

constexpr detail::Require require{"cloudy climate"};

}  // namespace

climate::SurfaceClimate solve_cloudy_climate(const terrain::VoxelPlanet& planet, const star::StarSystem& star,
                                   const climate::ClimateParams& climate, const climate::PrecipitationParams& precipitation,
                                   const climate::SurfaceClimate& warm_start, std::span<const double> land_ice_m,
                                   const CloudParams& cloud_params) {
    require(precipitation.feedback_passes >= 0, "feedback_passes must not be negative");
    // The climate under some clouds and its precipitation, from a solution before.
    // The clouds of a solution: their cover, and how their genera shade and warm.
    // (The cover is that of `solved`'s precipitation, which outlives the solve.)
    struct Clouds {
        const climate::YearlyField<double>* cover = nullptr;
        CloudGenera::RadiativeCover kinds;
    };
    auto clouds_of = [&](const climate::SurfaceClimate& solved) {
        return Clouds{&solved.precipitation().cloud_cover(),
                      CloudGenera(cloud_params, solved).radiative_cover(solved)};
    };
    // The winds of a solution, when they fit this climate's mesh and year.
    auto winds_of = [&](const climate::SurfaceClimate& solved) -> const climate::YearlyField<Vec3>* {
        if (!solved || solved.map().samples_per_year() != climate.steps_per_year ||
            solved.map().mesh_depth() != std::min(climate.grid_depth, planet.grid().depth())) {
            return nullptr;
        }
        return &solved.precipitation().wind();
    };
    auto solve = [&](const climate::SurfaceClimate& from, const Clouds& clouds) {
        auto map = std::make_shared<const climate::ClimateMap>(
            planet, star, climate,
            climate::ClimateInputs{.warm_start = from.shared_map().get(),
                          .land_ice_m = land_ice_m,
                          .cloud_cover = clouds.cover,
                          .cloud_shade = clouds.cover ? &clouds.kinds.shade : nullptr,
                          .cloud_greenhouse = clouds.cover ? &clouds.kinds.greenhouse : nullptr,
                          .wind = winds_of(from)});
        auto rain =
            std::make_shared<const climate::Precipitation>(*map, star, precipitation, from.shared_precipitation().get());
        return climate::SurfaceClimate(std::move(map), std::move(rain));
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
    climate::SurfaceClimate out = solve(warm_start, clouds);
    for (int pass = 0; pass < passes; ++pass) out = solve(out, clouds_of(out));
    return out;
}

}  // namespace sphorex::clouds
