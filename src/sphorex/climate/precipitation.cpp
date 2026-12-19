// Precipitation: its construction, its totals and what it gives at a time. The
// winds are in precipitation_wind.cpp, the water cycle in
// precipitation_water.cpp.
#include "sphorex/climate/precipitation.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace sphorex::climate {

void check(const SnowParams& p) {
    constexpr detail::Require require_snow{"snow"};
    require_snow(std::isfinite(p.snow_temperature_c), "snow_temperature_c must be finite");
    require_snow(p.melt_mm_per_degree_day >= 0.0, "melt_mm_per_degree_day must not be negative");
}

namespace {

using detail::kSecondsPerDay;

constexpr detail::Require require{"precipitation"};

void check_params(const PrecipitationParams& p) {
    require(p.hadley_edge_deg >= 5.0 && p.hadley_edge_deg <= 80.0, "hadley_edge_deg must be in [5, 80]");
    require(p.belt_shift >= 0.0 && p.belt_shift <= 1.0, "belt_shift must be in [0, 1]");
    require(p.wind_speed_ms >= 0.0, "wind_speed_ms must not be negative");
    require(p.polar_high >= 0.0 && p.polar_high <= 1.0, "polar_high must be in [0, 1]");
    require(p.thermal_pressure_per_k >= 0.0, "thermal_pressure_per_k must not be negative");
    require(p.max_deflection_deg >= 0.0 && p.max_deflection_deg <= 90.0, "max_deflection_deg must be in [0, 90]");
    require(p.vapor_at_0c_mm > 0.0, "vapor_at_0c_mm must be positive");
    require(p.vapor_per_k >= 0.0, "vapor_per_k must not be negative");
    require(p.evaporation_days > 0.0, "evaporation_days must be positive");
    require(p.soil_capacity_mm > 0.0, "soil_capacity_mm must be positive");
    require(p.condensation_humidity > 0.0 && p.condensation_humidity <= 1.0, "condensation_humidity must be in (0, 1]");
    require(p.boundary_layer_km >= 0.0, "boundary_layer_km must not be negative");
    require(p.cloud_wind_scale >= 0.0, "cloud_wind_scale must not be negative");
    require(p.thermal_wind >= 0.0, "thermal_wind must not be negative");
    require(p.storm_ascent_mm_s >= 0.0, "storm_ascent_mm_s must not be negative");
    require(p.cloud_dissipation_hours > 0.0, "cloud_dissipation_hours must be positive");
    require(p.autoconversion_mm >= 0.0, "autoconversion_mm must not be negative");
    require(p.precipitation_hours > 0.0, "precipitation_hours must be positive");
    require(p.cloud_cover_mm > 0.0, "cloud_cover_mm must be positive");
    // Where mixing outdoes the winds by much the sweeps of the transport diverge.
    require(p.mixing_m2_per_s >= 0.0 && p.mixing_m2_per_s <= 1e7, "mixing_m2_per_s must be in [0, 1e7]");
    check(p.snow);
    require(p.spinup_years >= 1, "spinup_years must be at least 1");
    require(p.feedback_passes >= 0, "feedback_passes must not be negative");
}

}  // namespace

Precipitation::Precipitation(const ClimateMap& m, const star::StarSystem& star, const PrecipitationParams& params,
                             const Precipitation* warm_start)
    : params_(params), cells_(m.cell_count()), samples_(m.samples_per_year()), year_days_(m.year_days()) {
    check_params(params_);
    require(m.mesh().size() == cells_, "the climate mesh does not match its cells");
    const SurfaceMesh mesh = m.mesh().scaled(m.planet_radius_km() * 1000.0);
    const EdgeWind edge_wind = circulate(m, star, mesh);
    const int substeps = fit_substeps(mesh, edge_wind);
    water_cycle(m, mesh, edge_wind, substeps, warm_start);
    annual_totals(m);
    surface_humidities(m);
}

void Precipitation::surface_humidities(const ClimateMap& m) {
    // The wet share of the surface (open sea, and land as wet as its soil)
    // moistens the air near it towards kSurfaceHumidity; air that is
    // damper still keeps its own.
    surface_humidity_ = {samples_, cells_, year_days_, SampleKind::State};
    detail::in_parallel(cells_, [&](const detail::Part& part) {
        for (int k = 0; k < samples_; ++k) {
            for (MeshCellIndex i{part.first()}; i < part.last(); ++i) {
                const double f = m.land_fraction(i);
                const double open_sea = (1.0 - f) * (1.0 - m.sea_ice_cover(m.sea_ice().sample(k, i)));
                const double wet = std::clamp(open_sea + f * soil_.sample(k, i), 0.0, 1.0);
                const double column = humidity_.sample(k, i);
                surface_humidity_.sample(k, i) = std::max(column, column + (kSurfaceHumidity - column) * wet);
            }
        }
    });
}

void Precipitation::annual_totals(const ClimateMap& m) {
    // Rates (mm per day) and annual totals; then a year of the planet → per
    // year.
    const std::size_t n = cells_;
    const int steps = samples_;
    const double sample_s = year_days_ / steps * kSecondsPerDay;
    annual_precip_.assign(n, 0.0);
    std::vector<double> annual_evap(n, 0.0);
    annual_snow_.assign(n, 0.0);
    annual_cover_.assign(n, 0.0);
    double land_area = 0.0;
    detail::in_parallel(n, [&](const detail::Part& part) {
        for (int k = 0; k < steps; ++k) {
            for (MeshCellIndex i{part.first()}; i < part.last(); ++i) {
                const double rain_mm = precip_.sample(k, i);
                annual_cover_[i] += cover_.sample(k, i) / steps;
                annual_precip_[i] += rain_mm / 1000.0;
                annual_evap[i] += evap_.sample(k, i) / 1000.0;
                const double f = m.land_fraction(i);
                const double t_air = f * m.land_surface_sample(k, i) + (1.0 - f) * m.sea().sample(k, i);
                if (params_.snow.snows(t_air)) {
                    annual_snow_[i] += rain_mm / 1000.0;
                }
                precip_.sample(k, i) = rain_mm / sample_s * kSecondsPerDay;
                evap_.sample(k, i) = evap_.sample(k, i) / sample_s * kSecondsPerDay;
            }
        }
    });
    for (MeshCellIndex i{0}; i < n; ++i) {
        const double a = m.cell_area(i);
        const double f = m.land_fraction(i);
        global_precip_ += a * annual_precip_[i];
        global_evap_ += a * annual_evap[i];
        global_cover_ += a * annual_cover_[i];
        land_precip_ += a * f * annual_precip_[i];
        sea_precip_ += a * (1.0 - f) * annual_precip_[i];
        land_area += a * f;
    }
    land_precip_ = land_area > 0.0 ? land_precip_ / land_area : 0.0;
    sea_precip_ = land_area < 1.0 ? sea_precip_ / (1.0 - land_area) : 0.0;
}

double Precipitation::saturation_mm(double temperature_c) const {
    return params_.vapor_at_0c_mm * std::exp(params_.vapor_per_k * std::clamp(temperature_c, -80.0, 60.0));
}

double Precipitation::cover_scale(double saturation) const {
    return params_.cloud_cover_mm * std::sqrt(saturation / saturation_mm(15.0));
}

double Precipitation::cloud_cover_of(double cloud_water_mm, double temperature_c) const {
    return 1.0 - std::exp(-std::max(0.0, cloud_water_mm) / cover_scale(saturation_mm(temperature_c)));
}

detail::Moment Precipitation::state_moment(double t_days) const {
    return detail::Moment::between_states(t_days, year_days_, samples_);
}

int Precipitation::sample_at(double t_days) const { return state_moment(t_days).k0; }

std::vector<Vec3> Precipitation::wind_aloft_field(double t_days, const std::vector<double>& height_km) const {
    require(height_km.size() == cells_, "one height per cell is required");
    const detail::Moment now = state_moment(t_days);
    std::vector<Vec3> out(cells_);
    for (std::size_t i = 0; i < cells_; ++i) {
        out[i] = now([&](int k) { return wind_aloft_sample(k, i, height_km[i]); });
    }
    return out;
}

}  // namespace sphorex::climate
