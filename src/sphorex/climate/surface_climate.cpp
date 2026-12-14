#include "sphorex/climate/surface_climate.hpp"
#include "detail.hpp"

#include <utility>

namespace sphorex::climate {

namespace {

constexpr detail::Require require{"surface climate"};

}  // namespace

SurfaceClimate::SurfaceClimate(std::shared_ptr<const ClimateMap> map, std::shared_ptr<const Precipitation> precipitation)
    : map_(std::move(map)), precipitation_(std::move(precipitation)) {
    require(map_ != nullptr && precipitation_ != nullptr, "a climate and its precipitation are required");
    require(map_->cell_count() == precipitation_->cell_count() &&
                map_->samples_per_year() == precipitation_->samples_per_year() &&
                map_->year_days() == precipitation_->year_days(),
            "the precipitation was not solved on this climate");
}

}  // namespace sphorex::climate
