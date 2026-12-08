// Sphorex procgen — energy balance climate on the planet's surface, with land
// and sea.
//
// The zonal model of climate.hpp solved on a coarse Sphorex mesh (the surface
// cells at params.grid_depth) instead of latitude bands. Each mesh cell i has
// one temperature T_i (°C, at sea level) and obeys
//
//   C_i dT_i/dt = Q_i(t)·(1 − α_i(T_i)) − (A + B·T_i) + Σ_edges K_e (T_n − T_i) / A_i
//
// where the sum runs over the three edge neighbours, K_e = D·(edge length) /
// (distance between the cells' centres) is the discrete form of D·∇², and A_i
// is the cell's area. The cell mixes land and sea in proportion to the
// planet's columns that fall in it:
//
//  * Heat capacity: the sea stores heat in its mixed layer
//    (mixed_layer_depth_m), land hardly at all (land_heat_capacity_m), so
//    continental interiors have strong seasons and coasts mild ones. (Sea
//    ice that insulates the water and must melt before it warms needs the
//    latent heat of the ice, which this model does not track yet.)
//  * Albedo: albedo_ocean or albedo_land without ice, albedo_ice with it.
//
// The ice cover of a cell follows its temperature as in ZonalClimate. The
// model starts from the annual means of the zonal model (which picks the warm
// or the snowball branch from initial_temperature_c) and runs whole years
// until one repeats the previous one. Emission is implicit and transport
// point-implicit (see the sub-steps in climate_map.cpp).
//
// Every column of the planet reads the mesh: its sea-level temperature is
// interpolated from its cell and the three neighbours, and its surface
// temperature subtracts the lapse rate over its height above the sea.
#pragma once

#include "sphorex/procgen/climate.hpp"
#include "sphorex/procgen/star_system.hpp"
#include "sphorex/procgen/voxel_planet.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::procgen {

class ClimateMap {
public:
    /// Solves the climate of `planet` around `star`. With `warm_start` (a
    /// climate of a planet with the same mesh, e.g. before moving the sea)
    /// the spin-up starts from its state, which is much faster. Throws
    /// std::invalid_argument for parameters out of range.
    ClimateMap(const VoxelPlanet& planet, const StarSystem& star, const ClimateParams& params,
               const ClimateMap* warm_start = nullptr);

    [[nodiscard]] const ClimateParams& params() const noexcept { return params_; }
    [[nodiscard]] double year_days() const noexcept { return year_days_; }
    [[nodiscard]] int samples_per_year() const noexcept { return params_.steps_per_year; }
    [[nodiscard]] bool converged() const noexcept { return converged_; }
    [[nodiscard]] int spinup_years() const noexcept { return spinup_years_; }
    /// Explicit sub-steps per stored snapshot.
    [[nodiscard]] int substeps() const noexcept { return substeps_; }

    // Mesh.
    [[nodiscard]] int mesh_depth() const noexcept { return mesh_depth_; }
    [[nodiscard]] std::size_t cell_count() const noexcept { return cells_.size(); }
    [[nodiscard]] CellId cell_id(std::size_t i) const { return cells_[i].id; }
    [[nodiscard]] double cell_latitude(std::size_t i) const { return cells_[i].latitude; }
    /// Share of the sphere's area (the cells sum to 1).
    [[nodiscard]] double cell_area(std::size_t i) const { return cells_[i].area; }
    /// Share of the cell (by area) on land.
    [[nodiscard]] double land_fraction(std::size_t i) const { return cells_[i].land; }
    /// Snapshot k (0 ≤ k < samples_per_year, at t = k·year/samples) of cell i (°C).
    [[nodiscard]] double sample(int k, std::size_t i) const {
        return samples_[static_cast<std::size_t>(k) * cells_.size() + i];
    }
    [[nodiscard]] double cell_temperature(double t_days, std::size_t i) const;
    [[nodiscard]] double cell_annual_mean(std::size_t i) const { return cells_[i].mean; }
    [[nodiscard]] double cell_annual_min(std::size_t i) const { return cells_[i].min; }
    [[nodiscard]] double cell_annual_max(std::size_t i) const { return cells_[i].max; }

    // Columns of the planet (same indices as VoxelPlanet::columns()).
    /// Mesh cell that contains the column.
    [[nodiscard]] std::size_t column_cell(std::size_t column) const { return columns_[column].cell[0]; }
    /// True if the column is dry (no water above its rock) when the climate was built.
    [[nodiscard]] bool column_is_land(std::size_t column) const { return columns_[column].height_km >= 0.0; }
    /// Sea-level temperature (°C) at time t, interpolated across the mesh.
    [[nodiscard]] double temperature(double t_days, std::size_t column) const;
    /// temperature() minus the lapse rate over the column's height above the sea.
    [[nodiscard]] double surface_temperature(double t_days, std::size_t column) const;
    /// Annual mean, minimum and maximum of surface_temperature(), and the
    /// share of the year with ice.
    struct ColumnYear {
        double mean = 0.0;
        double min = 0.0;
        double max = 0.0;
        double ice_season = 0.0;
    };
    [[nodiscard]] ColumnYear column_year(std::size_t column) const;
    /// Ice cover (0..1) at temperature T (°C), as in ZonalClimate.
    [[nodiscard]] double ice_cover(double temperature_c) const;

    // Global, area-weighted over the mesh (sea level).
    [[nodiscard]] double global_mean_temperature(double t_days) const;
    [[nodiscard]] double global_annual_mean_temperature() const;
    [[nodiscard]] double ice_area(double t_days) const;
    [[nodiscard]] double permanent_ice_area() const;
    /// Share of the surface on land.
    [[nodiscard]] double land_area() const noexcept { return land_area_; }
    /// Annual means of the absorbed starlight and of the emitted infrared
    /// (W/m², global). They match in a periodic state.
    [[nodiscard]] double absorbed_wm2() const noexcept { return absorbed_; }
    [[nodiscard]] double emitted_wm2() const noexcept { return emitted_; }

private:
    struct Cell {
        CellId id;
        double latitude = 0.0;
        double area = 0.0;     ///< share of the sphere
        double land = 0.0;     ///< land fraction
        std::array<std::uint32_t, 3> neighbors{};
        std::array<double, 3> coupling{};  ///< K_e / A_i, W/(m²·K)
        double mean = 0.0, min = 0.0, max = 0.0;
    };
    struct ColumnLink {
        std::array<std::size_t, 4> cell{};  ///< own cell, then its neighbours
        std::array<double, 4> weight{};
        double height_km = -1.0;  ///< above the sea; < 0 for sea columns
    };

    [[nodiscard]] double albedo(const Cell& c, double temperature_c) const;
    /// Heat capacity (J/(m²·K)), fixed in time so that energy is conserved.
    [[nodiscard]] double heat_capacity(const Cell& c) const;
    void locate(double t_days, int& k0, int& k1, double& w) const;
    [[nodiscard]] double column_sample(int k, std::size_t column) const;

    ClimateParams params_;
    double year_days_ = 0.0;
    int mesh_depth_ = 0;
    int substeps_ = 1;
    std::vector<Cell> cells_;
    std::vector<ColumnLink> columns_;
    std::vector<double> samples_;  ///< steps × cells
    double land_area_ = 0.0;
    double absorbed_ = 0.0;
    double emitted_ = 0.0;
    bool converged_ = false;
    int spinup_years_ = 0;
};

}  // namespace sphorex::procgen
