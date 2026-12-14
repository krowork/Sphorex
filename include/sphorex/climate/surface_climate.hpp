// Sphorex climate — a climate and the precipitation solved on it, together.
//
// The models that follow the climate (the clouds, the rivers, the biomes and
// the ice sheets) take both: the temperatures and the ice of ClimateMap, and
// the winds, moisture, clouds and rain of Precipitation. SurfaceClimate
// keeps the two together and checks that they belong to each other. The
// clouds solve it with their shade and warmth (solve_cloudy_climate() in
// sphorex/clouds/cloudy_climate.hpp).
#pragma once

#include "sphorex/climate/climate_map.hpp"
#include "sphorex/climate/precipitation.hpp"

#include <memory>

namespace sphorex::climate {

/// A climate and the precipitation solved on it: both, or neither (by
/// default). Copies share the models, and are equal when they do.
class SurfaceClimate {
public:
    SurfaceClimate() = default;
    /// Throws std::invalid_argument if either is null, or if they differ in
    /// mesh, samples per year or length of the year.
    SurfaceClimate(std::shared_ptr<const ClimateMap> map, std::shared_ptr<const Precipitation> precipitation);

    /// Whether it holds the models: the references below need them.
    [[nodiscard]] explicit operator bool() const noexcept { return map_ != nullptr; }

    /// The temperatures and the ice, on the planet's surface.
    [[nodiscard]] const ClimateMap& map() const noexcept { return *map_; }
    /// The winds, the moisture, the clouds and the rain.
    [[nodiscard]] const Precipitation& precipitation() const noexcept { return *precipitation_; }
    /// The same, to share (null without models).
    [[nodiscard]] const std::shared_ptr<const ClimateMap>& shared_map() const noexcept { return map_; }
    [[nodiscard]] const std::shared_ptr<const Precipitation>& shared_precipitation() const noexcept {
        return precipitation_;
    }

    friend bool operator==(const SurfaceClimate&, const SurfaceClimate&) = default;

private:
    std::shared_ptr<const ClimateMap> map_;
    std::shared_ptr<const Precipitation> precipitation_;
};

}  // namespace sphorex::climate
