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
//  * CloudField turns air into cloud: in each column where the clouds cover
//    enough of the sky, the air cells from the condensation level over its
//    ground or water (CloudField::cloud_base_km) up through the cloud's depth
//    (cloud_depth_km), under the tropopause. This changes with time
//    (set_clouds).
//
// Every kind has its own properties (CellKindInfo). The models keep their
// own per-column data (a river's discharge, a cloud's cover...); PlanetCells
// says which cells they own.
#pragma once

#include "sphorex/cell_id.hpp"
#include "sphorex/procgen/clouds.hpp"
#include "sphorex/procgen/rivers.hpp"
#include "sphorex/procgen/voxel_planet.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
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
};
inline constexpr int kCellKindCount = 7;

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
    /// when null; they must be of this planet) and room for the clouds of
    /// `clouds` (none when null). No cloud is set yet. Throws
    /// std::invalid_argument for missing or mismatched models.
    PlanetCells(std::shared_ptr<const VoxelPlanet> planet, std::shared_ptr<const Rivers> rivers = nullptr,
                std::shared_ptr<const CloudField> clouds = nullptr);

    [[nodiscard]] const VoxelPlanet& planet() const noexcept { return *planet_; }
    [[nodiscard]] const Rivers* rivers() const noexcept { return rivers_.get(); }
    [[nodiscard]] const CloudField* clouds() const noexcept { return clouds_.get(); }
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
    [[nodiscard]] const std::vector<CloudField::Probe>& cloud_probes() const noexcept { return probes_; }
    /// Columns whose clouds cover less than this are clear.
    static constexpr double kMinCloudCover = 0.05;
    /// Puts the clouds of a sample per column (of cloud_probes(), e.g. from
    /// CloudField::sample at one frame) into the air cells, in place of the
    /// previous ones. Throws std::invalid_argument for a wrong count.
    void set_clouds(std::span<const CloudField::Sample> samples);
    /// set_clouds with the samples of the clouds at time t, their pattern
    /// drawn at `weather_days` (CloudField::frame).
    void set_clouds(double t_days, double weather_days);
    /// Gives the cloud cells back to the air.
    void clear_clouds();
    /// The clouds of a column as set: its sample and its cloud cells
    /// [first, end) (first == end: clear).
    [[nodiscard]] const CloudField::Sample& cloud(std::size_t column) const { return samples_[column]; }
    [[nodiscard]] std::array<std::uint32_t, 2> cloud_shells(std::size_t column) const { return cloud_shells_[column]; }

private:
    CellKind& at(std::size_t column, std::uint32_t shell) { return kinds_[column * shells_ + shell]; }
    void set(std::size_t column, std::uint32_t shell, CellKind kind);

    std::shared_ptr<const VoxelPlanet> planet_;
    std::shared_ptr<const Rivers> rivers_;
    std::shared_ptr<const CloudField> clouds_;
    std::size_t columns_ = 0;
    std::uint32_t shells_ = 0;
    std::vector<CellKind> kinds_;  ///< columns × shells
    std::array<std::size_t, kCellKindCount> counts_{};
    std::vector<CloudField::Probe> probes_;
    std::vector<CloudField::Sample> samples_;
    std::vector<std::array<std::uint32_t, 2>> cloud_shells_;
};

}  // namespace sphorex::procgen
