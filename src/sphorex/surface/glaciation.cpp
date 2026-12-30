#include "sphorex/surface/glaciation.hpp"
#include "sphorex/clouds/cloudy_climate.hpp"
#include "detail.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace sphorex::surface {

namespace {

using detail::kIceToWater;
constexpr detail::Require require{"Glaciation"};

}  // namespace

Glaciation::Glaciation(std::shared_ptr<const terrain::ColumnPlanet> planet, const star::StarSystem& star,
                       const climate::ClimateParams& climate, const GlacialParams& params,
                       const climate::PrecipitationParams& precipitation, const clouds::CloudParams& clouds)
    : planet_(std::move(planet)), present_(star.params()), star_(std::make_shared<const star::StarSystem>(star.params())),
      climate_params_(climate),
      params_(params), precipitation_params_(precipitation), cloud_params_(clouds) {
    require(planet_ != nullptr, "no planet");
    require(params.step_years > 0.0, "step_years must be positive");
    require(params.snowfall_m_per_year >= 0.0, "snowfall_m_per_year must not be negative");
    require(params.snowfall_per_k >= 0.0, "snowfall_per_k must not be negative");
    // Checked here too: with the snowfall formula no Precipitation is solved.
    climate::check(precipitation.snow);
    require(params.max_ice_m > 0.0, "max_ice_m must be positive");
    require(params.ice_flow_per_kyr >= 0.0 && params.ice_flow_per_kyr <= 1.0, "ice_flow_per_kyr must be in [0, 1]");
    require(params.cycles.obliquity_kyr > 0.0 && params.cycles.eccentricity_kyr > 0.0,
            "the obliquity and eccentricity periods must be positive");
    solve_climate();
    record();
    complete();
}

void Glaciation::solve_climate() {
    const star::StarSystem& star = *star_;
    if (params_.snowfall_from_precipitation) {
        // Climate and clouds together, from the previous step's (whose clouds
        // shade and warm this one's climate).
        climate_ = clouds::solve_cloudy_climate(*planet_, star, climate_params_, precipitation_params_, climate_, ice_,
                                                cloud_params_);
        map_ = climate_.shared_map();
    } else {
        map_ = std::make_shared<const climate::ClimateMap>(
            *planet_, star, climate_params_, climate::ClimateInputs{.warm_start = map_.get(), .land_ice_m = ice_});
        climate_ = {};  // complete() solves its precipitation when it is asked for
    }
    const climate::ClimateMap& m = *map_;
    const std::size_t n = m.cell_count();
    if (ice_.empty()) ice_.assign(n, 0.0);

    // Mass balance of each cell's land over the climate's year.
    balance_.assign(n, 0.0);
    const int steps = m.samples_per_year();
    const double days = m.year_days() / steps;
    const double years_per_sample = 1.0 / steps;
    const climate::SnowParams& snow = precipitation_params_.snow;
    for (MeshCellIndex i{0}; i < n; ++i) {
        if (m.land_fraction(i) == 0.0) continue;
        double b = 0.0;
        for (int k = 0; k < steps; ++k) {
            const double t = m.land_surface_sample(k, i);
            if (snow.snows(t)) {
                b += params_.snowfall_from_precipitation
                         ? climate_.precipitation().precipitation().sample(k, i) * days / 1000.0 / kIceToWater
                         : params_.snowfall_m_per_year * std::exp(params_.snowfall_per_k * t) * years_per_sample;
            } else {
                b -= snow.melt_mm(t, days) / 1000.0 / kIceToWater;  // of ice
            }
        }
        balance_[i] = b;  // per year of the planet
    }

    // Totals.
    double volume = 0.0;
    double area = 0.0;
    for (MeshCellIndex i{0}; i < n; ++i) {
        const double land = m.cell_area(i) * m.land_fraction(i);
        volume += land * ice_[i];
        area += land * climate::ClimateMap::ice_sheet_cover(ice_[i]);
    }
    volume_m_ = volume;
    sheet_area_ = area;
    const double sea = 1.0 - m.land_area();
    sea_level_m_ = sea > 0.0 ? -kIceToWater * volume / sea : 0.0;
}

void Glaciation::record() {
    const climate::ClimateMap& m = *map_;
    double sea_ice = 0.0;
    const int samples = 8;
    for (int s = 0; s < samples; ++s) sea_ice += m.sea_ice_area(m.year_days() * s / samples) / samples;
    history_.push_back({years_, star_->params().obliquity_deg, star_->params().eccentricity, star_->params().axis_azimuth_deg,
                        m.global_annual_mean_temperature(), sheet_area_, sea_ice, sea_level_m_});
}

void Glaciation::complete() {
    if (climate_) return;
    climate_ = {map_, std::make_shared<const climate::Precipitation>(*map_, *star_, precipitation_params_)};
}

void Glaciation::step() {
    step_once();
    complete();
}

void Glaciation::step_once() {
    const climate::ClimateMap& m = *map_;
    const std::size_t n = ice_.size();
    for (MeshCellIndex i{0}; i < n; ++i) {
        ice_[i] = std::clamp(ice_[i] + balance_[i] * params_.step_years, 0.0, params_.max_ice_m);
    }
    // Ice flow, in sub-steps that move at most an eighth of any surface step
    // across one edge (four edges: the cells never overshoot each other).
    const double flow = 1.0 - std::pow(1.0 - params_.ice_flow_per_kyr, params_.step_years / 1000.0);
    const int substeps = std::max(1, static_cast<int>(std::ceil(flow * 8.0)));
    const double rate = flow / substeps;
    std::vector<double> volume(n);  // m of ice × share of the sphere
    for (int s = 0; s < substeps && rate > 0.0; ++s) {
        std::fill(volume.begin(), volume.end(), 0.0);
        for (MeshCellIndex i{0}; i < n; ++i) {
            if (ice_[i] <= 0.0) continue;
            const double land_i = m.cell_area(i) * m.land_fraction(i);
            const double surface_i = 1000.0 * m.land_height_km(i) + ice_[i];
            double out = 0.0;
            for (const MeshCellIndex j : m.cell_neighbors(i)) {
                const double land_j = m.cell_area(j) * m.land_fraction(j);
                // Onto the sea the surface is the sea level; there it calves.
                const double surface_j = land_j > 0.0 ? 1000.0 * m.land_height_km(j) + ice_[j] : 0.0;
                if (surface_i <= surface_j) continue;
                const double moved = rate * (surface_i - surface_j) *
                                     (land_j > 0.0 ? std::min(land_i, land_j) : land_i) / 2.0;
                out += moved;
                if (land_j > 0.0) volume[j] += moved;
            }
            // Never more than the ice the cell holds.
            const double scale = std::min(1.0, ice_[i] * land_i / out);
            volume[i] -= out * scale;
            if (scale < 1.0) {
                for (const MeshCellIndex j : m.cell_neighbors(i)) {
                    const double land_j = m.cell_area(j) * m.land_fraction(j);
                    if (land_j == 0.0) continue;
                    const double surface_j = 1000.0 * m.land_height_km(j) + ice_[j];
                    if (surface_i <= surface_j) continue;
                    volume[j] -= (1.0 - scale) * rate * (surface_i - surface_j) * std::min(land_i, land_j) / 2.0;
                }
            }
        }
        for (MeshCellIndex i{0}; i < n; ++i) {
            const double land_i = m.cell_area(i) * m.land_fraction(i);
            if (land_i > 0.0) ice_[i] = std::clamp(ice_[i] + volume[i] / land_i, 0.0, params_.max_ice_m);
        }
    }
    years_ += params_.step_years;
    star_ = std::make_shared<const star::StarSystem>(star::orbital_state(present_, params_.cycles, years_));
    solve_climate();
    record();
}

void Glaciation::advance(double years, ProgressSpan progress) {
    const double start = years_;
    const double target = years_ + years;
    try {
        while (years_ < target - 1e-9 * params_.step_years) {
            progress.check();
            step_once();
            progress.report((years_ - start) / std::max(years, params_.step_years));
        }
    } catch (...) {
        complete();  // as it stands after its last step
        throw;
    }
    complete();
}

}  // namespace sphorex::surface
