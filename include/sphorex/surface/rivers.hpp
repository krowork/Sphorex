// Sphorex surface — rivers and lakes from the rain and the mountains' snow.
//
// Precipitation gives the rain and snow of every cell of the coarse climate
// mesh through the year; Rivers collects that water on the planet's own
// columns (much finer) and runs it down to the sea:
//
//  * Snowpack. Every land column gets, at each season, the precipitation and
//    the surface temperature of the climate (interpolated across the mesh;
//    the lapse rate makes mountains colder). Below
//    SnowParams::snow_temperature_c the
//    precipitation is snow and piles up as a snowpack; above it the snow
//    melts at SnowParams::melt_mm_per_degree_day. Mountains therefore store the winter's
//    snow and release it in spring and summer: their rivers swell then, not
//    when it rains. Snow that never melts (glaciers, ice sheets) feeds the
//    rivers at its yearly gain, spread over the year, as glaciers that flow
//    to warmer ground do.
//  * Runoff. Part of the rain and the melt evaporates or is transpired. A
//    potential evaporation grows with the temperature (pet_mm_per_day_per_k
//    above 0 °C) and Fu's form of the Budyko curve,
//        E/P = 1 + φ − (1 + φ^ω)^(1/ω),   φ = PET/P,
//    gives the share that evaporates: wet, cool lands shed most of their
//    water, dry, hot ones almost none. The rest is runoff. Of it,
//    baseflow_share seeps through the ground and reaches the rivers evenly
//    through the year (the dry season's flow); the rest runs off at once.
//  * Drainage. Every land column drains to one neighbour. A priority flood
//    from the sea (Barnes et al., 2014) fills every depression to its spill
//    point, so water always finds a way out: down the steepest way it has
//    and, from a closed basin, over its lowest rim. Columns more than
//    lake_min_depth_m under the filled level are lakes; shallower fills are
//    flats the rivers cross (on a real planet they would be silted up or
//    cut through).
//  * Lakes. A lake evaporates lake_evaporation_scale × PET from its whole
//    surface. When the water that reaches it is less, it does not overflow:
//    it is an endorheic (closed) lake, as large as its inflow can keep wet,
//    in the lowest part of its basin; the rest of the basin is a dry lake
//    bed. Otherwise it spills the difference over its outlet.
//  * Rivers. Discharge is the runoff of every column upstream (m³/s, annual
//    mean, and for each season with the shape of its own upstream input).
//    Columns whose discharge reaches a minimum are rivers, with a Strahler
//    order. The minimum follows the area of a column, which halves with each
//    bisection depth n of the grid: river_min_discharge_m3s at n = 12, twice
//    that at n = 11, four times at n = 10 (see min_discharge_m3s). Coarse grids keep
//    only the great rivers and fine ones add their tributaries, instead of
//    any wet column of a coarse grid being a river on its own rain.
//    A river also needs a basin: on a smooth slope the water runs down in
//    parallel strips one column wide, and a long strip carries as much as a
//    valley. The basin's mean width, its columns over the length of its
//    longest course, tells them apart: about 1 in a strip, several where
//    tributaries meet. A river starts where the width reaches
//    river_min_basin_width, and goes on downstream from there.
//
// The water does not take time to flow: seasons are the climate's, the
// rivers answer at once. Ice sheets on land (ClimateMap::land_ice_m) raise
// the surface the water flows on. The planet may have a lower sea than the
// one the climate was solved with (an ice age's, see Glaciation): the land
// it uncovers takes the climate of the sea over it.
#pragma once

#include "sphorex/climate/surface_climate.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace sphorex::surface {

struct RiverParams {
    double pet_mm_per_day_per_k = 0.2;     ///< potential evaporation per kelvin above 0 °C (≥ 0)
    double budyko_omega = 2.6;             ///< shape of the Budyko curve (> 1; higher = more evaporates)
    double baseflow_share = 0.4;           ///< share of the runoff that seeps through the ground and flows all year (0 … 1)
    double lake_evaporation_scale = 1.2;   ///< open water evaporates this times the potential (≥ 0)
    double lake_min_depth_m = 50.0;        ///< shallower fills are flats the water crosses, not lakes (≥ 0)
    double river_min_discharge_m3s = 1000.0;  ///< least annual discharge of a river at depth kReferenceDepth (≥ 0)
    double river_min_basin_width = 2.0;    ///< least mean width of the basin where a river starts, in columns (≥ 0; ≤ 1 = any)
    int seasons = 12;                      ///< seasonal discharges kept (1 … climate's samples)

    friend bool operator==(const RiverParams&, const RiverParams&) = default;
};

/// What a column holds.
enum class WaterKind : std::uint8_t {
    Sea,       ///< flooded column of the planet
    Land,      ///< dry land without a river
    River,     ///< discharge ≥ Rivers::min_discharge_m3s(), from a basin wide enough (see basin_width)
    Lake,      ///< a lake (it spills, or a wet closed lake)
    DryLake,   ///< bed of a closed basin its inflow cannot fill
};

[[nodiscard]] const char* to_string(WaterKind kind);

class Rivers {
public:
    static constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
    /// Grid depth n at which a river needs exactly river_min_discharge_m3s.
    static constexpr int kReferenceDepth = 12;

    /// Rivers of `planet` under its `climate` (which may have been solved with
    /// another sea level, see above). Throws std::invalid_argument for
    /// parameters out of range, no planet, an empty climate, or one of a
    /// planet of another size or with other columns. `snow`: when the
    /// precipitation is snow and how fast the snowpack melts; by default
    /// those of the climate's precipitation.
    Rivers(std::shared_ptr<const terrain::VoxelPlanet> planet, const climate::SurfaceClimate& climate,
           const RiverParams& params = {}, std::optional<climate::SnowParams> snow = std::nullopt);

    [[nodiscard]] const RiverParams& params() const noexcept { return params_; }
    [[nodiscard]] const climate::SnowParams& snow() const noexcept { return snow_; }
    [[nodiscard]] const terrain::VoxelPlanet& planet() const noexcept { return *planet_; }
    [[nodiscard]] std::size_t column_count() const noexcept { return columns_.size(); }
    /// Least annual discharge of a river on this planet's grid (m³/s):
    /// river_min_discharge_m3s · 2^(kReferenceDepth − n).
    [[nodiscard]] double min_discharge_m3s() const noexcept { return min_discharge_; }
    [[nodiscard]] int seasons() const noexcept { return seasons_; }
    [[nodiscard]] double year_days() const noexcept { return year_days_; }

    // Per column (same indices as VoxelPlanet::columns()).
    [[nodiscard]] WaterKind kind(std::size_t c) const { return columns_[c].kind; }
    /// Column the water flows to (a neighbour), or kNone for the sea and the
    /// end of a closed basin.
    [[nodiscard]] std::uint32_t receiver(std::size_t c) const { return columns_[c].receiver; }
    /// Level the depression fill gives the column (km): its own elevation,
    /// or the surface of the lake over it.
    [[nodiscard]] double water_level_km(std::size_t c) const { return columns_[c].level_km; }
    /// Surface of the lake over a lake column (km): the level of its fill, or
    /// in a closed basin lower, no higher than the dry bed around it. Its
    /// water_level_km() elsewhere.
    [[nodiscard]] double lake_level_km(std::size_t c) const { return columns_[c].lake_level_km; }
    /// Air cells of a lake column whose centre lies under lake_level_km(),
    /// filled by the lake (its top rock cell is a lake cell too, see
    /// PlanetCells), as the rock of a column that high would fill them; 0
    /// elsewhere.
    [[nodiscard]] std::uint32_t lake_shells(std::size_t c) const { return columns_[c].lake_shells; }
    /// Elevation the water flows on (km): rock plus land ice.
    [[nodiscard]] double surface_km(std::size_t c) const { return columns_[c].surface_km; }
    /// Area of the column (km²).
    [[nodiscard]] double area_km2(std::size_t c) const { return columns_[c].area_km2; }
    /// Annual precipitation (m of water), of it the snow, and the potential
    /// evaporation (m per year).
    [[nodiscard]] double precipitation_m(std::size_t c) const { return columns_[c].precipitation_m; }
    [[nodiscard]] double snowfall_m(std::size_t c) const { return columns_[c].snowfall_m; }
    [[nodiscard]] double potential_evaporation_m(std::size_t c) const { return columns_[c].pet_m; }
    /// Deepest snowpack of the year (m of water) and true if it never melts.
    [[nodiscard]] double peak_snowpack_m(std::size_t c) const { return columns_[c].peak_snow_m; }
    [[nodiscard]] bool permanent_snow(std::size_t c) const { return columns_[c].permanent_snow; }
    /// Local runoff (m of water per year; negative on a lake that loses more
    /// than it gets from the sky).
    [[nodiscard]] double runoff_m(std::size_t c) const { return columns_[c].runoff_m; }
    /// Annual mean discharge leaving the column (m³/s).
    [[nodiscard]] double discharge_m3s(std::size_t c) const { return columns_[c].discharge; }
    /// Discharge in season s (0 ≤ s < seasons(); season s starts at s·year/seasons).
    [[nodiscard]] double discharge_m3s(int s, std::size_t c) const {
        return static_cast<double>(seasonal_[static_cast<std::size_t>(s) * columns_.size() + c]);
    }
    /// Discharge at time t (days, periodic), interpolated between the
    /// middles of the seasons.
    [[nodiscard]] double discharge_at(double t_days, std::size_t c) const;
    /// Share of the discharge that fell as snow upstream (0..1).
    [[nodiscard]] double snowmelt_share(std::size_t c) const { return columns_[c].snow_share; }
    /// Land drained through the column, itself included (km²).
    [[nodiscard]] double catchment_km2(std::size_t c) const { return columns_[c].catchment_km2; }
    /// Mean width of the basin drained through the column, in columns: their
    /// number over that of the longest course down to it (≥ 1; 0 on the
    /// sea). Closed basins upstream do not count: their water stays there.
    [[nodiscard]] double basin_width(std::size_t c) const { return columns_[c].basin_width; }
    /// Strahler order of a river column (≥ 1), 0 elsewhere.
    [[nodiscard]] int strahler(std::size_t c) const { return columns_[c].strahler; }
    /// True if the water of the column never reaches the sea.
    [[nodiscard]] bool endorheic(std::size_t c) const { return columns_[c].endorheic; }

    // Totals.
    /// Discharge into the sea (m³/s), and the share of the land that drains there.
    [[nodiscard]] double discharge_to_sea_m3s() const noexcept { return to_sea_; }
    [[nodiscard]] double exorheic_land_share() const noexcept { return exorheic_share_; }
    /// Number of river and lake columns.
    [[nodiscard]] std::size_t river_columns() const noexcept { return river_count_; }
    [[nodiscard]] std::size_t lake_columns() const noexcept { return lake_count_; }
    /// The largest annual discharge of any column (m³/s).
    [[nodiscard]] double max_discharge_m3s() const noexcept { return max_discharge_; }

private:
    struct ColumnState {
        WaterKind kind = WaterKind::Land;
        std::uint32_t receiver = kNone;
        double surface_km = 0.0;
        double level_km = 0.0;
        double lake_level_km = 0.0;
        double area_km2 = 0.0;
        double precipitation_m = 0.0;
        double snowfall_m = 0.0;
        double pet_m = 0.0;
        double peak_snow_m = 0.0;
        bool permanent_snow = false;
        double runoff_m = 0.0;
        double discharge = 0.0;
        double snow_share = 0.0;
        double catchment_km2 = 0.0;
        double basin_width = 0.0;
        int strahler = 0;
        bool endorheic = false;
        std::uint32_t lake_shells = 0;
    };

    /// The water every column gives the rivers in each season (`input`,
    /// seasons × columns, m³/s) and the part of it that fell as snow, by the
    /// steps below, a block of columns at a time.
    void water_balance(const climate::SurfaceClimate& climate, std::vector<double>& input, std::vector<double>& snow_input);
    struct Block;
    /// The precipitation and the temperature of every step of the year.
    void read_weather(const climate::ClimateMap& climate, const std::vector<std::vector<double>>& rain_fields,
                      Block& block) const;
    /// The snow that piles up and melts, and the water that reaches the ground.
    void run_snowpack(Block& block);
    /// The runoff: the Budyko share that does not evaporate, of the rain, the
    /// melt and the yearly gain of snow that never melts (glacier flow).
    void run_off(const Block& block, std::vector<double>& input, std::vector<double>& snow_input);
    /// Priority flood: receivers, levels and the order (downstream first).
    std::vector<std::uint32_t> drain();
    /// Takes the water down to the sea, by the steps below, in order.
    void route(const std::vector<std::uint32_t>& order, const std::vector<double>& input,
               const std::vector<double>& snow_input);
    struct Flow;
    /// The depressions and what every column supplies.
    [[nodiscard]] Flow local_supply(const std::vector<std::uint32_t>& order, const std::vector<double>& input,
                                    const std::vector<double>& snow_input) const;
    /// Adds up the water downstream; finds the basins that do not spill and
    /// where the rivers run.
    void gather(const std::vector<std::uint32_t>& order, Flow& flow);
    /// The columns of the closed basins, and how much of each its lake covers.
    void close_basins(const std::vector<std::uint32_t>& order, Flow& flow);
    /// Kind, discharge and lake of every column, and the totals.
    void store_results(const Flow& flow);
    /// Strahler order of the rivers.
    void order_rivers(const std::vector<std::uint32_t>& order);

    /// The sea, or nowhere (kNone).
    [[nodiscard]] bool is_sea(std::uint32_t c) const;
    /// The column through which the water of a depression leaves it.
    [[nodiscard]] bool is_exit(const Flow& flow, std::uint32_t c) const;
    /// In a depression that does not spill (once close_basins() knows its exit).
    [[nodiscard]] static bool in_closed_basin(const Flow& flow, std::size_t c);
    /// Rain minus evaporation of a column as open water (m per year).
    [[nodiscard]] double lake_balance_m(const ColumnState& s) const;

    RiverParams params_;
    climate::SnowParams snow_;
    std::shared_ptr<const terrain::VoxelPlanet> planet_;
    double min_discharge_ = 0.0;
    int seasons_ = 1;
    double year_days_ = 0.0;
    std::vector<ColumnState> columns_;
    std::vector<float> seasonal_;  ///< seasons × columns (m³/s)
    double to_sea_ = 0.0;
    double exorheic_share_ = 0.0;
    double max_discharge_ = 0.0;
    std::size_t river_count_ = 0;
    std::size_t lake_count_ = 0;
};

}  // namespace sphorex::surface
