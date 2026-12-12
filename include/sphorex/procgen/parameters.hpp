// Sphorex procgen — every planet parameter by name.
//
// PlanetConfig bundles all the inputs of a planet (tectonics, grid, vertical
// mapping and sea). Each field has a stable dotted name, so tools can change
// any of them without recompiling:
//
//   seed = 42
//   plate_count = 14
//   relief.trench_depth_km = 8
//   grid.num_shells = 60
//   sea.mode = ocean_fraction      # or: elevation
//   sea.value = 0.7
//   spin.obliquity_deg = 30   # with orbit.random = false
//   moon.semi_major_axis_km = 200000
//   climate.olr_a_wm2 = 195   # stronger greenhouse
//   glacial.snowfall_m_per_year = 0.8
//   cycles.obliquity_amplitude_deg = 2
//
// Files use one `name = value` per line; `#` starts a comment.
//
// Names that older files hold are still read, though no longer listed or
// saved: rivers.snow_temperature_c and rivers.melt_mm_per_degree_day (now
// precip.*), glacial.melt_m_per_degree_day (converted to the same melt),
// reference_rate (divides the plate speeds), and some that are ignored
// (kIgnoredParameters in parameters.cpp). Files saved by the viewer also hold
// parameters of its own (kViewerPrefix), which load_parameters() skips.
#pragma once

#include "sphorex/climate/climate.hpp"
#include "sphorex/climate/clouds.hpp"
#include "sphorex/climate/glaciation.hpp"
#include "sphorex/climate/precipitation.hpp"
#include "sphorex/climate/rivers.hpp"
#include "sphorex/star/moon.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/tectonics.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace sphorex::procgen {

struct PlanetConfig {
    terrain::TectonicParams tectonics;
    terrain::VoxelPlanetParams voxels;
    /// Star, orbit and spin. Random values are drawn from tectonics.seed.
    star::StarSystemParams star_system;
    /// The moon, if any. Random values are drawn from tectonics.seed.
    star::MoonParams moon;
    /// Zonal energy balance climate driven by the star system.
    climate::ClimateParams climate;
    /// Ice sheets on land and the orbital cycles that drive them.
    climate::GlacialParams glacial;
    /// Winds, moisture and precipitation.
    climate::PrecipitationParams precipitation;
    /// How the clouds look (their pattern comes from tectonics.seed).
    climate::CloudParams clouds;
    /// Snowpack, runoff, rivers and lakes.
    climate::RiverParams rivers;

    friend bool operator==(const PlanetConfig&, const PlanetConfig&) = default;
};

/// How the names of the viewer's own parameters start.
inline constexpr std::string_view kViewerPrefix = "viewer.";

struct ParameterInfo {
    std::string name;
    std::string value;        ///< current value, as text
    std::string description;
};

/// Every parameter, with its current value, in a stable order.
[[nodiscard]] std::vector<ParameterInfo> list_parameters(const PlanetConfig& config);

/// Sets one parameter. Throws std::invalid_argument for an unknown name or a
/// value that cannot be parsed. Ranges are checked when the planet is built.
void set_parameter(PlanetConfig& config, std::string_view name, std::string_view value);

/// Parses "name=value" (spaces around '=' allowed) and sets it.
void set_parameter(PlanetConfig& config, std::string_view assignment);

/// Reads `name = value` lines. Throws std::invalid_argument (with the line
/// number) on the first bad line. Skips those of the viewer (kViewerPrefix).
void load_parameters(PlanetConfig& config, std::istream& in);

/// Writes every parameter as `name = value  # description`, which
/// load_parameters() reads back.
void save_parameters(const PlanetConfig& config, std::ostream& out);

}  // namespace sphorex::procgen
