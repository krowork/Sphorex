// Sphorex climate — zonal energy balance climate of an ocean planet.
//
// A seasonal one-dimensional energy balance model (Budyko–Sellers / North):
// the surface temperature T(φ, t) of each latitude band obeys
//
//   C ∂T/∂t = Q(φ, t)·(1 − α(T)) − (A + B·T) + D·∂/∂x((1 − x²) ∂T/∂x),  x = sin φ
//
//  * Q is the star's irradiance averaged over one turn of the planet
//    (StarSystem::daily_mean_irradiance), so obliquity, eccentricity and the
//    direction of the axis set the seasons.
//  * α(T) is the albedo: it rises from albedo_ocean to albedo_ice as the band
//    cools through ice_temperature_c. This ice–albedo feedback lets ice caps
//    grow and shrink with the seasons, and gives several stable climates for
//    the same star (a partly frozen planet or a snowball): which one is
//    reached depends on initial_temperature_c.
//  * A + B·T (T in °C) is the infrared emitted to space; a lower A stands for
//    a stronger greenhouse effect.
//  * The last term carries heat from warm to cold latitudes; D sets how much.
//  * C is the heat capacity of a mixed ocean layer.
//
// The model is spun up to a periodic state: first the equilibrium under the
// annual-mean irradiance, then whole years until one year repeats the
// previous one. The resulting seasonal cycle is stored as samples_per_year
// snapshots that are interpolated in time and latitude.
//
// The planet is all ocean (an aquaplanet): temperatures are sea-level zonal
// means, and surface_temperature() only applies a lapse rate above the sea.
// ClimateMap (climate_map.hpp) solves the same model on the planet's surface,
// with land and sea.
#pragma once

#include "sphorex/star/star_system.hpp"

#include <vector>

namespace sphorex::climate {

struct ClimateParams {
    /// Latitude bands, pole to pole (≥ 4) of a ZonalClimate. Not a named
    /// parameter: ClimateMap picks its own for the start of its spin-up.
    int bands = 90;
    int steps_per_year = 96;     ///< time steps per orbit; also the stored snapshots (≥ 8)
    double olr_a_wm2 = 204.0;    ///< emitted infrared at 0 °C (lower = stronger greenhouse)
    double olr_b_wm2k = 2.09;    ///< increase of the emitted infrared per kelvin (> 0)
    double diffusion_wm2k = 0.50;    ///< meridional heat transport D (≥ 0)
    /// Share of D that evens out the departures from the zonal mean
    /// (ClimateMap; 0 … 1): the air carries heat from warm latitudes to cold
    /// ones far better than it evens out a continent and the seas beside it.
    /// With all of D on the departures too, as strong as the meridional
    /// transport needs, the default planet's land was 2–6 K warmer in summer
    /// than the sea of its latitude, and swung by 12–17 K over the year at
    /// 30–50°; with 0.3, by 19–30 K and 9 K warmer, as on the Earth, while
    /// the planet's mean moves by a tenth of a kelvin.
    double anomaly_diffusion = 0.3;
    double mixed_layer_depth_m = 75.0;  ///< ocean depth that stores heat (> 0)
    double albedo_ocean = 0.30;  ///< albedo of the open sea (seen from space, clouds included)
    double albedo_land = 0.32;   ///< albedo of land without snow (ClimateMap)
    /// Heat capacity of land, as the depth of water that would store the same
    /// heat (> 0; ClimateMap). Much smaller than the sea's: strong seasons inland.
    double land_heat_capacity_m = 2.0;
    /// Heat exchanged between the land and the sea of one cell, per kelvin of
    /// difference (≥ 0; ClimateMap).
    double coast_exchange_wm2k = 5.0;
    double sea_freezing_c = -1.8;            ///< freezing point of sea water (ClimateMap)
    double sea_ice_conductivity_wmk = 2.0;   ///< heat conduction through sea ice (> 0; ClimateMap)
    /// Sea ice thinner than about this (m) is broken by leads and insulates
    /// less than its thickness (> 0; ClimateMap): heat crosses h²/(h + this).
    double thin_ice_m = 1.0;
    /// Sea ice this thick (m) is about 3/4 as bright as albedo_ice (> 0; ClimateMap).
    double sea_ice_albedo_thickness_m = 0.5;
    /// Sea ice stops thickening at this thickness (m; > thin_ice_m; ClimateMap):
    /// thicker, the heat its base loses is made up by the deep ocean (and
    /// the planet's interior), as over the millennia it would take to grow.
    double sea_ice_max_m = 20.0;
    /// Heat the ocean brings to the base of sea ice (W/m²; ≥ 0; ClimateMap):
    /// the warmer water that currents and upwelling carry under the ice, which
    /// the diffusion of the surface temperatures does not reach. It keeps the
    /// ice of open, stormy seas seasonal (some 2–5 W/m² under the Arctic's,
    /// tens under the Southern Ocean's).
    double ocean_ice_flux_wm2 = 10.0;
    /// Strength of the sea's wind-driven currents (ClimateMap), times the
    /// Earth's (≥ 0; 0 = none): gyres that carry warm water polewards along
    /// the western sides of the seas and cool water back along their eastern
    /// sides.
    double ocean_currents = 1.0;
    /// Strength of the upwelling (ClimateMap), times the Earth's (≥ 0; 0 =
    /// none): the cold water that rises where the wind drives the top of the
    /// sea away from a coast or from the equator.
    double upwelling = 1.0;
    /// Depth of the climate mesh (ClimateMap): 24·2^depth cells of the grid,
    /// capped at the planet's own depth. At 6 (1 536 cells) the planet's
    /// models take some 1 s against 4 at 7, but the rain belts and the
    /// deserts are drawn more coarsely.
    int grid_depth = 7;
    double albedo_ice = 0.55;    ///< albedo of ice and snow (seen from space, clouds included)
    double ice_temperature_c = -10.0;  ///< ice covers a band colder than this
    double ice_transition_k = 1.0;     ///< width of the ice–free transition (> 0)
    double initial_temperature_c = 20.0;  ///< uniform start: picks the warm or the snowball climate
    /// Clouds (ClimateMap, when given a cloud cover). The albedos and olr_a
    /// already hold the effect of cloud_reference_cover; cloud cover above it
    /// shades the surface and holds infrared back, and below it the reverse.
    /// Cloud cover the albedos and olr_a include (0 … 1). Calibrated so that
    /// the clouds of the precipitation model barely change the global mean
    /// temperature of an Earth-like planet (over their mean cover: their
    /// kinds shade and warm unevenly, the low layers of the seas more than
    /// a mean deck, the cumulus of the tropics less). Calibrate it again when that
    /// model changes. Not a named parameter: another value is nearly another
    /// olr_a and starlight.
    double cloud_reference_cover = 0.57;
    double cloud_albedo = 0.3;           ///< share of the starlight a full cloud deck sends back (0 … 1)
    double cloud_greenhouse_wm2 = 40.0;  ///< infrared a full cloud deck holds back (≥ 0)
    double lapse_rate_k_per_km = 6.5;     ///< cooling with height above the sea
    int max_spinup_years = 300;  ///< cap on the seasonal spin-up (not a named parameter)
    /// Spin-up ends when the state left to drift is below this (the year-to-year
    /// change, times the relaxation time in years when that exceeds one).
    /// Not a named parameter.
    double tolerance_k = 0.1;

    friend bool operator==(const ClimateParams&, const ClimateParams&) = default;
};

namespace detail {
struct Moment;  // a time between two samples (src/sphorex/climate/detail.hpp)
}

class ZonalClimate {
public:
    /// Throws std::invalid_argument for parameters out of range.
    ZonalClimate(const star::StarSystem& star, const ClimateParams& params);

    [[nodiscard]] const ClimateParams& params() const noexcept { return params_; }
    [[nodiscard]] double year_days() const noexcept { return year_days_; }
    [[nodiscard]] int bands() const noexcept { return params_.bands; }
    [[nodiscard]] int samples_per_year() const noexcept { return params_.steps_per_year; }
    /// Latitude of the centre of band j (radians); band 0 is at the south pole.
    [[nodiscard]] double band_latitude(int j) const;
    /// Share of the sphere's area in band j (they sum to 1).
    [[nodiscard]] double band_area(int j) const { return area_[static_cast<std::size_t>(j)]; }

    /// Whether the spin-up reached a periodic state, and the years it took.
    [[nodiscard]] bool converged() const noexcept { return converged_; }
    [[nodiscard]] int spinup_years() const noexcept { return spinup_years_; }

    /// Stored snapshot k (0 ≤ k < samples_per_year), at t = k·year/samples, band j (°C).
    [[nodiscard]] double sample(int k, int j) const {
        return samples_[static_cast<std::size_t>(k) * static_cast<std::size_t>(params_.bands) +
                        static_cast<std::size_t>(j)];
    }

    /// Sea-level temperature (°C) at time t (days, periodic in the year) and
    /// latitude (radians), interpolated linearly in both.
    [[nodiscard]] double temperature(double t_days, double latitude) const;
    /// temperature() minus the lapse rate times the height above the sea (km;
    /// negative heights, under the sea, are not corrected).
    [[nodiscard]] double surface_temperature(double t_days, double latitude, double height_km) const;
    /// Ice cover (0..1) of a surface at temperature T (°C): the weight that
    /// turns albedo_ocean into albedo_ice.
    [[nodiscard]] double ice_cover(double temperature_c) const;

    // Annual statistics per band.
    [[nodiscard]] double annual_mean(int j) const { return annual_mean_[static_cast<std::size_t>(j)]; }
    [[nodiscard]] double annual_min(int j) const { return annual_min_[static_cast<std::size_t>(j)]; }
    [[nodiscard]] double annual_max(int j) const { return annual_max_[static_cast<std::size_t>(j)]; }
    /// Share of the year (0..1) that band j is ice-covered.
    [[nodiscard]] double ice_season(int j) const { return ice_season_[static_cast<std::size_t>(j)]; }

    // Global, area-weighted.
    [[nodiscard]] double global_mean_temperature(double t_days) const;
    [[nodiscard]] double global_annual_mean_temperature() const;
    /// Share of the surface (0..1) covered by ice at time t.
    [[nodiscard]] double ice_area(double t_days) const;
    /// Share of the surface (0..1) covered by ice all year round.
    [[nodiscard]] double permanent_ice_area() const;
    /// Annual means of the absorbed starlight and of the emitted infrared
    /// (W/m², global). They match in a periodic state.
    [[nodiscard]] double absorbed_wm2() const noexcept { return absorbed_; }
    [[nodiscard]] double emitted_wm2() const noexcept { return emitted_; }

private:
    // Construction steps, in order (see climate.cpp).
    /// The bands' latitudes, areas and couplings.
    void build_bands();
    /// Daily mean starlight at the middle of each step.
    void fill_insolation(const star::StarSystem& star);
    /// Temperatures in balance with the annual mean starlight, reached from
    /// the uniform initial one.
    [[nodiscard]] std::vector<double> equilibrium() const;
    /// Runs whole years from temperatures `temp` until one repeats the
    /// previous one (or the cap); keeps the last one's snapshots.
    void spin_up(std::vector<double> temp);
    void year_statistics();

    [[nodiscard]] double albedo(double temperature_c) const;
    /// Advances T by dt seconds under irradiance q (implicit diffusion and
    /// emission, explicit albedo).
    void step(std::vector<double>& t, const double* q, double dt) const;
    /// The snapshots around time t.
    [[nodiscard]] detail::Moment moment(double t_days) const;
    [[nodiscard]] double band_value(int k, double latitude) const;

    ClimateParams params_;
    double year_days_ = 0.0;
    double heat_capacity_ = 0.0;  ///< J/(m²·K)
    std::vector<double> latitude_;   ///< band centres
    std::vector<double> area_;       ///< band area shares
    std::vector<double> coupling_;   ///< D cos φ_e / Δφ at the bands' shared edges (bands − 1)
    std::vector<double> insolation_;   ///< steps × bands, at the middle of each step
    std::vector<double> samples_;      ///< steps × bands
    std::vector<double> annual_mean_, annual_min_, annual_max_, ice_season_;
    double absorbed_ = 0.0;
    double emitted_ = 0.0;
    bool converged_ = false;
    int spinup_years_ = 0;
};

}  // namespace sphorex::climate
