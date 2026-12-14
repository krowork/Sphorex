// Sphorex terrain — tectonic relief turned into Sphorex voxels.
//
// Each surface cell of the grid is a radial column. The column is sampled once
// (at the area centroid of its triangle) and filled with rock up to its
// elevation; the empty shells below the sea level hold water and the rest is
// air. Cells are never deformed: relief is the number of stacked rock cells.
//
// The grid spans the elevations from the bottom of the relief to sky_km above
// its top: the relief, then the sky, where the air (and the clouds) are. The
// elevation range of the relief is by default fitted to the generated
// terrain, so the lowest column has one rock shell and the highest reaches
// the bottom of the sky; a fixed range can be given instead. The grid's
// radial span [r_min, radius] holds both at one scale (km per unit of radius),
// so adding sky adds shells rather than flattening the relief; the vertical
// exaggeration is set by the grid's r_min and shell count.
//
// The map from elevation to radius can also be equalised within the relief:
// with equalization = 1 every shell of the relief holds the same share of the
// surface (the cumulative distribution of elevations becomes linear in
// radius), so the sea level can be placed in steps of the surface. With 0 the
// map is linear and shell counts are proportional to heights; values in
// between blend both. The sky above is always linear.
//
// A planet is a terrain, which never changes once it is built, and a sea over
// it. Copies share the terrain, and so do the planets with the sea at another
// level (with_sea_level, with_sea_shells): moving the sea samples and copies
// nothing.
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/terrain/tectonics.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sphorex::terrain {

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
    GridConfig grid{.radius = 1.0, .r_min = 0.85, .num_shells = 70, .radial_mode = RadialMode::Linear, .depth = 7};
    /// true: map the terrain's own [lowest, highest] elevation onto the grid.
    /// false: map [min_elevation_km, max_elevation_km] (elevations outside
    /// it are clamped).
    bool fit_elevation_range = true;
    double min_elevation_km = -11.0;  ///< mapped to grid.r_min when not fitting
    double max_elevation_km = 9.0;    ///< top of the relief when not fitting
    /// Sky above the top of the relief (km, ≥ 0): air cells where clouds form.
    double sky_km = 12.0;
    /// 0 = linear (heights proportional) .. 1 = every shell holds the same area.
    double equalization = 0.5;
    SeaLevel sea;

    friend bool operator==(const VoxelPlanetParams&, const VoxelPlanetParams&) = default;
};

/// One radial column of the terrain. VoxelPlanet says what water it holds.
struct Column {
    SurfaceCell surface;     ///< surface cell (shell 0) of the column
    TerrainSample terrain;   ///< tectonic sample at the cell's centroid
    std::uint32_t rock_shells = 0;   ///< shells [0, rock_shells) are rock (always ≥ 1)
    std::array<std::uint32_t, 3> neighbors{};  ///< column indices across each edge
};

class VoxelPlanet {
public:
    /// Throws std::invalid_argument for an invalid grid, an empty elevation
    /// range or a sea level parameter out of range.
    VoxelPlanet(const TectonicPlanet& tectonics, const VoxelPlanetParams& params);

    [[nodiscard]] const VoxelPlanetParams& params() const noexcept { return params_; }
    [[nodiscard]] const Grid& grid() const noexcept { return terrain_->grid; }
    /// Physical radius of the planet (TectonicParams::planet_radius_km).
    [[nodiscard]] double planet_radius_km() const noexcept { return terrain_->planet_radius_km; }
    /// Columns sorted by the CellId of their surface cell.
    [[nodiscard]] const std::vector<Column>& columns() const noexcept { return terrain_->columns; }

    /// The same terrain under a sea at another level, which is its
    /// params().sea. Throws std::invalid_argument for an ocean fraction outside
    /// [0, 1].
    [[nodiscard]] VoxelPlanet with_sea_level(const SeaLevel& sea) const;
    /// The same terrain with the sea exactly on the boundary above `count`
    /// shells (clamped to [0, num_shells]); its params().sea is the matching
    /// elevation.
    [[nodiscard]] VoxelPlanet with_sea_shells(std::uint32_t count) const;
    /// Whether they share their terrain and have the sea at the same shell:
    /// then every cell holds the same. Planets built apart are different.
    friend bool operator==(const VoxelPlanet& a, const VoxelPlanet& b) noexcept {
        return a.terrain_ == b.terrain_ && a.sea_shells_ == b.sea_shells_;
    }
    /// Fraction of the surface that a sea `count` shells high would flood.
    [[nodiscard]] double flooded_fraction(std::uint32_t count) const;

    /// Number of shells (from the bottom) below the sea level.
    [[nodiscard]] std::uint32_t sea_shells() const noexcept { return sea_shells_; }
    /// Radius of the sea surface (a shell boundary) and its elevation.
    [[nodiscard]] double sea_radius() const;
    [[nodiscard]] double sea_level_km() const { return boundary_elevation_km(sea_shells_); }
    /// Fraction of the surface, by area, covered by water.
    [[nodiscard]] double ocean_fraction() const noexcept { return ocean_fraction_; }
    /// Fraction of the surface, by area, whose column lies on continental crust.
    [[nodiscard]] double continental_fraction() const noexcept { return terrain_->continental_fraction; }

    /// Index of the column of a cell (any shell), or nullopt if the cell does
    /// not belong to this grid's depth.
    [[nodiscard]] std::optional<std::size_t> column_index(CellId id) const;
    /// Shells of water over the rock of one of columns(): its shells
    /// [rock_shells, rock_shells + water_shells) are water.
    [[nodiscard]] std::uint32_t water_shells(const Column& column) const noexcept {
        return sea_shells_ > column.rock_shells ? sea_shells_ - column.rock_shells : 0;
    }
    /// Material of a shell of one of columns().
    [[nodiscard]] Material material(const Column& column, std::uint32_t shell) const noexcept {
        if (shell < column.rock_shells) return Material::Rock;
        return shell < sea_shells_ ? Material::Water : Material::Air;
    }
    /// Material of a volumetric cell. Throws std::out_of_range if the cell does
    /// not belong to the grid.
    [[nodiscard]] Material material(CellId id) const;

    /// Elevation range of the relief: from the grid's r_min to ground_radius().
    [[nodiscard]] double min_elevation_km() const noexcept { return terrain_->min_elevation; }
    [[nodiscard]] double max_elevation_km() const noexcept { return terrain_->max_elevation; }
    /// Top of the grid (km): the top of the relief plus the sky.
    [[nodiscard]] double top_elevation_km() const noexcept { return terrain_->top_elevation(); }
    /// Radius of the top of the relief, where the sky begins.
    [[nodiscard]] double ground_radius() const;
    /// Mean thickness of one shell, in km (exact for a linear map).
    [[nodiscard]] double km_per_shell() const;

    /// Fraction of the surface, by area, below an elevation.
    [[nodiscard]] double area_below(double elevation_km) const { return terrain_->area_below(elevation_km); }

    /// Monotonic map between elevation (km) and radius (see equalization),
    /// up to the top of the sky.
    [[nodiscard]] double radius_of(double elevation_km) const { return terrain_->radius_of(elevation_km); }
    [[nodiscard]] double elevation_of(double radius) const { return terrain_->elevation_of(radius); }
    /// elevation_of() the floor of shell `k` (k = num_shells: the top of the
    /// grid) and the middle of shell `shell`, from a table: elevation_of()
    /// inverts the map by bisection, too slow for every column or cell.
    [[nodiscard]] double boundary_elevation_km(std::uint32_t k) const { return terrain_->boundary_elevation.at(k); }
    [[nodiscard]] double shell_elevation_km(std::uint32_t shell) const { return terrain_->shell_elevation.at(shell); }

private:
    /// All but the sea.
    struct Terrain {
        Terrain(const TectonicPlanet& tectonics, const VoxelPlanetParams& params);

        [[nodiscard]] double top_elevation() const noexcept { return max_elevation + sky_km; }
        [[nodiscard]] double area_below(double elevation_km) const;
        [[nodiscard]] double radius_of(double elevation_km) const;
        [[nodiscard]] double elevation_of(double radius) const;
        /// Shells whose middle lies under a radius.
        [[nodiscard]] std::uint32_t shells_below(double radius) const;

        Grid grid;
        double planet_radius_km = 0.0;
        double sky_km = 0.0;
        double equalization = 0.0;
        std::vector<Column> columns;
        std::vector<double> area;               ///< surface area of each column, normalised to sum 1
        std::vector<double> sorted_elevations;  ///< column elevations, ascending
        std::vector<double> cumulative_area;    ///< area fraction below each sorted elevation's midpoint
        std::vector<double> boundary_elevation;  ///< elevation of each shell boundary (num_shells + 1)
        std::vector<double> shell_elevation;     ///< elevation of the middle of each shell
        /// flooded[k]: fraction of the surface, by area, whose rock is under k
        /// shells (num_shells + 2: every column's rock is under num_shells + 1).
        std::vector<double> flooded;
        double min_elevation = 0.0;
        double max_elevation = 0.0;
        double continental_fraction = 0.0;
    };

    /// Shells the sea fills at a level.
    [[nodiscard]] std::uint32_t sea_shells_of(const SeaLevel& sea) const;
    void flood(std::uint32_t sea_shells);

    VoxelPlanetParams params_;
    std::shared_ptr<const Terrain> terrain_;  ///< shared by copies
    std::uint32_t sea_shells_ = 0;
    double ocean_fraction_ = 0.0;
};

}  // namespace sphorex::terrain
