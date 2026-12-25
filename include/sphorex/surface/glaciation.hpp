// Sphorex surface — ice ages: ice sheets on land, driven by the orbital cycles.
//
// Over tens of thousands of years the planet's orbit and spin drift
// (Milankovitch cycles, star/orbital_cycles.hpp): the spin axis precesses, so
// the season at periapsis changes; the obliquity nods; the eccentricity
// breathes. Summers at high latitude get cooler or warmer, and land ice that
// survives them grows.
//
// Glaciation advances in glacial steps (step_years). At each step it solves
// the climate (ClimateMap, from the previous one) for the orbit of that time
// and the ice on the land, and takes from its year the mass balance of every
// mesh cell's land:
//   * snowfall where the surface is below
//     SnowParams::snow_temperature_c (PrecipitationParams::snow): the precipitation of the
//     moisture model (precipitation.hpp, solved with that climate by
//     solve_cloudy_climate, so the previous step's clouds shade and warm
//     it), so ice grows where wet winds meet cold land; or, with
//     snowfall_from_precipitation = false, snowfall_m_per_year times
//     exp(snowfall_per_k · T) (cold air holds less moisture, so the
//     coldest interiors are polar deserts);
//   * melt of SnowParams::melt_mm_per_degree_day (mm of water) for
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
// climate is solved: take it with a lower sea (ColumnPlanet::with_sea_level) to
// run the rivers out to the coast of the ice age.
#pragma once

#include "sphorex/climate/climate.hpp"
#include "sphorex/climate/climate_map.hpp"
#include "sphorex/clouds/cloud_params.hpp"
#include "sphorex/climate/surface_climate.hpp"
#include "sphorex/climate/precipitation.hpp"
#include "sphorex/progress.hpp"
#include "sphorex/star/orbital_cycles.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/column_planet.hpp"

#include <memory>
#include <span>
#include <vector>

namespace sphorex::surface {

struct GlacialParams {
    double step_years = 1000.0;           ///< length of a glacial step (> 0)
    /// Snow from the precipitation model (true) or from the formula below.
    bool snowfall_from_precipitation = true;
    double snowfall_m_per_year = 0.5;     ///< snowfall (m of ice per year) at 0 °C (≥ 0)
    double snowfall_per_k = 0.07;         ///< relative change of snowfall per kelvin (≥ 0)
    double max_ice_m = 3500.0;            ///< thickest ice sheet (> 0)
    double ice_flow_per_kyr = 0.1;        ///< share of a surface step between cells that evens out per kyr (0 … 1)
    star::OrbitalCycleParams cycles;

    friend bool operator==(const GlacialParams&, const GlacialParams&) = default;
};

class Glaciation {
public:
    /// Solves the climate of `planet` around `star` at t = 0, without land
    /// ice. `clouds`: whose genera shade and warm the climate, as in
    /// solve_cloudy_climate(). Throws std::invalid_argument for parameters
    /// out of range or no planet.
    Glaciation(std::shared_ptr<const terrain::ColumnPlanet> planet, const star::StarSystem& star,
               const climate::ClimateParams& climate, const GlacialParams& params,
               const climate::PrecipitationParams& precipitation = {}, const clouds::CloudParams& clouds = {});

    [[nodiscard]] const GlacialParams& params() const noexcept { return params_; }
    /// The planet the climate is solved on, at its own sea level.
    [[nodiscard]] const std::shared_ptr<const terrain::ColumnPlanet>& planet() const noexcept { return planet_; }
    /// Years since t = 0.
    [[nodiscard]] double years() const noexcept { return years_; }
    /// Advances whole glacial steps until years() has grown by at least `years`,
    /// reporting the share of them done into `progress`. Throws Cancelled
    /// between two steps if it is cancelled: years() is then that of the last.
    void advance(double years, ProgressSpan progress = {});
    /// Advances one glacial step.
    void step();

    /// The star system at years(), after the orbital cycles.
    [[nodiscard]] const star::StarSystem& star() const noexcept { return *star_; }
    [[nodiscard]] const std::shared_ptr<const star::StarSystem>& shared_star() const noexcept { return star_; }
    /// The climate at years() and its precipitation, always both. With
    /// snowfall_from_precipitation they are solved together, the clouds of
    /// the step before shading and warming the climate; with the snowfall
    /// formula the precipitation is solved on the climate afterwards and
    /// does not feed back.
    [[nodiscard]] const climate::SurfaceClimate& climate() const noexcept { return climate_; }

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
    /// Moves the ice and the orbit on by one step and solves their climate,
    /// without its precipitation when that is the formula's.
    void step_once();
    /// Solves that precipitation, if it is missing.
    void complete();

    std::shared_ptr<const terrain::ColumnPlanet> planet_;
    star::StarSystemParams present_;
    std::shared_ptr<const star::StarSystem> star_;
    climate::ClimateParams climate_params_;
    GlacialParams params_;
    climate::PrecipitationParams precipitation_params_;
    clouds::CloudParams cloud_params_;
    double years_ = 0.0;
    std::shared_ptr<const climate::ClimateMap> map_;  ///< the climate of years()
    climate::SurfaceClimate climate_;  ///< map_ with its precipitation (empty while complete() has not run)
    std::vector<double> ice_;
    std::vector<double> balance_;
    double volume_m_ = 0.0;
    double sheet_area_ = 0.0;
    double sea_level_m_ = 0.0;
    std::vector<Record> history_;
};

}  // namespace sphorex::surface
