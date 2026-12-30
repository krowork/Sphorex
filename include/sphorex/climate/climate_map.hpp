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
//    thicken further. Below any ice at least 0.1 m thick the ocean brings
//    ocean_ice_flux_wm2 to its base (thinner, in proportion): the warmer
//    water that currents and upwelling carry there, which keeps the ice of
//    open seas seasonal. The sea's albedo
//    rises from albedo_ocean to albedo_ice as the ice thickens
//    (sea_ice_albedo_thickness_m).
//
// Tr = Σ_edges K_e (T̄'_n − T̄'_i) / A_i moves heat between cells (the
// discrete D·∇² of the zonal model) with T̄' = Z + a·(T̄ − Z): the cell's
// mean surface temperature T̄ = f_land·T_L + f_sea·T_sea, of which the
// zonal mean Z of its latitude (of bands one and a half cells wide) is
// carried in full and the departure from it only by a (anomaly_diffusion):
// the air carries heat polewards far better than it evens out a continent
// against the seas beside it. ν (coast_exchange_wm2k) exchanges heat
// between the land and the sea of a cell. Every term conserves energy, so
// the periodic state balances absorbed (plus the deep ocean's heat under
// the thickest ice) and emitted energy exactly.
//
// The model starts from the zonal model (which picks the warm or the
// snowball branch from initial_temperature_c), or from a previous climate,
// and runs whole years until one repeats the previous one. Transport is
// explicit, with as many sub-steps as its stability needs.
//
// The seas have currents (climate_map_ocean.cpp): Stommel's gyres, driven by
// the curl of the wind's stress (ClimateInputs::wind, or the pressure belts'
// winds) and solved once for the year, carry their water's heat between the
// cells; where the wind drives the top of the sea away from a coast, colder
// water rises (upwelling), whose heat the deep ocean gives back to the seas
// of the same latitudes over the next year.
//
// Ice sheets on land (a thickness per mesh cell, from Glaciation) are given
// to the constructor (ClimateInputs): they whiten the land and raise its surface.
//
// So are the clouds (a cover per cell and snapshot, from Precipitation; see
// solve_cloudy_climate() in cloudy_climate.hpp). The albedos and olr_a hold
// the mean effect of cloud_reference_cover; a cell's cover c changes, from
// there, the starlight it absorbs and the infrared it emits:
//      Q(1 − α) · (1 − a_c·c) / (1 − a_c·c_ref)    (shade: cloud_albedo a_c)
//      A + B·T − G_c·(c − c_ref)                    (greenhouse: cloud_greenhouse_wm2 G_c)
// Clouds therefore cool by day and in summer (shade) and warm in winter
// and polar night (greenhouse): cloudy tropics are cooler, cloudy
// high-latitude winters milder, clear subtropics and interiors sunnier.
// Without a cover every cell has the reference one: no change. With the
// clouds' kinds (ClimateInputs::cloud_shade and cloud_greenhouse) each of the
// two takes its own c: low layers shade more and warm less than the mean
// deck, high ice the other way round.
//
// Every column of the planet reads the mesh, interpolating linearly between
// the vertices of its cell so that there are no seams between the cells. A
// vertex has the mean of the cells around it: a land column reads the mean of
// their land temperatures (weighted by their land), a sea column of their sea; the surface temperature of land subtracts the lapse
// rate over the column's height and the ice on it.
#pragma once

#include "sphorex/climate/climate.hpp"
#include "sphorex/climate/yearly_field.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/column_planet.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace sphorex::climate {

namespace detail {
struct Moment;  // a time between two samples (src/sphorex/climate/detail.hpp)
}

class ClimateMap;

/// What a ClimateMap is solved from and under, apart from its planet and its
/// star: nothing by default. It is only read while the climate is solved.
struct ClimateInputs {
    /// A climate on the same mesh (e.g. before moving the sea, or one glacial
    /// step earlier) to start the spin-up from, at the season of t = 0 there:
    /// much faster.
    const ClimateMap* warm_start = nullptr;
    /// Thickness of the ice sheet on the land of each mesh cell (m of ice;
    /// empty = none, otherwise one value per cell).
    std::span<const double> land_ice_m = {};
    /// Cloud cover (0..1) of every snapshot and mesh cell, as
    /// Precipitation::cloud_cover() (null = the reference cover everywhere):
    /// a snapshot's cover holds over the step that starts there.
    const YearlyField<double>* cloud_cover = nullptr;
    /// The clouds' kinds, given with a cloud cover (null = as the cover
    /// says): the cover of the mean deck (cloud_albedo, cloud_greenhouse_wm2)
    /// that would shade as much, and that would hold back as much infrared,
    /// as the clouds there (clouds::CloudGenera::radiative_cover()). Of the same size.
    const YearlyField<double>* cloud_shade = nullptr;
    const YearlyField<double>* cloud_greenhouse = nullptr;
    /// The surface wind of every snapshot and mesh cell (m/s, tangent), as
    /// Precipitation::wind(): it drives the sea's currents and upwelling.
    /// Null: the mean winds of the pressure belts, the same all year.
    const YearlyField<Vec3>* wind = nullptr;
};

class ClimateMap {
public:
    /// Solves the climate of `planet` around `star`. Throws
    /// std::invalid_argument for parameters out of range or inputs of the
    /// wrong size.
    ClimateMap(const terrain::ColumnPlanet& planet, const star::StarSystem& star, const ClimateParams& params,
               const ClimateInputs& inputs = {});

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
    /// Every mesh cell, for a range-for.
    [[nodiscard]] IndexRange<MeshCellIndex> cells() const noexcept { return indices<MeshCellIndex>(cells_.size()); }
    [[nodiscard]] CellId cell_id(MeshCellIndex i) const { return mesh_->id(i); }
    [[nodiscard]] double cell_latitude(MeshCellIndex i) const { return cells_[i].latitude; }
    /// Share of the sphere's area (the cells sum to 1).
    [[nodiscard]] double cell_area(MeshCellIndex i) const { return cells_[i].area; }
    /// Share of the cell (by area) on land.
    [[nodiscard]] double land_fraction(MeshCellIndex i) const { return cells_[i].land; }
    /// Mean height of the cell's land above the sea (km), without ice.
    [[nodiscard]] double land_height_km(MeshCellIndex i) const { return cells_[i].land_height_km; }
    /// The four cells that share an edge with cell i.
    [[nodiscard]] std::array<MeshCellIndex, 4> cell_neighbors(MeshCellIndex i) const {
        const std::array<std::uint32_t, 4>& n = mesh_->neighbors(i);
        return {MeshCellIndex{n[0]}, MeshCellIndex{n[1]}, MeshCellIndex{n[2]}, MeshCellIndex{n[3]}};
    }
    /// Ice sheet on the cell's land (m of ice), as given to the constructor.
    [[nodiscard]] double land_ice_m(MeshCellIndex i) const { return cells_[i].land_ice_m; }
    /// True if a cloud cover was given; cloud_cover_sample() is then that
    /// cover, otherwise the reference one.
    [[nodiscard]] bool has_clouds() const noexcept { return clouds_.cell_count() > 0; }
    [[nodiscard]] double cloud_cover_sample(int k, MeshCellIndex i) const {
        return has_clouds() ? clouds_.sample(k, i) : params_.cloud_reference_cover;
    }

    // The state of every mesh cell through the year: samples_per_year()
    // snapshots (SampleKind::State, at t = k·year/samples).
    /// Land temperature at sea level (°C).
    [[nodiscard]] const YearlyField<double>& land() const noexcept { return land_; }
    /// Sea surface temperature (°C): water, or the top of the ice.
    [[nodiscard]] const YearlyField<double>& sea() const noexcept { return sea_; }
    /// Sea ice thickness (m).
    [[nodiscard]] const YearlyField<double>& sea_ice() const noexcept { return sea_ice_; }
    // What follows from them at snapshot k of cell i.
    /// Land surface temperature at the land's height and on its ice (°C).
    [[nodiscard]] double land_surface_sample(int k, MeshCellIndex i) const;
    /// Area-weighted mean of land and sea (°C).
    [[nodiscard]] double sample(int k, MeshCellIndex i) const;

    [[nodiscard]] double cell_temperature(double t_days, MeshCellIndex i) const;
    /// Annual mean, minimum and maximum of the cell's mean temperature.
    [[nodiscard]] double cell_annual_mean(MeshCellIndex i) const { return cells_[i].mean; }
    [[nodiscard]] double cell_annual_min(MeshCellIndex i) const { return cells_[i].min; }
    [[nodiscard]] double cell_annual_max(MeshCellIndex i) const { return cells_[i].max; }

    // Columns of the planet (same indices as ColumnPlanet::columns()).
    [[nodiscard]] std::size_t column_count() const noexcept { return columns_->size(); }
    /// Every column, for a range-for.
    [[nodiscard]] IndexRange<ColumnIndex> columns() const noexcept { return indices<ColumnIndex>(columns_->size()); }
    /// Mesh cell that contains the column: of the two it lies half in where the
    /// columns are turned against the mesh (depths of different parity), one.
    [[nodiscard]] MeshCellIndex column_cell(ColumnIndex column) const { return MeshCellIndex{(*columns_)[column].cell}; }
    /// Ice sheet on the column (m of ice), if it is land: its cell's, or the
    /// mean of those it lies in.
    [[nodiscard]] double column_ice_m(ColumnIndex column) const;
    /// True if the column was dry (no water above its rock) when the climate was built.
    [[nodiscard]] bool column_is_land(ColumnIndex column) const { return column_height_km_[column] >= 0.0; }
    /// Temperature at sea level (°C) at time t: of land for a land column,
    /// of the sea surface (water or ice) for a sea column.
    [[nodiscard]] double temperature(double t_days, ColumnIndex column) const;
    /// temperature() minus, on land, the lapse rate over the column's height
    /// and the ice sheet on it.
    [[nodiscard]] double surface_temperature(double t_days, ColumnIndex column) const;
    /// Sea ice thickness (m) at a sea column, 0 on land.
    [[nodiscard]] double sea_ice_thickness(double t_days, ColumnIndex column) const;
    /// Ice cover (0..1) of the column: sea ice, or snow and the ice sheet on land.
    [[nodiscard]] double ice(double t_days, ColumnIndex column) const;
    /// Annual mean, minimum and maximum of surface_temperature(), the mean of
    /// what it has above 0 °C (colder counts as 0), and the mean of ice() over
    /// the year.
    struct ColumnYear {
        double mean = 0.0;
        double min = 0.0;
        double max = 0.0;
        double warmth = 0.0;
        double ice_season = 0.0;
    };
    [[nodiscard]] ColumnYear column_year(ColumnIndex column) const;
    /// A field given per mesh cell (one value each, e.g. precipitation)
    /// at a column, interpolated across the mesh as the temperatures are.
    [[nodiscard]] double column_field(ColumnIndex column, std::span<const double> per_cell) const;
    /// column_field() of a field already at the vertices of mesh() (see
    /// SurfaceMesh::at_vertices()): faster for many columns.
    [[nodiscard]] double column_vertex_field(ColumnIndex column, const VertexField<double>& per_vertex) const {
        const ColumnLink& link = (*columns_)[column];
        double sum = 0.0;
        for (std::size_t v = 0; v < 4; ++v) sum += link.weight[v] * per_vertex[link.vertex[v]];
        return sum;
    }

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
    /// Annual mean heat (W/m², global) the ocean gives to the base of sea
    /// ice: params.ocean_ice_flux_wm2, and what the ice at its maximum
    /// thickness (params.sea_ice_max_m) loses. The periodic state balances
    /// absorbed + deep ocean = emitted.
    [[nodiscard]] double deep_ocean_wm2() const noexcept { return deep_ocean_; }
    // The sea's currents and upwelling (climate_map_ocean.cpp), driven by
    // ClimateInputs::wind.
    /// Surface current of the cell's sea (m/s, tangent to the sphere): the
    /// flow of the wind-driven layer (kCurrentDepthM deep) of its gyre. Zero
    /// on land, in cells that are less than half sea and without
    /// params.ocean_currents.
    [[nodiscard]] Vec3 ocean_current(MeshCellIndex i) const { return current_[i]; }
    /// Water that rises into the cell's mixed layer from below (m/s, ≥ 0),
    /// every snapshot: where the wind drives the top of the sea away from a
    /// coast (Ekman), times params.upwelling.
    [[nodiscard]] const YearlyField<double>& upwelling() const noexcept { return upwelling_; }
    /// Depth of the wind-driven layer whose flow the currents are (m).
    static constexpr double kCurrentDepthM = 500.0;
    /// Annual global mean (W/m² of sea) of the heat the upwelling takes from
    /// the seas, which the deep ocean gives back to the seas of the same
    /// latitudes (over the year after).
    [[nodiscard]] double upwelling_return_wm2() const noexcept { return upwelling_return_; }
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
        std::array<double, 4> coupling{};  ///< K_e / A_i, W/(m²·K)
        std::array<std::uint32_t, 4> corner{};    ///< the cells over its corners, or itself
        std::array<double, 4> corner_coupling{};  ///< as `coupling`, with those
        [[nodiscard]] double total_coupling() const {
            double sum = 0.0;
            for (std::size_t k = 0; k < 4; ++k) sum += coupling[k] + corner_coupling[k];
            return sum;
        }
        double mean = 0.0, min = 0.0, max = 0.0;
        double permanent_ice = 0.0;  ///< share of the cell under ice all year
    };
    struct ColumnLink {
        std::size_t cell = 0;                   ///< the mesh cell its middle is in, or on the edge of
        std::array<std::uint32_t, 4> vertex{};  ///< of that cell
        std::array<double, 4> weight{};         ///< of the vertices (sum to 1)
        std::array<std::uint32_t, 2> halves{};  ///< the cells its two triangles are in
        std::array<double, 2> half_area{};
    };

    /// How much colder than at sea level it is on land at a height, on top of
    /// an ice sheet (K).
    [[nodiscard]] double height_cooling(double height_km, double ice_m) const;
    /// Ice cover of the cell's land at sea-level land temperature T.
    [[nodiscard]] double land_ice_cover(const Cell& c, double land_temperature_c) const;
    /// The snapshots around time t.
    [[nodiscard]] detail::Moment moment(double t_days) const;
    /// A column's `field` at snapshot k (at the vertices, times `share`)
    /// over its `share` (per vertex).
    [[nodiscard]] double column_mean(int k, const ColumnLink& link, const YearlyField<double>& field,
                                     const VertexField<double>& share) const;
    /// Column value at snapshot k: land or sea, interpolated across the mesh.
    [[nodiscard]] double column_sample(int k, ColumnIndex column) const;
    [[nodiscard]] double column_sea_ice_sample(int k, ColumnIndex column) const;
    [[nodiscard]] double column_surface_sample(int k, ColumnIndex column) const;
    [[nodiscard]] double column_ice_sample(int k, ColumnIndex column) const;

    /// What solve() runs (climate_map_solver.cpp).
    class Solver;

    // Construction steps, in order (see climate_map.cpp).
    /// The surface cells at the climate depth, their neighbours and
    /// couplings.
    void build_mesh(const terrain::ColumnPlanet& planet, const ClimateInputs& inputs);
    /// Each column's cell and interpolation weights; the cells' land.
    void link_columns(const terrain::ColumnPlanet& planet, const ClimateMap* warm_start);
    /// The currents of the seas and their upwelling (climate_map_ocean.cpp).
    void build_ocean(const YearlyField<Vec3>* wind);
    /// Solves the climate of those cells: every snapshot and the budget.
    void solve(const star::StarSystem& star, const ClimateMap* warm_start);
    /// Mean, range and permanent ice of each cell over the year.
    void year_statistics();
    /// Land, sea and sea ice of every snapshot at the mesh's vertices.
    void fill_vertices();

    ClimateParams params_;
    double per_ice_transition_ = 0.0;  ///< 1 / ice_transition_k
    double per_ice_thickness_ = 0.0;   ///< 1 / sea_ice_albedo_thickness_m
    star::StarSystem star_;
    double year_days_ = 0.0;
    double planet_radius_km_ = 0.0;
    int mesh_depth_ = 0;
    std::shared_ptr<const SurfaceMesh> mesh_;  ///< shared with the warm start and by copies
    int substeps_ = 1;
    std::vector<Cell> cells_;
    /// The same for every planet of one depth: shared with the warm start and
    /// by copies.
    std::shared_ptr<const std::vector<ColumnLink>> columns_;
    std::vector<double> column_height_km_;  ///< above the sea; < 0 for sea columns
    YearlyField<double> land_, sea_, sea_ice_;
    // At the mesh's vertices: the share of land and of sea around each, and
    // the fields above times that share (one "cell" per vertex).
    VertexField<double> vertex_land_share_, vertex_sea_share_;
    YearlyField<double> vertex_land_, vertex_sea_, vertex_sea_ice_;
    double land_area_ = 0.0;
    double absorbed_ = 0.0;
    double emitted_ = 0.0;
    double deep_ocean_ = 0.0;
    double cloud_shade_ = 0.0;
    double cloud_greenhouse_ = 0.0;
    std::vector<std::array<double, 4>> ocean_flow_;  ///< per cell, in from the cells across its edges (m³/s; < 0 = out)
    YearlyField<double> upwelling_;
    std::vector<Vec3> current_;                        ///< per cell (m/s)
    double upwelling_return_ = 0.0;
    std::vector<double> upwelling_returns_;  ///< per cell, for the year after (W/m² of sea)
    YearlyField<double> clouds_;  ///< ClimateInputs::cloud_cover (no cells = the reference cover)
    YearlyField<double> kind_shade_, kind_held_;  ///< ClimateInputs::cloud_shade, cloud_greenhouse (no cells = clouds_)
    bool converged_ = false;
    int spinup_years_ = 0;
};

}  // namespace sphorex::climate
