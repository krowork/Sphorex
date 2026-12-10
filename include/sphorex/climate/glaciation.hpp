// Sphorex climate — ice ages: orbital cycles and ice sheets on land.
//
// Over tens of thousands of years the planet's orbit and spin drift
// (Milankovitch cycles): the spin axis precesses, so the season at periapsis
// changes; the obliquity nods; the eccentricity breathes. Summers at high
// latitude get cooler or warmer, and land ice that survives them grows.
//
// Glaciation advances in glacial steps (step_years). At each step it solves
// the climate (ClimateMap, from the previous one) for the orbit of that time
// and the ice on the land, and takes from its year the mass balance of every
// mesh cell's land:
//   * snowfall where the surface is below
//     PrecipitationParams::snow_temperature_c: the precipitation of the
//     moisture model (precipitation.hpp, solved with that climate by
//     solve_cloudy_climate, so the previous step's clouds shade and warm
//     it), so ice grows where wet winds meet cold land; or, with
//     snowfall_from_precipitation = false, snowfall_m_per_year times
//     exp(snowfall_per_k · T) (cold air holds less moisture, so the
//     coldest interiors are polar deserts);
//   * melt of PrecipitationParams::melt_mm_per_degree_day (mm of water) for
//     every degree-day above it, the same as the rivers' snowpack.
// The surface is the land's, at its height plus the ice's (the lapse rate
// cools a thick sheet: ice begets ice), and the ice whitens the land. The
// balance times the step changes the ice (0 … max_ice_m). Ice flows from
// one cell to its neighbours, downhill along the surface of the ice (rock
// plus ice): every thousand years, ice_flow_per_kyr of the difference between
// two cells' surfaces evens out (mass is kept; ice pushed onto the open sea
// calves and melts). Flow spreads a sheet from its cold heart to warmer
// margins, where it melts.
//
// The ice sheets hold water taken from the sea: sea_level_change_m() is the
// resulting drop of the sea. It is not applied to planet(), on which the
// climate is solved: lower the sea of a copy of it (VoxelPlanet::set_sea_level)
// to run the rivers out to the coast of the ice age.
#pragma once

#include "sphorex/climate/climate.hpp"
#include "sphorex/climate/climate_map.hpp"
#include "sphorex/climate/precipitation.hpp"
#include "sphorex/climate/star_system.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <memory>
#include <span>
#include <vector>

namespace sphorex::climate {

/// Slow cycles of the orbit and spin. Each one starts at the star system's
/// own values at t = 0.
struct OrbitalCycleParams {
    /// Period (kyr) of a full turn of axis_azimuth (precession of the
    /// equinoxes; 0 = none).
    double precession_kyr = 23.0;
    double obliquity_amplitude_deg = 1.2;  ///< obliquity swings ± this
    double obliquity_kyr = 41.0;           ///< over this period (> 0)
    double eccentricity_amplitude = 0.02;  ///< eccentricity swings ± this (kept in [0, 0.9])
    double eccentricity_kyr = 100.0;       ///< over this period (> 0)

    friend bool operator==(const OrbitalCycleParams&, const OrbitalCycleParams&) = default;
};

/// The star system `years` after t = 0 (resolved parameters: random = false).
[[nodiscard]] StarSystemParams orbital_state(const StarSystemParams& resolved, const OrbitalCycleParams& cycles,
                                             double years);

struct GlacialParams {
    double step_years = 1000.0;           ///< length of a glacial step (> 0)
    /// Snow from the precipitation model (true) or from the formula below.
    bool snowfall_from_precipitation = true;
    double snowfall_m_per_year = 0.5;     ///< snowfall (m of ice per year) at 0 °C (≥ 0)
    double snowfall_per_k = 0.07;         ///< relative change of snowfall per kelvin (≥ 0)
    double max_ice_m = 3500.0;            ///< thickest ice sheet (> 0)
    double ice_flow_per_kyr = 0.1;        ///< share of a surface step between cells that evens out per kyr (0 … 1)
    OrbitalCycleParams cycles;

    friend bool operator==(const GlacialParams&, const GlacialParams&) = default;
};

class Glaciation {
public:
    /// Solves the climate of `planet` around `star` at t = 0, without land
    /// ice. Throws std::invalid_argument for parameters out of range or no
    /// planet.
    Glaciation(std::shared_ptr<const terrain::VoxelPlanet> planet, const StarSystem& star,
               const ClimateParams& climate, const GlacialParams& params,
               const PrecipitationParams& precipitation = {});

    [[nodiscard]] const GlacialParams& params() const noexcept { return params_; }
    /// The planet the climate is solved on, at its own sea level.
    [[nodiscard]] const std::shared_ptr<const terrain::VoxelPlanet>& planet() const noexcept { return planet_; }
    /// Years since t = 0.
    [[nodiscard]] double years() const noexcept { return years_; }
    /// Advances whole glacial steps until years() has grown by at least `years`.
    void advance(double years);
    /// Advances one glacial step.
    void step();

    /// Star system and climate at years().
    [[nodiscard]] const StarSystemParams& star_params() const noexcept { return star_; }
    [[nodiscard]] const ClimateMap& climate() const noexcept { return *climate_; }
    [[nodiscard]] std::shared_ptr<const ClimateMap> shared_climate() const noexcept { return climate_; }
    /// Precipitation of that climate (null when snowfall_from_precipitation is false).
    [[nodiscard]] std::shared_ptr<const Precipitation> shared_precipitation() const noexcept { return precipitation_; }

    /// Ice sheet on the land of each mesh cell (m), and its mass balance in
    /// the current climate (m of ice per year).
    [[nodiscard]] std::span<const double> land_ice_m() const noexcept { return ice_; }
    [[nodiscard]] std::span<const double> balance_m_per_year() const noexcept { return balance_; }

    /// Ice on land as a layer over the whole sphere (m of ice).
    [[nodiscard]] double ice_volume_m() const noexcept { return volume_m_; }
    /// Share of the surface under an ice sheet.
    [[nodiscard]] double ice_sheet_area() const noexcept { return sheet_area_; }
    /// Change of the sea level the ice sheets cause (m, ≤ 0).
    [[nodiscard]] double sea_level_change_m() const noexcept { return sea_level_m_; }

    struct Record {
        double years = 0.0;
        double obliquity_deg = 0.0;
        double eccentricity = 0.0;
        double axis_azimuth_deg = 0.0;
        double global_temperature_c = 0.0;  ///< annual mean
        double ice_sheet_area = 0.0;
        double sea_ice_area = 0.0;          ///< annual mean
        double sea_level_change_m = 0.0;
    };
    /// One record per glacial step, the first at t = 0.
    [[nodiscard]] const std::vector<Record>& history() const noexcept { return history_; }

private:
    void solve_climate();
    void record();

    std::shared_ptr<const terrain::VoxelPlanet> planet_;
    StarSystemParams present_;
    StarSystemParams star_;
    ClimateParams climate_params_;
    GlacialParams params_;
    PrecipitationParams precipitation_params_;
    double years_ = 0.0;
    std::shared_ptr<const ClimateMap> climate_;
    std::shared_ptr<const Precipitation> precipitation_;
    std::vector<double> ice_;
    std::vector<double> balance_;
    double volume_m_ = 0.0;
    double sheet_area_ = 0.0;
    double sea_level_m_ = 0.0;
    std::vector<Record> history_;
};

}  // namespace sphorex::climate
