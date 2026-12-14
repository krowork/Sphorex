// Sphorex procgen — what every cell of the planet holds.
//
// The planet is one grid of cells, from the bottom of its relief to the top
// of its sky (VoxelPlanet). Every cell holds one kind of thing (CellKind),
// and the models of the planet take cells over, each from the one before:
//
//  * VoxelPlanet fills each column with rock up to its elevation, with sea
//    water up to the sea level, and with air above.
//  * Rivers turns the top rock cell of each river, lake and dry lake column
//    into a river, a lake or a dry lake bed, and a lake's air cells under its
//    level into lake water.
//  * The climate's ice sheets (ClimateMap::land_ice_m, those of an ice age)
//    take over the air over the ground of each land column, as thick as the
//    sheet: the cells whose middle is under its top.
//  * The climate's sea ice turns the top sea water cell of each column where
//    it covers at least kMinSeaIceCover of the sea into ice (floating ice is
//    mostly under the water, and much thinner than a cell). This changes
//    with time (set_sea_ice).
//  * CloudField turns air into cloud: in each column where the clouds cover
//    enough of the sky, the air cells from the condensation level over the
//    land or sea around (CloudField::ground_km, local_base_km) up through the
//    cloud's depth (CloudField::top_km), under the tropopause; none where the
//    column's own ground stands above that. A cloud rises from its edges
//    to its middle: no column's top is more than cloud_step_shells() over
//    that of a cloudy neighbour, or over its own base next to clear sky, so
//    that the clouds are heaps and not towers standing alone (the grid's
//    heights are many times its widths). This changes with time
//    (cloud_cells, set_clouds). Where it rains, the cloud's lowest cell and
//    the air under it turn into rain, or into snow where it is cold. Over
//    it, the high ice clouds take the air cells from their base
//    (CloudField::high_base_km) through their depth, where they cover enough
//    of the sky, above the cloud and under the tropopause.
//
// Every kind has its own properties (CellKindInfo). The models keep their
// own per-column data (a river's discharge, a cloud's cover...); PlanetCells
// says which cells they own.
#pragma once

#include "sphorex/cell_id.hpp"
#include "sphorex/climate/climate_map.hpp"
#include "sphorex/clouds/clouds.hpp"
#include "sphorex/surface/rivers.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace sphorex::procgen {

/// What a cell holds.
enum class CellKind : std::uint8_t {
    Air,
    Rock,
    Sea,      ///< the planet's sea water
    River,    ///< top cell of a river column
    Lake,     ///< top cell of a lake column, and its cells under the lake's level
    DryLake,  ///< top cell of a dry lake bed
    Cloud,    ///< air inside a cloud
    IceSheet, ///< ice of an ice sheet on land
    SeaIce,   ///< top sea water cell, frozen
    Rain,     ///< base of a cloud or air under it, with rain falling through it
    Snow,     ///< base of a cloud or air under it, with snow falling through it
};
inline constexpr int kCellKindCount = 11;

enum class Phase : std::uint8_t { Solid, Liquid, Gas };

/// The properties of a kind of cell.
struct CellKindInfo {
    const char* name;
    Phase phase;
    bool opaque;       ///< hides what is behind it (the gases do not)
    bool changes;      ///< changes with time (taken over and given back as the models run)
};

[[nodiscard]] const CellKindInfo& info(CellKind kind);
[[nodiscard]] const char* to_string(CellKind kind);

class PlanetCells {
public:
    /// The cells of `planet`, with the rivers and lakes of `rivers` (none
    /// when null; they must be of this planet), room for the clouds of
    /// `clouds` (none when null) and the ice of `climate` (none when null;
    /// a climate of this planet's columns, possibly with a higher sea, as
    /// an ice age's): its ice sheets, and room for its sea ice. No cloud
    /// and no sea ice is set yet. Throws std::invalid_argument for missing
    /// or mismatched models.
    PlanetCells(std::shared_ptr<const terrain::VoxelPlanet> planet,
                std::shared_ptr<const surface::Rivers> rivers = nullptr,
                std::shared_ptr<const clouds::CloudField> clouds = nullptr,
                std::shared_ptr<const climate::ClimateMap> climate = nullptr);

    [[nodiscard]] const terrain::VoxelPlanet& planet() const noexcept { return *planet_; }
    [[nodiscard]] const surface::Rivers* rivers() const noexcept { return rivers_.get(); }
    [[nodiscard]] const clouds::CloudField* clouds() const noexcept { return clouds_.get(); }
    [[nodiscard]] const climate::ClimateMap* climate() const noexcept { return climate_.get(); }
    [[nodiscard]] std::size_t column_count() const noexcept { return columns_; }
    [[nodiscard]] std::uint32_t num_shells() const noexcept { return shells_; }

    /// Kind of cell `shell` of column `column` (VoxelPlanet's column indices).
    [[nodiscard]] CellKind kind(std::size_t column, std::uint32_t shell) const {
        return kinds_[column * shells_ + shell];
    }
    /// Kind of a cell of the grid; throws std::out_of_range outside it.
    [[nodiscard]] CellKind kind(CellId id) const;
    /// Cells of each kind.
    [[nodiscard]] std::size_t count(CellKind kind) const { return counts_[static_cast<std::size_t>(kind)]; }

    // Clouds.
    /// Where each column's clouds are sampled (its centre); empty without clouds.
    [[nodiscard]] const std::vector<clouds::CloudField::Probe>& cloud_probes() const noexcept { return probes_; }
    /// What the storms of `weather` (of clouds()) do to the weather of a
    /// column; nothing without either.
    [[nodiscard]] clouds::CloudField::StormEffect storm_effect(
        ColumnIndex column, const std::optional<clouds::CloudField::Weather>& weather) const {
        return weather && !probes_.empty() ? weather->at(probes_[column]) : clouds::CloudField::StormEffect{};
    }
    /// Columns whose clouds cover less than this are clear.
    static constexpr double kMinCloudCover = 0.05;
    /// How much higher a cloud's top may be than its neighbour's, over the
    /// distance between them, as the grid draws them: 1 rises as high as
    /// wide, a heap.
    static constexpr double kCloudSlope = 1.0;
    /// That rise from one column to the next, in shells of the sky (≥ 1; 0
    /// without clouds).
    [[nodiscard]] std::uint32_t cloud_step_shells() const noexcept { return cloud_step_shells_; }
    /// The clouds of one moment over every column.
    struct CloudCells {
        std::vector<clouds::CloudField::Sample> samples;
        /// The cloud cells [first, end) of each column (first == end: none).
        std::vector<std::array<std::uint32_t, 2>> shells;
        /// What falls from each column's cloud: Rain, Snow (below
        /// SnowParams::snow_temperature_c at the surface; never
        /// without a climate), or Air where it is dry, with less than
        /// CloudParams::rain_from_mm_day. It falls through the cells from the
        /// ground or water up to the cloud's lowest one, where it forms, which
        /// turns into rain too: `shells` keeps the rest, which may be none.
        std::vector<CellKind> falling;
        /// The high cloud cells [first, end) of each column (first == end:
        /// none), above its cloud.
        std::vector<std::array<std::uint32_t, 2>> high;
    };
    /// The clouds at time t, their pattern drawn at `weather_days`
    /// (CloudField::frame), and their rain. This is the slow part of moving
    /// the clouds: it works on several threads, and only reads what never
    /// changes, so it may run on another thread while the sea ice or the
    /// clouds are set. Throws std::invalid_argument without clouds.
    [[nodiscard]] CloudCells cloud_cells(double t_days, double weather_days) const;
    /// The same for a frame of the clouds already worked out (CloudField::frame).
    [[nodiscard]] CloudCells cloud_cells(const clouds::CloudField::Frame& frame) const;
    /// The same for clouds already sampled, one per column (at
    /// cloud_probes()). Throws std::invalid_argument for a wrong count too.
    [[nodiscard]] CloudCells cloud_cells(std::vector<clouds::CloudField::Sample> samples, double t_days) const;
    /// Puts them in the air, in place of the previous ones: only the columns
    /// whose cells change are touched. Throws std::invalid_argument for a
    /// wrong count, cells that are not in a column's air, or high clouds that
    /// are not above the others. Gives the previous ones back, for the caller
    /// to let go of where it costs it least: they are large.
    CloudCells set_clouds(CloudCells clouds);
    /// Gives the cloud cells, and those of their rain, back to the air.
    void clear_clouds();
    /// Where the clouds of a sample would be over a column: its cloud cells
    /// (without the lowest one where it rains, as CloudCells::shells), its
    /// high cloud cells and what falls (as CloudCells). `probe`: where the
    /// sample was taken, anywhere over the column (its centre for
    /// cloud_cells()). Throws std::out_of_range for a column out of range.
    struct CloudRun {
        std::array<std::uint32_t, 2> cloud{};
        std::array<std::uint32_t, 2> high{};
        CellKind falling = CellKind::Air;
    };
    [[nodiscard]] CloudRun cloud_run(ColumnIndex column, const clouds::CloudField::Sample& sample,
                                     const clouds::CloudField::Probe& probe, double t_days) const;
    /// The first cell of a column over its rock, water and ice: of its air.
    [[nodiscard]] std::uint32_t ground_shell(std::size_t column) const { return ground_[column]; }
    /// The clouds of a column as set: its sample and its cloud cells
    /// [first, end) (first == end: clear).
    [[nodiscard]] const clouds::CloudField::Sample& cloud(std::size_t column) const { return samples_[column]; }
    [[nodiscard]] std::array<std::uint32_t, 2> cloud_shells(std::size_t column) const { return cloud_shells_[column]; }
    /// Its high cloud cells [first, end) (first == end: none).
    [[nodiscard]] std::array<std::uint32_t, 2> high_cloud_shells(std::size_t column) const {
        return high_shells_[column];
    }
    /// What falls from a column's cloud as set (Rain, Snow or Air), and the
    /// cells [first, end) it falls through (first == end: none).
    [[nodiscard]] CellKind falling(std::size_t column) const { return falling_[column]; }
    [[nodiscard]] std::array<std::uint32_t, 2> rain_shells(std::size_t column) const {
        return rain_shells(column, falling_[column], cloud_shells_[column]);
    }
    /// The same for what cloud_cells() gave a column.
    [[nodiscard]] std::array<std::uint32_t, 2> rain_shells(std::size_t column, CellKind falling,
                                                           const std::array<std::uint32_t, 2>& cloud) const {
        if (falling == CellKind::Air) return {0u, 0u};
        return {ground_[column], cloud[0]};
    }

    // Ice.
    /// Ice sheet cells [first, end) of a column (first == end: none).
    [[nodiscard]] std::array<std::uint32_t, 2> ice_sheet_shells(std::size_t column) const {
        return ice_sheet_shells_[column];
    }
    /// Columns whose sea ice covers less than this keep their water open.
    static constexpr double kMinSeaIceCover = 0.5;
    /// Freezes the top sea cell of the columns with sea ice at time t, and
    /// thaws the others. Throws std::invalid_argument without a climate.
    void set_sea_ice(double t_days) { toggle_sea_ice(sea_ice_changes(t_days)); }
    /// The two halves of set_sea_ice: the columns whose top sea cell freezes
    /// or thaws to get to time t, and the change itself. sea_ice_changes() is
    /// the slow one, and may run on another thread while the clouds are set
    /// (but not while the sea ice is).
    [[nodiscard]] std::vector<std::uint32_t> sea_ice_changes(double t_days) const;
    void toggle_sea_ice(std::span<const std::uint32_t> columns);
    /// Gives the sea ice cells back to the sea.
    void clear_sea_ice();
    /// The sea ice cell of a column, or num_shells() when it has none.
    [[nodiscard]] std::uint32_t sea_ice_shell(std::size_t column) const { return sea_ice_shell_[column]; }
    /// Rivers and lakes are frozen over where the surface is colder than this
    /// (°C): moving water takes some frost to freeze.
    static constexpr double kFreshWaterFreezingC = -2.0;
    /// Whether the river or lake of a column is frozen over at time t; false
    /// for any other column, and without a climate. Its cells keep their kind.
    [[nodiscard]] bool fresh_water_frozen(double t_days, ColumnIndex column) const;

private:
    CellKind& at(std::size_t column, std::uint32_t shell) { return kinds_[column * shells_ + shell]; }
    void set(std::size_t column, std::uint32_t shell, CellKind kind);
    /// The first cell whose floor lies at or above an elevation.
    [[nodiscard]] std::uint32_t shell_above(double km) const;
    /// Height of the tropopause, which no cloud rises above (km).
    [[nodiscard]] double ceiling_km() const;
    /// Lowers the tops of the clouds of every column (`shells` of `clouds`)
    /// so that none rises more than cloud_step_shells() over a cloudy
    /// neighbour's, or over its own base next to a clear one; none loses its
    /// lowest cell.
    void shape_clouds(CloudCells& clouds) const;

    std::shared_ptr<const terrain::VoxelPlanet> planet_;
    std::shared_ptr<const surface::Rivers> rivers_;
    std::shared_ptr<const clouds::CloudField> clouds_;
    std::shared_ptr<const climate::ClimateMap> climate_;
    std::size_t columns_ = 0;
    std::uint32_t shells_ = 0;
    std::vector<CellKind> kinds_;  ///< columns × shells
    std::vector<std::uint32_t> ground_;  ///< first shell of air (or cloud, or rain) of each column; never changes
    std::array<std::size_t, kCellKindCount> counts_{};
    std::vector<clouds::CloudField::Probe> probes_;
    std::vector<clouds::CloudField::Sample> samples_;
    std::vector<std::array<std::uint32_t, 2>> cloud_shells_;
    std::vector<CellKind> falling_;
    std::vector<std::array<std::uint32_t, 2>> high_shells_;
    std::vector<std::array<std::uint32_t, 2>> ice_sheet_shells_;
    std::vector<std::uint32_t> sea_ice_shell_;  ///< num_shells(): none
    std::uint32_t cloud_step_shells_ = 0;
};

}  // namespace sphorex::procgen
