// Sphorex terrain — the whole planet in columns: the plates' relief, sampled
// once per column, and a sea over it.
//
// Each surface cell of a depth is a column, sampled at the area centroid of
// its triangle. It has the elevation of the relief there, and it is sea where
// that lies under the sea level. Both are exact, in km: the sea can stand at
// any elevation. The climate, the rivers and the biomes work on the columns;
// the ground of a metre is DeepTerrain's, from the same plates.
//
// The sea level is given as an elevation, or as the share of the surface to
// flood. The columns flood one by one as the sea rises, so a share is met to
// within half a column (or half of those that are as high as one another).
//
// A planet (ColumnPlanet) is a terrain (ColumnTerrain), which never changes
// once it is built, and a sea over it. Copies share the terrain, and so do
// the planets with the sea at another level (with_sea_level): moving the sea
// samples and copies nothing.
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/terrain/tectonics.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace sphorex::terrain {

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

/// The columns and the range of their relief: all of a ColumnTerrain's
/// inputs but the tectonics.
struct ColumnTerrainParams {
    int depth = 7;  ///< bisection depth: 48·2^depth columns
    /// true: the relief as the plates make it. false: clamped to
    /// [min_elevation_km, max_elevation_km].
    bool fit_elevation_range = true;
    double min_elevation_km = -11.0;
    double max_elevation_km = 9.0;

    friend bool operator==(const ColumnTerrainParams&, const ColumnTerrainParams&) = default;
};

/// One column of the terrain.
struct Column {
    SurfaceCell surface;    ///< its surface cell
    TerrainSample terrain;  ///< tectonic sample at the cell's centroid (its elevation within the fixed range, if any)
    std::array<std::uint32_t, 3> neighbors{};  ///< column indices across each edge
};

/// The relief of a planet in columns. It never changes once it is built;
/// planets share it (ColumnPlanet), each under its own sea.
class ColumnTerrain {
public:
    /// Throws std::invalid_argument for a depth out of range or an empty
    /// elevation range.
    ColumnTerrain(const TectonicPlanet& tectonics, const ColumnTerrainParams& params);

    [[nodiscard]] const ColumnTerrainParams& params() const noexcept { return params_; }
    [[nodiscard]] int depth() const noexcept { return params_.depth; }
    /// Physical radius of the planet (TectonicParams::planet_radius_km).
    [[nodiscard]] double planet_radius_km() const noexcept { return planet_radius_km_; }
    /// Columns sorted by the CellId of their surface cell: column i is
    /// surface_cells(depth())[i].
    [[nodiscard]] const std::vector<Column>& columns() const noexcept { return columns_; }
    /// Index of the column towards a direction (from the centre; any length
    /// but 0, which is +x).
    [[nodiscard]] std::size_t column_at(const Vec3& dir) const;
    /// Fraction of the surface, by area, whose column lies on continental crust.
    [[nodiscard]] double continental_fraction() const noexcept { return continental_fraction_; }

    /// Fraction of the surface, by area, whose columns lie under an elevation.
    [[nodiscard]] double flooded_fraction(double elevation_km) const;
    /// The sea level that floods the share of the surface nearest to
    /// `fraction`: halfway between the highest column it floods and the
    /// lowest it does not.
    [[nodiscard]] double level_flooding(double fraction) const;

private:
    ColumnTerrainParams params_;
    double planet_radius_km_ = 0.0;
    std::vector<Column> columns_;
    std::vector<double> sorted_elevations_;  ///< of the columns, ascending
    /// flooded_[k]: fraction of the surface of the k lowest columns (one more than columns).
    std::vector<double> flooded_;
    double continental_fraction_ = 0.0;
};

/// A terrain under a sea. Copies share the terrain, and so do the planets
/// with the sea at another level: moving the sea samples and copies nothing.
class ColumnPlanet {
public:
    /// Throws std::invalid_argument for a null terrain, an ocean fraction
    /// outside [0, 1] or an elevation that is not finite.
    ColumnPlanet(std::shared_ptr<const ColumnTerrain> terrain, const SeaLevel& sea);
    /// Builds the terrain too. Throws std::invalid_argument as both
    /// constructors do (the sea before the terrain is built).
    ColumnPlanet(const TectonicPlanet& tectonics, const ColumnTerrainParams& params, const SeaLevel& sea);

    [[nodiscard]] const ColumnTerrain& terrain() const noexcept { return *terrain_; }
    [[nodiscard]] const std::shared_ptr<const ColumnTerrain>& shared_terrain() const noexcept { return terrain_; }
    /// The sea as it was asked for; sea_level_km() is where it stands.
    [[nodiscard]] const SeaLevel& sea() const noexcept { return sea_; }

    /// The terrain's, which every model of the planet asks for.
    [[nodiscard]] int depth() const noexcept { return terrain_->depth(); }
    [[nodiscard]] double planet_radius_km() const noexcept { return terrain_->planet_radius_km(); }
    [[nodiscard]] const std::vector<Column>& columns() const noexcept { return terrain_->columns(); }
    [[nodiscard]] std::size_t column_at(const Vec3& dir) const { return terrain_->column_at(dir); }

    /// The same terrain under a sea at another level. Throws
    /// std::invalid_argument as the constructors do.
    [[nodiscard]] ColumnPlanet with_sea_level(const SeaLevel& sea) const;
    /// Whether they share their terrain and have the sea at the same level.
    /// Terrains built apart are different.
    friend bool operator==(const ColumnPlanet& a, const ColumnPlanet& b) noexcept {
        return a.terrain_ == b.terrain_ && a.sea_level_km_ == b.sea_level_km_;
    }

    /// Elevation of the sea's surface.
    [[nodiscard]] double sea_level_km() const noexcept { return sea_level_km_; }
    /// Fraction of the surface, by area, covered by water.
    [[nodiscard]] double ocean_fraction() const noexcept { return ocean_fraction_; }
    /// Whether the sea covers one of columns().
    [[nodiscard]] bool is_sea(const Column& column) const noexcept {
        return column.terrain.elevation_km < sea_level_km_;
    }

private:
    std::shared_ptr<const ColumnTerrain> terrain_;  ///< shared by copies
    SeaLevel sea_;
    double sea_level_km_ = 0.0;
    double ocean_fraction_ = 0.0;
};

}  // namespace sphorex::terrain
