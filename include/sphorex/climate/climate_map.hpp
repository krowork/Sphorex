// Sphorex climate — energy balance climate on the planet's surface, with land,
// sea and sea ice.
//
// The zonal model of climate.hpp solved on a coarse Sphorex mesh (the surface
// cells at params.grid_depth) instead of latitude bands. Each mesh cell mixes
// land and sea in the proportion of the planet's dry and flooded columns, and
// keeps one state for each:
//
//  * Land: a temperature T_L (°C, at sea level) with a small heat capacity
//    (land_heat_capacity_m, in metres of water), so continental interiors
//    have strong seasons:
//      C_L dT_L/dt = Q(1 − α_L) − (A + B·T_L) + Tr + f_sea·ν·(T_sea − T_L)
//    Its albedo rises from albedo_land to albedo_ice with seasonal snow
//    (below ice_temperature_c at the land's height) and with an ice sheet.
//  * Sea: an enthalpy E (J/m²) relative to water at its freezing point
//    sea_freezing_c (the formulation of Wagner & Eisenman, 2015):
//      dE/dt = Q(1 − α_sea) − (A + B·T_sea) + Tr + f_land·ν·(T_L − T_sea)
//    E > 0 is open water at T_sea = T_freeze + E / C_sea (mixed_layer_depth_m).
//    E < 0 is sea ice of thickness h = −E / (ρ_ice·L_fusion): the ice has to
//    melt before the water warms (latent heat), and it insulates the water
//    below, so its surface temperature follows the balance
//      k_ice·(T_freeze − T_sea)/d(h) + Q(1 − α_sea) − (A + B·T_sea) = 0
//    (capped at 0 °C, when the surface melts), where d(h) = h²/(h + thin_ice_m)
//    is the insulating thickness: thin ice is broken by leads of open water
//    and insulates less than its thickness, so its surface tends to the
//    water's freezing point as it vanishes. Winters over sea ice are
//    therefore cold while the ice survives the summer. Ice stops growing
//    at sea_ice_max_m: the deep ocean then makes up the heat its base
//    loses (deep_ocean_wm2), instead of the centuries it would take to
//    thicken further. The sea's albedo
//    rises from albedo_ocean to albedo_ice as the ice thickens
//    (sea_ice_albedo_thickness_m).
//
// Tr = Σ_edges K_e (T̄_n − T̄_i) / A_i moves heat between cells (the discrete
// D·∇² of the zonal model applied to the cell's mean surface temperature
// T̄ = f_land·T_L + f_sea·T_sea), and ν (coast_exchange_wm2k) exchanges heat
// between the land and the sea of a cell. Every term conserves energy, so
// the periodic state balances absorbed (plus the deep ocean's heat under
// the thickest ice) and emitted energy exactly.
//
// The model starts from the zonal model (which picks the warm or the
// snowball branch from initial_temperature_c), or from a previous climate,
// and runs whole years until one repeats the previous one. Transport is
// explicit, with as many sub-steps as its stability needs.
//
// Ice sheets on land (a thickness per mesh cell, from Glaciation) are given
// to the constructor: they whiten the land and raise its surface.
//
// So are the clouds (a cover per cell and snapshot, from Precipitation; see
// solve_cloudy_climate() in precipitation.hpp). The albedos and olr_a hold
// the mean effect of cloud_reference_cover; a cell's cover c changes, from
// there, the starlight it absorbs and the infrared it emits:
//      Q(1 − α) · (1 − a_c·c) / (1 − a_c·c_ref)    (shade: cloud_albedo a_c)
//      A + B·T − G_c·(c − c_ref)                    (greenhouse: cloud_greenhouse_wm2 G_c)
// Clouds therefore cool by day and in summer (shade) and warm in winter
// and polar night (greenhouse): cloudy tropics are cooler, cloudy
// high-latitude winters milder, clear subtropics and interiors sunnier.
// Without a cover every cell has the reference one: no change.
//
// Every column of the planet reads the mesh, interpolating linearly between
// the vertices of its cell so that there are no seams between the cells. A
// vertex has the mean of the cells around it: a land column reads the mean of
// their land temperatures (weighted by their land), a sea column of their sea; the surface temperature of land subtracts the lapse
// rate over the column's height and the ice on it.
#pragma once

#include "sphorex/climate/climate.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace sphorex::detail {
class Part;  // a thread's share of a parallel loop (src/sphorex/parallel.hpp)
}

namespace sphorex::climate {

namespace detail {
using sphorex::detail::Part;
struct Moment;  // a time between two samples (src/sphorex/climate/detail.hpp)
}

class ClimateMap {
public:
    /// Solves the climate of `planet` around `star`.
    /// `warm_start`: a climate on the same mesh (e.g. before moving the sea,
    /// or one glacial step earlier) to start the spin-up from; much faster.
    /// `land_ice_m`: thickness of the ice sheet on the land of each mesh cell
    /// (m of ice; empty = none, otherwise one value per cell).
    /// Throws std::invalid_argument for parameters out of range or a
    /// `land_ice_m` of the wrong size.
    /// `cloud_cover`: cloud cover (0..1) of every snapshot and cell, k-major
    /// (samples_per_year × cells, as Precipitation::cloud_cover_samples());
    /// empty = the reference cover everywhere.
    ClimateMap(const terrain::VoxelPlanet& planet, const star::StarSystem& star, const ClimateParams& params,
               const ClimateMap* warm_start = nullptr, std::span<const double> land_ice_m = {},
               std::span<const double> cloud_cover = {});

    [[nodiscard]] const ClimateParams& params() const noexcept { return params_; }
    [[nodiscard]] double year_days() const noexcept { return year_days_; }
    /// Physical radius of the planet.
    [[nodiscard]] double planet_radius_km() const noexcept { return planet_radius_km_; }
    [[nodiscard]] int samples_per_year() const noexcept { return params_.steps_per_year; }
    [[nodiscard]] bool converged() const noexcept { return converged_; }
    [[nodiscard]] int spinup_years() const noexcept { return spinup_years_; }
    /// Explicit sub-steps per stored snapshot.
    [[nodiscard]] int substeps() const noexcept { return substeps_; }

    // Mesh.
    [[nodiscard]] int mesh_depth() const noexcept { return mesh_depth_; }
    /// The cells as a mesh of the unit sphere: cell i is mesh().cells()[i].
    [[nodiscard]] const SurfaceMesh& mesh() const noexcept { return *mesh_; }
    [[nodiscard]] std::size_t cell_count() const noexcept { return cells_.size(); }
    [[nodiscard]] CellId cell_id(std::size_t i) const { return mesh_->id(i); }
    [[nodiscard]] double cell_latitude(std::size_t i) const { return cells_[i].latitude; }
    /// Share of the sphere's area (the cells sum to 1).
    [[nodiscard]] double cell_area(std::size_t i) const { return cells_[i].area; }
    /// Share of the cell (by area) on land.
    [[nodiscard]] double land_fraction(std::size_t i) const { return cells_[i].land; }
    /// Mean height of the cell's land above the sea (km), without ice.
    [[nodiscard]] double land_height_km(std::size_t i) const { return cells_[i].land_height_km; }
    /// The three cells that share an edge with cell i.
    [[nodiscard]] const std::array<std::uint32_t, 3>& cell_neighbors(std::size_t i) const { return mesh_->neighbors(i); }
    /// Ice sheet on the cell's land (m of ice), as given to the constructor.
    [[nodiscard]] double land_ice_m(std::size_t i) const { return cells_[i].land_ice_m; }
    /// True if a cloud cover was given; cloud_cover_sample() is then that
    /// cover, otherwise the reference one.
    [[nodiscard]] bool has_clouds() const noexcept { return !clouds_.empty(); }
    [[nodiscard]] double cloud_cover_sample(int k, std::size_t i) const {
        return clouds_.empty() ? params_.cloud_reference_cover : clouds_[index(k, i)];
    }

    // Snapshots k (0 ≤ k < samples_per_year, at t = k·year/samples) of cell i.
    /// Land temperature at sea level (°C).
    [[nodiscard]] double land_sample(int k, std::size_t i) const { return land_[index(k, i)]; }
    /// Land surface temperature at the land's height and on its ice (°C).
    [[nodiscard]] double land_surface_sample(int k, std::size_t i) const;
    /// Sea surface temperature (°C): water, or the top of the ice.
    [[nodiscard]] double sea_sample(int k, std::size_t i) const { return sea_[index(k, i)]; }
    /// Sea ice thickness (m).
    [[nodiscard]] double sea_ice_sample(int k, std::size_t i) const { return sea_ice_[index(k, i)]; }
    /// Area-weighted mean of land and sea (°C).
    [[nodiscard]] double sample(int k, std::size_t i) const;

    [[nodiscard]] double cell_temperature(double t_days, std::size_t i) const;
    /// Annual mean, minimum and maximum of the cell's mean temperature.
    [[nodiscard]] double cell_annual_mean(std::size_t i) const { return cells_[i].mean; }
    [[nodiscard]] double cell_annual_min(std::size_t i) const { return cells_[i].min; }
    [[nodiscard]] double cell_annual_max(std::size_t i) const { return cells_[i].max; }

    // Columns of the planet (same indices as VoxelPlanet::columns()).
    [[nodiscard]] std::size_t column_count() const noexcept { return columns_.size(); }
    /// Mesh cell that contains the column.
    [[nodiscard]] std::size_t column_cell(std::size_t column) const { return columns_[column].cell; }
    /// True if the column was dry (no water above its rock) when the climate was built.
    [[nodiscard]] bool column_is_land(std::size_t column) const { return columns_[column].height_km >= 0.0; }
    /// Temperature at sea level (°C) at time t: of land for a land column,
    /// of the sea surface (water or ice) for a sea column.
    [[nodiscard]] double temperature(double t_days, std::size_t column) const;
    /// temperature() minus, on land, the lapse rate over the column's height
    /// and the ice sheet on it.
    [[nodiscard]] double surface_temperature(double t_days, std::size_t column) const;
    /// Sea ice thickness (m) at a sea column, 0 on land.
    [[nodiscard]] double sea_ice_thickness(double t_days, std::size_t column) const;
    /// Ice cover (0..1) of the column: sea ice, or snow and the ice sheet on land.
    [[nodiscard]] double ice(double t_days, std::size_t column) const;
    /// Annual mean, minimum and maximum of surface_temperature(), and the
    /// mean of ice() over the year.
    struct ColumnYear {
        double mean = 0.0;
        double min = 0.0;
        double max = 0.0;
        double ice_season = 0.0;
    };
    [[nodiscard]] ColumnYear column_year(std::size_t column) const;
    /// A field given per mesh cell (one value each, e.g. precipitation)
    /// at a column, interpolated across the mesh as the temperatures are.
    [[nodiscard]] double column_field(std::size_t column, std::span<const double> per_cell) const;

    /// Snow cover (0..1) of land at surface temperature T (°C), as the ice
    /// cover of ZonalClimate.
    [[nodiscard]] double ice_cover(double temperature_c) const;
    /// Cover (0..1) of sea ice of thickness h (m).
    [[nodiscard]] double sea_ice_cover(double thickness_m) const;
    /// Cover (0..1) of an ice sheet of thickness h (m).
    [[nodiscard]] static double ice_sheet_cover(double thickness_m);

    // Global, area-weighted over the mesh.
    [[nodiscard]] double global_mean_temperature(double t_days) const;
    [[nodiscard]] double global_annual_mean_temperature() const;
    /// Share of the surface under ice (sea ice, snow, ice sheets) at time t.
    [[nodiscard]] double ice_area(double t_days) const;
    /// Share of the surface under sea ice at time t.
    [[nodiscard]] double sea_ice_area(double t_days) const;
    /// Share of the surface under ice all year round.
    [[nodiscard]] double permanent_ice_area() const;
    /// Share of the surface on land.
    [[nodiscard]] double land_area() const noexcept { return land_area_; }
    /// Annual means of the absorbed starlight and of the emitted infrared
    /// (W/m², global). They match in a periodic state.
    [[nodiscard]] double absorbed_wm2() const noexcept { return absorbed_; }
    [[nodiscard]] double emitted_wm2() const noexcept { return emitted_; }
    /// Annual mean heat (W/m², global) the deep ocean gives to the base of
    /// sea ice at its maximum thickness (params.sea_ice_max_m). The periodic
    /// state balances absorbed + deep ocean = emitted.
    [[nodiscard]] double deep_ocean_wm2() const noexcept { return deep_ocean_; }
    /// Annual global means (W/m²) of the clouds' effect against the reference
    /// cover: starlight their shade takes away (positive = less absorbed than
    /// with the reference cover) and infrared their greenhouse holds back
    /// (positive = less emitted). Both 0 without a cloud cover.
    [[nodiscard]] double cloud_shade_wm2() const noexcept { return cloud_shade_; }
    [[nodiscard]] double cloud_greenhouse_wm2() const noexcept { return cloud_greenhouse_; }

private:
    struct Cell {
        double latitude = 0.0;
        double area = 0.0;     ///< share of the sphere
        double land = 0.0;     ///< land fraction
        double land_height_km = 0.0;
        double land_ice_m = 0.0;
        std::array<double, 3> coupling{};  ///< K_e / A_i, W/(m²·K)
        double mean = 0.0, min = 0.0, max = 0.0;
        double permanent_ice = 0.0;  ///< share of the cell under ice all year
    };
    struct ColumnLink {
        std::size_t cell = 0;                   ///< the mesh cell it is in
        std::array<std::uint32_t, 3> vertex{};  ///< of that cell
        std::array<double, 3> weight{};         ///< of the vertices (sum to 1)
        double height_km = -1.0;  ///< above the sea; < 0 for sea columns
    };

    [[nodiscard]] std::size_t index(int k, std::size_t i) const {
        return static_cast<std::size_t>(k) * cells_.size() + i;
    }
    /// How much colder than at sea level it is on land at a height, on top of
    /// an ice sheet (K).
    [[nodiscard]] double height_cooling(double height_km, double ice_m) const;
    /// Ice cover of the cell's land at sea-level land temperature T.
    [[nodiscard]] double land_ice_cover(const Cell& c, double land_temperature_c) const;
    /// The snapshots around time t.
    [[nodiscard]] detail::Moment moment(double t_days) const;
    /// A column's `field` at snapshot k (steps × vertices, times `share`)
    /// over its `share` (per vertex).
    [[nodiscard]] double column_mean(int k, const ColumnLink& link, const std::vector<double>& field,
                                     const std::vector<double>& share) const;
    /// Column value at snapshot k: land or sea, interpolated across the mesh.
    [[nodiscard]] double column_sample(int k, std::size_t column) const;
    [[nodiscard]] double column_sea_ice_sample(int k, std::size_t column) const;
    [[nodiscard]] double column_surface_sample(int k, std::size_t column) const;
    [[nodiscard]] double column_ice_sample(int k, std::size_t column) const;

    // Construction steps, in order (see climate_map.cpp).
    /// The surface cells at the climate depth, their neighbours and
    /// couplings.
    void build_mesh(const terrain::VoxelPlanet& planet, std::span<const double> land_ice_m,
                                 std::span<const double> cloud_cover);
    /// Each column's cell and interpolation weights; the cells' land.
    void link_columns(const terrain::VoxelPlanet& planet);
    /// Solves the climate of those cells: every snapshot and the budget.
    void solve(const star::StarSystem& star, const ClimateMap* warm_start);
    /// Mean, range and permanent ice of each cell over the year.
    void year_statistics();
    /// Land, sea and sea ice of every snapshot at the mesh's vertices.
    void fill_vertices();

    // The steps of solve() and what they use (see climate_map_solver.cpp).
    /// What drives the climate: the starlight and the clouds.
    struct Forcing;
    /// The land and the sea as they are stepped.
    struct State;
    /// What the steps of a year read of the cells, and where they work.
    struct Year;
    /// Daily mean starlight at the middle of each step, steps × cells.
    [[nodiscard]] std::vector<double> insolation_table(const star::StarSystem& star) const;
    /// The starlight under the clouds' shade, and the infrared they hold back.
    [[nodiscard]] Forcing forcing(const star::StarSystem& star) const;
    /// Sets substeps_ within the stability limit of every state.
    void fit_substeps();
    [[nodiscard]] State initial_state(const star::StarSystem& star, const ClimateMap* warm_start) const;
    /// Runs whole years until the climate repeats itself (or the cap).
    void spin_up(const Forcing& forcing, State& state);
    [[nodiscard]] Year make_year() const;
    /// One year of sub-steps: its snapshots and its energy budget.
    void run_year(const Forcing& forcing, State& state, Year& year);
    // On this thread's part of the cells:
    /// the state kept as snapshot k,
    void record_snapshot(int k, const Forcing& forcing, State& state, Year& year, const detail::Part& part);
    /// the first half of a sub-step of step k: the starlight absorbed and the
    /// temperatures, with the cells' means in `mean`,
    void absorb(int k, const Forcing& forcing, const State& state, Year& year, std::vector<double>& mean,
                const detail::Part& part) const;
    /// and the second, once every mean is written: the heat exchanged between
    /// the cells, between land and sea and with space.
    void exchange(int k, const Forcing& forcing, State& state, Year& year, const std::vector<double>& mean,
                  const detail::Part& part) const;
    /// The global annual means of the year's budget.
    void sum_budget(const Year& year);
    /// Heat capacities of the land and of the sea's mixed layer, J/(m²·K).
    [[nodiscard]] double land_heat_capacity() const;
    [[nodiscard]] double sea_heat_capacity() const;
    /// Insulating thickness d(h) of sea ice h metres thick.
    [[nodiscard]] double insulation(double thickness_m) const;
    /// Sea surface temperature from its enthalpy, given the starlight it
    /// absorbs and the infrared held back (only needed under ice).
    [[nodiscard]] double sea_temperature(double enthalpy, double absorbed, double held_back) const;
    [[nodiscard]] double sea_albedo(double enthalpy) const;

    ClimateParams params_;
    double year_days_ = 0.0;
    double planet_radius_km_ = 0.0;
    int mesh_depth_ = 0;
    std::shared_ptr<const SurfaceMesh> mesh_;  ///< shared by copies
    int substeps_ = 1;
    std::vector<Cell> cells_;
    std::vector<ColumnLink> columns_;
    std::vector<double> land_;     ///< steps × cells
    std::vector<double> sea_;      ///< steps × cells
    std::vector<double> sea_ice_;  ///< steps × cells
    // At the mesh's vertices: the share of land and of sea around each, and
    // the samples above times that share (steps × vertices).
    std::vector<double> vertex_land_share_, vertex_sea_share_;
    std::vector<double> vertex_land_, vertex_sea_, vertex_sea_ice_;
    double land_area_ = 0.0;
    double absorbed_ = 0.0;
    double emitted_ = 0.0;
    double deep_ocean_ = 0.0;
    double cloud_shade_ = 0.0;
    double cloud_greenhouse_ = 0.0;
    std::vector<double> clouds_;   ///< steps × cells (empty = reference cover)
    bool converged_ = false;
    int spinup_years_ = 0;
};

}  // namespace sphorex::climate
