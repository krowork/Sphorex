// Sphorex climate — winds, moisture, clouds and precipitation on the climate mesh.
//
// The energy balance climate (ClimateMap) has temperatures but no winds.
// Precipitation diagnoses a circulation from those temperatures, carries
// water vapour along it, condenses it into clouds that drift with the wind
// and rains them out, through the year, on the same mesh (clouds.hpp draws
// the clouds themselves from this):
//
//  * Pressure belts. At every snapshot the thermal equator is the latitude
//    where the zonal mean temperature peaks; it moves with the seasons. The
//    intertropical low sits on it, the subtropical highs hadley_edge_deg
//    poleward of it, the subpolar lows at about 60° and the polar highs at
//    the poles: p = −cos(6·x), with x the latitude stretched so that those
//    belts fall at 0°, ±30°, ±60° and ±90°. The Hadley cells widen on slowly
//    turning planets (× √(day / Earth's day), within 15° … 60°). On top,
//    land warmer than its latitude's mean has lower pressure and colder land
//    higher (thermal_pressure_per_k): summer monsoon lows, winter highs.
//  * Wind. Air flows down the pressure gradient, turned by the planet's spin
//    (to the right in the northern hemisphere) by up to max_deflection_deg
//    away from the equator: trade winds, westerlies and polar easterlies.
//    The belts' winds peak near wind_speed_ms.
//  * Wind aloft. Where the temperature falls towards the pole, the wind
//    turns westerly with height (the thermal wind): the shear is
//    g / (f·T) · dT/dy, from the zonal mean temperatures, times
//    thermal_wind. It gives the mid-latitudes their jets, strongest in
//    winter, and fades towards the equator, where the spin has no hold.
//  * Vapour. Each cell holds a column of water vapour W (mm of water). Air
//    can hold W*(T) = vapor_at_0c_mm · exp(vapor_per_k · T) (Clausius–
//    Clapeyron). Open sea evaporates towards its own W* in evaporation_days;
//    sea ice stops it. Land evaporates the same way, times the wetness of a
//    soil bucket (soil_capacity_mm) that rain fills and evaporation empties:
//    dry land stays dry.
//  * Transport. The wind carries W across the cells' edges (upwind), and
//    eddies mix it (mixing_m2_per_s).
//  * Clouds. Vapour above condensation_humidity · W*(T) condenses into
//    cloud water C (mm) in condensation_hours. Rising air condenses too,
//    W · w / H, where w is the ascent forced by converging
//    winds (over boundary_layer_km) and by the wind blowing up a slope.
//    The clouds ride the wind aloft (cloud_wind_scale times the surface
//    wind, plus the shear up to cloud_level_km), so they drift away from where they formed: off the sea onto the
//    coasts, up the windward slopes. In drier air they evaporate back into
//    vapour (cloud_dissipation_hours), and sinking air dissolves them, at the
//    rate it brings down drier air from above (|w| / H).
//    H is the scale height of the saturated vapour: the air cools by the
//    climate's lapse rate Γ, so H = 1 / (vapor_per_k · Γ), about 2.2 km.
//    The cloud water hides 1 − exp(−C / s(T)) of the sky, with
//    s(T) = cloud_cover_mm · √(W*(T) / W*(15 °C)): in cold air thin clouds
//    (of ice) cover as much sky with less water, so polar skies stay cloudy.
//  * Precipitation. Cloud water above autoconversion_mm grows into drops
//    and falls out in precipitation_hours: only clouds thick enough rain.
//    Converging belts (the thermal equator, the subpolar storm tracks) and
//    windward slopes are cloudy and wet; diverging highs, the lee of
//    mountains and continental interiors far from the sea are clear and
//    dry. Below snow_temperature_c the precipitation is snow.
//
// The model runs spinup_years (one with a warm start) and then records one
// year. The latent heat of the rain does not feed back on the temperatures.
// The clouds do, through solve_cloudy_climate() (below): their shade and
// greenhouse effect enter ClimateMap's energy balance.
#pragma once

#include "sphorex/climate/climate_map.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/types.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace sphorex::detail {
class Part;  // a thread's share of a parallel loop (src/sphorex/parallel.hpp)
}

namespace sphorex::climate {

struct PrecipitationParams {
    double hadley_edge_deg = 30.0;      ///< from the thermal equator to the subtropical highs, Earth's day (5 … 80)
    double wind_speed_ms = 8.0;         ///< peak wind of the pressure belts (≥ 0)
    double thermal_pressure_per_k = 0.04;  ///< belt pressure units per kelvin of land warmer than its latitude (≥ 0)
    double max_deflection_deg = 70.0;   ///< turn of the wind from the pressure gradient by the spin (0 … 90)
    double vapor_at_0c_mm = 10.0;       ///< water vapour a column holds when saturated at 0 °C (> 0)
    double vapor_per_k = 0.07;          ///< relative rise of the saturated vapour per kelvin (≥ 0)
    double evaporation_days = 4.0;      ///< air over open sea nears saturation in this (> 0)
    double soil_capacity_mm = 150.0;    ///< water a wet soil holds for evaporation (> 0)
    double condensation_humidity = 0.8; ///< relative humidity above which vapour condenses into clouds (0 … 1]
    double condensation_hours = 6.0;    ///< the excess condenses in this (> 0)
    double boundary_layer_km = 1.5;     ///< depth of the air that converging winds lift (≥ 0)
    double cloud_wind_scale = 2.0;      ///< wind just above the surface, where low clouds drift, times the surface wind (≥ 0)
    double thermal_wind = 1.0;          ///< westerly shear aloft, times the thermal wind of the temperatures (≥ 0)
    double cloud_level_km = 3.0;        ///< height of the wind that carries the cloud water (≥ 0)
    double cloud_dissipation_hours = 12.0;  ///< clouds evaporate in dry air in this (> 0)
    double autoconversion_mm = 0.15;    ///< cloud water a cloud holds before it rains (≥ 0)
    double precipitation_hours = 3.0;   ///< cloud water above it falls in this (> 0)
    double cloud_cover_mm = 0.6;        ///< cloud water that hides 63 % of the sky at 15 °C (> 0)
    double mixing_m2_per_s = 2.0e6;     ///< eddy mixing of the vapour and the clouds (0 … 1e7)
    /// Precipitation is snow where the surface is colder than this (°C); above
    /// it snow and ice melt. One rule for the annual snowfall, the ice sheets
    /// (Glaciation) and the snowpack (Rivers).
    double snow_temperature_c = 0.0;
    double melt_mm_per_degree_day = 4.0;  ///< snow and ice melted per degree-day above it (mm of water, ≥ 0)
    int spinup_years = 1;               ///< years before the recorded one (≥ 1; a warm start runs 1)
    /// Times solve_cloudy_climate() solves the climate again under the clouds
    /// of the previous one (≥ 0; 0 = the clouds do not change the climate).
    int feedback_passes = 1;

    friend bool operator==(const PrecipitationParams&, const PrecipitationParams&) = default;
};

namespace detail {
using sphorex::detail::Part;
struct Moment;  // a time between two samples (src/sphorex/climate/detail.hpp)
}

class Precipitation {
public:
    /// Runs the moisture cycle over the climate's year. `warm_start`: a
    /// previous result on the same mesh to start from (fewer spin-up years).
    /// Throws std::invalid_argument for parameters out of range.
    Precipitation(const ClimateMap& climate, const star::StarSystem& star, const PrecipitationParams& params,
                  const Precipitation* warm_start = nullptr);

    [[nodiscard]] const PrecipitationParams& params() const noexcept { return params_; }
    [[nodiscard]] std::size_t cell_count() const noexcept { return cells_; }
    [[nodiscard]] int samples_per_year() const noexcept { return samples_; }
    [[nodiscard]] double year_days() const noexcept { return year_days_; }
    /// Poleward edge of the Hadley cells used (degrees from the thermal equator).
    [[nodiscard]] double hadley_edge_deg() const noexcept { return hadley_deg_; }

    // Snapshot k (0 ≤ k < samples_per_year) of mesh cell i: the state at
    // t = k·year/samples, or the mean over the interval that starts there.
    /// The snapshot at or just before time t (days, periodic).
    [[nodiscard]] int sample_at(double t_days) const;
    /// Latitude of the thermal equator (radians).
    [[nodiscard]] double thermal_equator(int k) const { return itcz_[static_cast<std::size_t>(k)]; }
    /// Wind (m/s, tangent to the sphere, in the planet frame).
    [[nodiscard]] Vec3 wind_sample(int k, std::size_t i) const { return wind_[index(k, i)]; }
    /// Ascent forced by convergence and slopes (m/s; negative = sinking).
    [[nodiscard]] double ascent_sample(int k, std::size_t i) const { return ascent_[index(k, i)]; }
    /// Water vapour of the column (mm).
    [[nodiscard]] double vapor_sample(int k, std::size_t i) const { return vapor_[index(k, i)]; }
    /// Relative humidity of the column: its vapour over what it holds when
    /// saturated at the air's temperature (0..1, can exceed 1 briefly).
    [[nodiscard]] double humidity_sample(int k, std::size_t i) const { return humidity_[index(k, i)]; }
    /// Cloud water of the column (mm), mean over the interval.
    [[nodiscard]] double cloud_water_sample(int k, std::size_t i) const { return cloud_[index(k, i)]; }
    /// Share of the sky hidden by clouds (0..1): that of the interval's mean
    /// cloud water.
    [[nodiscard]] double cloud_cover_sample(int k, std::size_t i) const { return cover_[index(k, i)]; }
    /// Increase of the wind with height (m/s per km): the thermal wind.
    [[nodiscard]] Vec3 wind_shear_sample(int k, std::size_t i) const { return east_[i] * shear_[index(k, i)]; }
    /// Wind at a height over the surface (m/s): cloud_wind_scale times the
    /// wind, plus the shear up to there.
    [[nodiscard]] Vec3 wind_aloft_sample(int k, std::size_t i, double height_km) const {
        return wind_[index(k, i)] * params_.cloud_wind_scale + wind_shear_sample(k, i) * height_km;
    }
    /// Wind that carries the cloud water (m/s): the one at cloud_level_km.
    [[nodiscard]] Vec3 cloud_wind_sample(int k, std::size_t i) const {
        return wind_aloft_sample(k, i, params_.cloud_level_km);
    }
    /// Precipitation (mm of water per day), mean over the interval.
    [[nodiscard]] double precipitation_sample(int k, std::size_t i) const { return precip_[index(k, i)]; }
    /// Evaporation (mm per day), mean over the interval.
    [[nodiscard]] double evaporation_sample(int k, std::size_t i) const { return evap_[index(k, i)]; }
    /// Wetness of the land's soil (0..1).
    [[nodiscard]] double soil_sample(int k, std::size_t i) const { return soil_[index(k, i)]; }

    /// Precipitation (mm per day) at time t (days, periodic), interpolated
    /// linearly between the middles of the intervals.
    [[nodiscard]] double precipitation(double t_days, std::size_t i) const;
    /// precipitation(t, i) of every cell (for ClimateMap::column_field).
    [[nodiscard]] std::vector<double> precipitation_field(double t_days) const;
    /// Cloud cover (0..1) at time t, interpolated as the precipitation.
    [[nodiscard]] double cloud_cover(double t_days, std::size_t i) const;
    /// cloud_cover(t, i) of every cell.
    [[nodiscard]] std::vector<double> cloud_cover_field(double t_days) const;
    /// Cloud cover of every snapshot and cell, k-major: the cloud_cover of
    /// ClimateMap's constructor.
    [[nodiscard]] const std::vector<double>& cloud_cover_samples() const noexcept { return cover_; }
    /// Wind aloft (m/s) of every cell at time t, interpolated between the
    /// snapshots: wind_aloft_sample() at a height per cell.
    [[nodiscard]] std::vector<Vec3> wind_aloft_field(double t_days, const std::vector<double>& height_km) const;
    /// Cloud wind (m/s) of every cell at time t, interpolated likewise.
    [[nodiscard]] std::vector<Vec3> cloud_wind_field(double t_days) const;
    /// Cloud water (mm, cell mean) of every cell at time t, interpolated as
    /// the precipitation.
    [[nodiscard]] std::vector<double> cloud_water_field(double t_days) const;
    /// Relative humidity of every cell at time t, interpolated between the
    /// snapshots (as the wind).
    [[nodiscard]] std::vector<double> humidity_field(double t_days) const;
    /// Annual mean cloud cover (0..1) per cell.
    [[nodiscard]] double annual_cloud_cover(std::size_t i) const { return annual_cover_[i]; }
    [[nodiscard]] const std::vector<double>& annual_cloud_cover() const noexcept { return annual_cover_; }
    /// Annual totals (m of water per year).
    [[nodiscard]] double annual_precipitation_m(std::size_t i) const { return annual_precip_[i]; }
    [[nodiscard]] double annual_evaporation_m(std::size_t i) const { return annual_evap_[i]; }
    /// Part of the annual precipitation that falls as snow (m of water per
    /// year), at the cell's mean air temperature.
    [[nodiscard]] double annual_snowfall_m(std::size_t i) const { return annual_snow_[i]; }
    /// Annual precipitation per cell (m of water per year), for ClimateMap::column_field.
    [[nodiscard]] const std::vector<double>& annual_precipitation_m() const noexcept { return annual_precip_; }

    // Global, area-weighted annual means (m of water per year).
    [[nodiscard]] double global_precipitation_m() const noexcept { return global_precip_; }
    [[nodiscard]] double global_evaporation_m() const noexcept { return global_evap_; }
    /// Over land and over sea.
    [[nodiscard]] double land_precipitation_m() const noexcept { return land_precip_; }
    [[nodiscard]] double sea_precipitation_m() const noexcept { return sea_precip_; }
    /// Global, area-weighted annual mean cloud cover (0..1).
    [[nodiscard]] double global_cloud_cover() const noexcept { return global_cover_; }

    /// Saturated water vapour (mm) at temperature T (°C).
    [[nodiscard]] double saturation_mm(double temperature_c) const;
    /// Share of the sky (0..1) hidden by `cloud_water_mm` of cloud water in
    /// air at `temperature_c`.
    [[nodiscard]] double cloud_cover_of(double cloud_water_mm, double temperature_c = 15.0) const;

private:
    [[nodiscard]] std::size_t index(int k, std::size_t i) const {
        return static_cast<std::size_t>(k) * cells_ + i;
    }
    /// The snapshots around time t, for the samples that are states and for
    /// those that are means over their interval.
    [[nodiscard]] detail::Moment state_moment(double t_days) const;
    [[nodiscard]] detail::Moment interval_moment(double t_days) const;

    // Construction steps, in order (see precipitation_wind.cpp and
    // precipitation_water.cpp).
    struct Timescales;
    struct Water;
    struct Interval;
    struct Transport;
    /// The wind across each edge, snapshots × edges.
    struct EdgeWind {
        std::vector<float> vapor;  ///< at the surface
        std::vector<float> cloud;  ///< at cloud_level_km
    };
    /// Pressure, wind, shear and ascent of every snapshot.
    EdgeWind circulate(const ClimateMap& m, const star::StarSystem& star, const SurfaceMesh& mesh);
    [[nodiscard]] Timescales timescales() const;
    /// Sub-steps per snapshot interval (see kStepPerTimescale, kMaxCourant).
    [[nodiscard]] int fit_substeps(const SurfaceMesh& mesh, const EdgeWind& edge_wind) const;
    /// Spin-up and the recorded year of the water cycle.
    void water_cycle(const ClimateMap& m, const SurfaceMesh& mesh, const EdgeWind& edge_wind, int substeps,
                     const Precipitation* warm_start);
    /// The water it starts with: that at the end of `start`, or, without one,
    /// air at condensation_humidity over soil half wet.
    [[nodiscard]] Water initial_water(const ClimateMap& m, const Precipitation* start) const;
    [[nodiscard]] Transport transport_over(const ClimateMap& m, const SurfaceMesh& mesh) const;
    /// An interval with room for its conditions, still to be set.
    [[nodiscard]] Interval make_interval(int substeps) const;
    // The start of interval k, on this thread's part of the cells:
    /// the air, the sea and the land under which the water is exchanged,
    void set_conditions(const ClimateMap& m, int k, Interval& now, const detail::Part& part) const;
    /// what the winds carry from cell to cell,
    void set_transport(const EdgeWind& edge_wind, const Transport& transport, int k, Interval& now,
                       const detail::Part& part) const;
    /// and the state kept as snapshot k (after set_conditions()).
    void record_state(int k, const Water& water, int current, const Interval& now, const detail::Part& part);
    /// One sub-step of interval k (recorded or not) on this thread's part of
    /// the cells: reads water pair `current`, writes the other.
    void substep(const Transport& transport, const Interval& now, int k, bool recording, Water& water, int current,
                 const detail::Part& part);
    /// The end of recorded interval k: the cover of its mean cloud water.
    void record_cover(int k, const Interval& now, const detail::Part& part);
    /// Cloud water (mm) that hides 1 − 1/e of the sky in air that holds
    /// `saturation` of vapour (mm) when saturated.
    [[nodiscard]] double cover_scale(double saturation) const;
    /// Rates per day and the annual and global totals.
    void annual_totals(const ClimateMap& m);

    PrecipitationParams params_;
    std::size_t cells_ = 0;
    int samples_ = 0;
    double year_days_ = 0.0;
    double hadley_deg_ = 0.0;
    std::vector<double> itcz_;
    std::vector<double> ascent_, vapor_, humidity_, cloud_, cover_, precip_, evap_, soil_;
    std::vector<Vec3> wind_;
    std::vector<double> shear_;  ///< towards the east (m/s per km)
    std::vector<Vec3> east_;     ///< per cell
    std::vector<double> annual_precip_, annual_evap_, annual_snow_, annual_cover_;
    std::vector<float> end_vapor_, end_cloud_, end_soil_;  ///< state at the end of the year (warm start)
    double global_precip_ = 0.0, global_evap_ = 0.0, land_precip_ = 0.0, sea_precip_ = 0.0, global_cover_ = 0.0;
};

/// A climate and the water cycle of it, solved together.
struct CloudyClimate {
    std::shared_ptr<const ClimateMap> climate;
    std::shared_ptr<const Precipitation> precipitation;
};

/// Solves the climate with its clouds: the climate (under the clouds of
/// `warm_start`'s precipitation, when it has one on the same mesh and year,
/// otherwise under the reference cover), its precipitation, and then
/// precipitation.feedback_passes times the climate again under the clouds
/// just found (one pass fewer when it started from the warm start's clouds)
/// and its precipitation. Every solve starts from the previous one. The
/// precipitation returned is that of the climate returned; the climate's
/// clouds are those of the pass before (they differ little). With
/// feedback_passes = 0 the clouds never enter the climate.
[[nodiscard]] CloudyClimate solve_cloudy_climate(const terrain::VoxelPlanet& planet, const star::StarSystem& star,
                                                 const ClimateParams& climate,
                                                 const PrecipitationParams& precipitation,
                                                 const CloudyClimate* warm_start = nullptr,
                                                 std::span<const double> land_ice_m = {});

}  // namespace sphorex::climate
