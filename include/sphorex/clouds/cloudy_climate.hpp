// Sphorex clouds — a climate and its water cycle, solved together.
//
// The clouds of Precipitation shade and warm the surface whose temperatures
// (ClimateMap) make them. solve_cloudy_climate() solves both in turns, and
// gives the two together (climate::SurfaceClimate) for the models that come
// after: CloudField, Rivers, Biomes.
#pragma once

#include "sphorex/climate/climate_map.hpp"
#include "sphorex/clouds/cloud_params.hpp"
#include "sphorex/climate/precipitation.hpp"
#include "sphorex/climate/surface_climate.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/column_planet.hpp"

#include <memory>
#include <span>

namespace sphorex::clouds {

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
/// the climate (CloudGenera::radiative_cover(); only lowest_base_km,
/// water_content_g_m3, cloud_km, high_depth_km and genus_feedback matter).
[[nodiscard]] climate::SurfaceClimate solve_cloudy_climate(const terrain::ColumnPlanet& planet, const star::StarSystem& star,
                                                 const climate::ClimateParams& climate,
                                                 const climate::PrecipitationParams& precipitation,
                                                 const climate::SurfaceClimate& warm_start = {},
                                                 std::span<const double> land_ice_m = {},
                                                 const CloudParams& clouds = {});

}  // namespace sphorex::clouds
