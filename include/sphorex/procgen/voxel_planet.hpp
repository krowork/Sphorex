// Sphorex procgen — tectonic relief turned into Sphorex voxels.
//
// Each surface cell of the grid is a radial column. The column is sampled once
// (at the area centroid of its triangle) and filled with rock up to its
// elevation; the empty shells below the sea level hold water and the rest is
// air. Cells are never deformed: relief is the number of stacked rock cells.
//
// An elevation range is mapped linearly onto the radial span of the grid
// [r_min, radius]. By default the range is fitted to the generated terrain, so
// the lowest column has one rock shell and the highest one fills every shell:
// the relief always uses the whole grid. A fixed range can be given instead.
// The vertical exaggeration is then set by the grid's r_min and shell count.
//
// The map from elevation to radius can also be equalised: with equalization
// = 1 every shell holds the same share of the surface (the cumulative
// distribution of elevations becomes linear in radius), so the sea level can
// be placed in steps of 1/num_shells of the surface. With 0 the map is linear
// and shell counts are proportional to heights; values in between blend both.
//
// The sea level can be changed after the planet is built (set_sea_level,
// set_sea_shells): only the water in each column is recomputed, the terrain
// is not sampled again.
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/procgen/tectonics.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sphorex::procgen {

enum class Material : std::uint8_t { Air, Water, Rock };

[[nodiscard]] const char* to_string(Material material);

/// How the sea level is chosen.
struct SeaLevel {
    enum class Mode : std::uint8_t {
        Elevation,      ///< `value` is the sea level in km
        OceanFraction,  ///< `value` (0..1) is the fraction of the surface, by area, under water
    };
    Mode mode = Mode::Elevation;
    double value = 0.0;

    [[nodiscard]] static SeaLevel at_elevation(double km) { return {Mode::Elevation, km}; }
    [[nodiscard]] static SeaLevel ocean_fraction(double fraction) { return {Mode::OceanFraction, fraction}; }

    friend bool operator==(const SeaLevel&, const SeaLevel&) = default;
};

struct VoxelPlanetParams {
    GridConfig grid{.radius = 1.0, .r_min = 0.85, .num_shells = 40, .radial_mode = RadialMode::Linear, .depth = 7};
    /// true: map the terrain's own [lowest, highest] elevation onto the grid.
    /// false: map [min_elevation_km, max_elevation_km] (elevations outside
    /// it are clamped).
    bool fit_elevation_range = true;
    double min_elevation_km = -11.0;  ///< mapped to grid.r_min when not fitting
    double max_elevation_km = 9.0;    ///< mapped to grid.radius when not fitting
    /// 0 = linear (heights proportional) .. 1 = every shell holds the same area.
    double equalization = 0.5;
    SeaLevel sea;

    friend bool operator==(const VoxelPlanetParams&, const VoxelPlanetParams&) = default;
};

/// One radial column of the planet.
struct Column {
    SurfaceCell surface;     ///< surface cell (shell 0) of the column
    TerrainSample terrain;   ///< tectonic sample at the cell's centroid
    std::uint32_t rock_shells = 0;   ///< shells [0, rock_shells) are rock (always ≥ 1)
    std::uint32_t water_shells = 0;  ///< shells [rock_shells, rock_shells + water_shells) are water
    std::array<std::uint32_t, 3> neighbors{};  ///< column indices across each edge

    [[nodiscard]] Material material(std::uint32_t shell) const {
        if (shell < rock_shells) return Material::Rock;
        return shell < rock_shells + water_shells ? Material::Water : Material::Air;
    }
};

class VoxelPlanet {
public:
    /// Throws std::invalid_argument for an invalid grid, an empty elevation
    /// range or a sea level parameter out of range.
    VoxelPlanet(const TectonicPlanet& tectonics, const VoxelPlanetParams& params);

    [[nodiscard]] const VoxelPlanetParams& params() const noexcept { return params_; }
    [[nodiscard]] const SphorexGrid& grid() const noexcept { return grid_; }
    /// Columns sorted by the CellId of their surface cell.
    [[nodiscard]] const std::vector<Column>& columns() const noexcept { return columns_; }

    /// Moves the sea without rebuilding the terrain: recomputes the water of
    /// every column (cheap). params().sea is updated. Throws
    /// std::invalid_argument for an ocean fraction outside [0, 1].
    void set_sea_level(const SeaLevel& sea);
    /// Puts the sea exactly on the boundary above `count` shells (clamped to
    /// [0, num_shells]); params().sea becomes the matching elevation.
    void set_sea_shells(std::uint32_t count);
    /// Fraction of the surface that a sea `count` shells high would flood.
    [[nodiscard]] double flooded_fraction(std::uint32_t count) const;

    /// Number of shells (from the bottom) below the sea level.
    [[nodiscard]] std::uint32_t sea_shells() const noexcept { return sea_shells_; }
    /// Radius of the sea surface (a shell boundary) and its elevation.
    [[nodiscard]] double sea_radius() const;
    [[nodiscard]] double sea_level_km() const { return elevation_of(sea_radius()); }
    /// Fraction of the surface, by area, covered by water.
    [[nodiscard]] double ocean_fraction() const noexcept { return ocean_fraction_; }
    /// Fraction of the surface, by area, whose column lies on continental crust.
    [[nodiscard]] double continental_fraction() const noexcept { return continental_fraction_; }

    /// Index of the column of a cell (any shell), or nullopt if the cell does
    /// not belong to this grid's depth.
    [[nodiscard]] std::optional<std::size_t> column_index(CellId id) const;
    /// Material of a volumetric cell. Throws std::out_of_range if the cell does
    /// not belong to the grid.
    [[nodiscard]] Material material(CellId id) const;

    /// Elevation range actually mapped onto [r_min, radius].
    [[nodiscard]] double min_elevation_km() const noexcept { return min_elevation_; }
    [[nodiscard]] double max_elevation_km() const noexcept { return max_elevation_; }
    /// Mean thickness of one shell, in km (exact for a linear map).
    [[nodiscard]] double km_per_shell() const;

    /// Fraction of the surface, by area, below an elevation.
    [[nodiscard]] double area_below(double elevation_km) const;

    /// Monotonic map between elevation (km) and radius (see equalization).
    [[nodiscard]] double radius_of(double elevation_km) const;
    [[nodiscard]] double elevation_of(double radius) const;

private:
    [[nodiscard]] std::uint32_t shells_below(double radius) const;
    void flood(std::uint32_t sea_shells);

    VoxelPlanetParams params_;
    SphorexGrid grid_;
    std::vector<Column> columns_;
    std::vector<double> area_;               ///< surface area of each column, normalised to sum 1
    std::vector<double> sorted_elevations_;  ///< column elevations, ascending
    std::vector<double> cumulative_area_;    ///< area fraction below each sorted elevation's midpoint
    double min_elevation_ = 0.0;
    double max_elevation_ = 0.0;
    std::uint32_t sea_shells_ = 0;
    double ocean_fraction_ = 0.0;
    double continental_fraction_ = 0.0;
};

}  // namespace sphorex::procgen
