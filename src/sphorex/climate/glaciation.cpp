#include "sphorex/climate/glaciation.hpp"
#include "detail.hpp"

#include "sphorex/types.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace sphorex::climate {

namespace {

using detail::kIceToWater;
constexpr detail::Require require{"Glaciation"};

}  // namespace

StarSystemParams orbital_state(const StarSystemParams& resolved, const OrbitalCycleParams& cycles, double years) {
    StarSystemParams p = resolved;
    p.random = false;
    const double kyr = years / 1000.0;
    if (cycles.precession_kyr != 0.0) {
        p.axis_azimuth_deg = std::fmod(resolved.axis_azimuth_deg + 360.0 * kyr / cycles.precession_kyr, 360.0);
    }
    if (cycles.obliquity_kyr > 0.0) {
        p.obliquity_deg = resolved.obliquity_deg +
                          cycles.obliquity_amplitude_deg * std::sin(2.0 * kPi * kyr / cycles.obliquity_kyr);
    }
    if (cycles.eccentricity_kyr > 0.0) {
        p.eccentricity = std::clamp(resolved.eccentricity + cycles.eccentricity_amplitude *
                                                                std::sin(2.0 * kPi * kyr / cycles.eccentricity_kyr),
                                    0.0, 0.9);
    }
    return p;
}

Glaciation::Glaciation(std::shared_ptr<const terrain::VoxelPlanet> planet, const StarSystem& star,
                       const ClimateParams& climate, const GlacialParams& params,
                       const PrecipitationParams& precipitation)
    : planet_(std::move(planet)), present_(star.params()), star_(star.params()), climate_params_(climate),
      params_(params), precipitation_params_(precipitation) {
    require(planet_ != nullptr, "no planet");
    require(params.step_years > 0.0, "step_years must be positive");
    require(params.snowfall_m_per_year >= 0.0, "snowfall_m_per_year must not be negative");
    require(params.snowfall_per_k >= 0.0, "snowfall_per_k must not be negative");
    // Checked here too: with the snowfall formula no Precipitation is solved.
    require(std::isfinite(precipitation.snow_temperature_c), "snow_temperature_c must be finite");
    require(precipitation.melt_mm_per_degree_day >= 0.0, "melt_mm_per_degree_day must not be negative");
    require(params.max_ice_m > 0.0, "max_ice_m must be positive");
    require(params.ice_flow_per_kyr >= 0.0 && params.ice_flow_per_kyr <= 1.0, "ice_flow_per_kyr must be in [0, 1]");
    require(params.cycles.obliquity_kyr > 0.0 && params.cycles.eccentricity_kyr > 0.0,
            "the obliquity and eccentricity periods must be positive");
    solve_climate();
    record();
}

void Glaciation::solve_climate() {
    const StarSystem star(star_);
    if (params_.snowfall_from_precipitation) {
        // Climate and clouds together, from the previous step's (whose clouds
        // shade and warm this one's climate).
        const CloudyClimate previous{climate_, precipitation_};
        const CloudyClimate now = solve_cloudy_climate(*planet_, star, climate_params_, precipitation_params_,
                                                       climate_ ? &previous : nullptr, ice_);
        climate_ = now.climate;
        precipitation_ = now.precipitation;
    } else {
        const ClimateMap* previous = climate_.get();
        climate_ = std::make_shared<const ClimateMap>(*planet_, star, climate_params_, previous, ice_);
    }
    const ClimateMap& m = *climate_;
    const std::size_t n = m.cell_count();
    if (ice_.empty()) ice_.assign(n, 0.0);

    // Mass balance of each cell's land over the climate's year.
    balance_.assign(n, 0.0);
    const int steps = m.samples_per_year();
    const double days = m.year_days() / steps;
    const double years_per_sample = 1.0 / steps;
    const double t_snow = precipitation_params_.snow_temperature_c;
    const double melt_m = precipitation_params_.melt_mm_per_degree_day / 1000.0 / kIceToWater;  // of ice
    for (std::size_t i = 0; i < n; ++i) {
        if (m.land_fraction(i) == 0.0) continue;
        double b = 0.0;
        for (int k = 0; k < steps; ++k) {
            const double t = m.land_surface_sample(k, i);
            if (t < t_snow) {
                b += precipitation_ ? precipitation_->precipitation_sample(k, i) * days / 1000.0 / kIceToWater
                                    : params_.snowfall_m_per_year * std::exp(params_.snowfall_per_k * t) * years_per_sample;
            } else {
                b -= melt_m * (t - t_snow) * days;
            }
        }
        balance_[i] = b;  // per year of the planet
    }

    // Totals.
    double volume = 0.0;
    double area = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double land = m.cell_area(i) * m.land_fraction(i);
        volume += land * ice_[i];
        area += land * ClimateMap::ice_sheet_cover(ice_[i]);
    }
    volume_m_ = volume;
    sheet_area_ = area;
    const double sea = 1.0 - m.land_area();
    sea_level_m_ = sea > 0.0 ? -kIceToWater * volume / sea : 0.0;
}

void Glaciation::record() {
    const ClimateMap& m = *climate_;
    double sea_ice = 0.0;
    const int samples = 8;
    for (int s = 0; s < samples; ++s) sea_ice += m.sea_ice_area(m.year_days() * s / samples) / samples;
    history_.push_back({years_, star_.obliquity_deg, star_.eccentricity, star_.axis_azimuth_deg,
                        m.global_annual_mean_temperature(), sheet_area_, sea_ice, sea_level_m_});
}

void Glaciation::step() {
    const ClimateMap& m = *climate_;
    const std::size_t n = ice_.size();
    for (std::size_t i = 0; i < n; ++i) {
        ice_[i] = std::clamp(ice_[i] + balance_[i] * params_.step_years, 0.0, params_.max_ice_m);
    }
    // Ice flow, in sub-steps that move at most a sixth of any surface step
    // across one edge (three edges: the cells never overshoot each other).
    const double flow = 1.0 - std::pow(1.0 - params_.ice_flow_per_kyr, params_.step_years / 1000.0);
    const int substeps = std::max(1, static_cast<int>(std::ceil(flow * 6.0)));
    const double rate = flow / substeps;
    std::vector<double> volume(n);  // m of ice × share of the sphere
    for (int s = 0; s < substeps && rate > 0.0; ++s) {
        std::fill(volume.begin(), volume.end(), 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            if (ice_[i] <= 0.0) continue;
            const double land_i = m.cell_area(i) * m.land_fraction(i);
            const double surface_i = 1000.0 * m.land_height_km(i) + ice_[i];
            double out = 0.0;
            for (const std::uint32_t j : m.cell_neighbors(i)) {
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
                for (const std::uint32_t j : m.cell_neighbors(i)) {
                    const double land_j = m.cell_area(j) * m.land_fraction(j);
                    if (land_j == 0.0) continue;
                    const double surface_j = 1000.0 * m.land_height_km(j) + ice_[j];
                    if (surface_i <= surface_j) continue;
                    volume[j] -= (1.0 - scale) * rate * (surface_i - surface_j) * std::min(land_i, land_j) / 2.0;
                }
            }
        }
        for (std::size_t i = 0; i < n; ++i) {
            const double land_i = m.cell_area(i) * m.land_fraction(i);
            if (land_i > 0.0) ice_[i] = std::clamp(ice_[i] + volume[i] / land_i, 0.0, params_.max_ice_m);
        }
    }
    years_ += params_.step_years;
    star_ = orbital_state(present_, params_.cycles, years_);
    solve_climate();
    record();
}

void Glaciation::advance(double years) {
    const double target = years_ + years;
    while (years_ < target - 1e-9 * params_.step_years) step();
}

}  // namespace sphorex::climate
