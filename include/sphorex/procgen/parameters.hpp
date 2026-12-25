// Sphorex procgen — every planet parameter by name.
//
// PlanetConfig bundles all the inputs of a planet (tectonics, columns, sea,
// star, climate, ...). Each field has a stable dotted name, so tools can change
// any of them without recompiling:
//
//   seed = 42
//   plate_count = 14
//   relief.trench_depth_km = 8
//   grid.depth = 8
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
// (kIgnoredParameters in parameters.cpp). The files of a deep planet also
// hold those of its ground (deep_planet.hpp reads both), and the viewer's
// those of its own; the load_parameters() of a PlanetConfig alone skips them.
//
// Each parameter also says which models it feeds (Affects), and changed()
// tells from that which of them a change of configuration touches: so
// build_planet_models() knows what it can keep of the planet before.
#pragma once

#include "sphorex/climate/climate.hpp"
#include "sphorex/clouds/clouds.hpp"
#include "sphorex/surface/glaciation.hpp"
#include "sphorex/climate/precipitation.hpp"
#include "sphorex/surface/rivers.hpp"
#include "sphorex/star/moon.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/tectonics.hpp"
#include "sphorex/terrain/column_planet.hpp"

#include <cstdint>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace sphorex::procgen {

struct PlanetConfig {
    terrain::TectonicParams tectonics;
    /// The columns and the range of their relief.
    terrain::ColumnTerrainParams columns;
    /// Where the sea stands on the terrain.
    terrain::SeaLevel sea;
    /// Star, orbit and spin. Random values are drawn from tectonics.seed.
    star::StarSystemParams star_system;
    /// The moon, if any. Random values are drawn from tectonics.seed.
    star::MoonParams moon;
    /// Zonal energy balance climate driven by the star system.
    climate::ClimateParams climate;
    /// Ice sheets on land and the orbital cycles that drive them.
    surface::GlacialParams glacial;
    /// Winds, moisture and precipitation.
    climate::PrecipitationParams precipitation;
    /// How the clouds look (their pattern comes from tectonics.seed).
    clouds::CloudParams clouds;
    /// Snowpack, runoff, rivers and lakes.
    surface::RiverParams rivers;

    friend bool operator==(const PlanetConfig&, const PlanetConfig&) = default;
};

/// How the names of the parameters that the viewer once had start.
inline constexpr std::string_view kViewerPrefix = "viewer.";
/// How the names of the parameters of a deep planet start: those of its
/// ground (deep_planet.hpp), and those of how the viewer shows it.
inline constexpr std::string_view kDeepPrefix = "deep.";
/// Is the parameter one of the viewer's: how it shows a deep planet
/// (deep.pixels, deep.view.*, deep.heaps.*...), or one that starts with
/// kViewerPrefix? The libraries skip them in the files.
[[nodiscard]] bool is_viewer_parameter(std::string_view name);

/// The models a parameter feeds directly. What follows from them is not
/// listed: the climate is solved on the terrain and the sea under the star,
/// and the clouds, the rivers and the biomes follow the climate.
enum class Affects : std::uint16_t {
    None = 0,
    Terrain = 1 << 0,      ///< the plates, the grid and the vertical mapping
    Sea = 1 << 1,          ///< where the sea stands on the terrain
    Star = 1 << 2,         ///< the star, the orbit and the spin
    Moon = 1 << 3,
    Climate = 1 << 4,      ///< the climate and its precipitation
    CloudGenera = 1 << 5,  ///< the clouds' genera, which shade and warm the climate
    IceAge = 1 << 6,       ///< the ice age, when there is one
    Clouds = 1 << 7,       ///< how the clouds look
    Rivers = 1 << 8,       ///< the rivers and lakes
    Biomes = 1 << 9,       ///< the biomes
    All = (1 << 10) - 1,
};

[[nodiscard]] constexpr Affects operator|(Affects a, Affects b) noexcept {
    return static_cast<Affects>(static_cast<std::uint16_t>(a) | static_cast<std::uint16_t>(b));
}
[[nodiscard]] constexpr Affects operator&(Affects a, Affects b) noexcept {
    return static_cast<Affects>(static_cast<std::uint16_t>(a) & static_cast<std::uint16_t>(b));
}
constexpr Affects& operator|=(Affects& a, Affects b) noexcept { return a = a | b; }
/// Whether it holds any model.
[[nodiscard]] constexpr bool any(Affects a) noexcept { return a != Affects::None; }

/// What the climate is solved from: the terrain and its sea, the star, its
/// own parameters and the clouds' genera; and with an ice age, the ice age's.
[[nodiscard]] constexpr Affects climate_inputs(bool ice_age) noexcept {
    const Affects inputs = Affects::Terrain | Affects::Sea | Affects::Star | Affects::Climate | Affects::CloudGenera;
    return ice_age ? inputs | Affects::IceAge : inputs;
}

struct ParameterInfo {
    std::string name;
    std::string value;        ///< current value, as text
    std::string description;
    Affects affects = Affects::None;  ///< the models it feeds
};

/// The models fed by the parameters in which two configurations differ (None
/// when they are equal). A difference in a field without a name
/// (ClimateParams::bands, tolerance_k, ...) gives All.
[[nodiscard]] Affects changed(const PlanetConfig& a, const PlanetConfig& b);

/// Every parameter, with its current value, in a stable order.
[[nodiscard]] std::vector<ParameterInfo> list_parameters(const PlanetConfig& config);

/// Sets one parameter. Throws std::invalid_argument for an unknown name or a
/// value that cannot be parsed. Ranges are checked when the planet is built.
void set_parameter(PlanetConfig& config, std::string_view name, std::string_view value);

/// Parses "name=value" (spaces around '=' allowed) and sets it.
void set_parameter(PlanetConfig& config, std::string_view assignment);

/// Reads `name = value` lines. Throws std::invalid_argument (with the line
/// number) on the first bad line. Skips those of the viewer (kViewerPrefix)
/// and of a deep planet (kDeepPrefix).
void load_parameters(PlanetConfig& config, std::istream& in);

/// Writes every parameter as `name = value  # description`, which
/// load_parameters() reads back.
void save_parameters(const PlanetConfig& config, std::ostream& out);

}  // namespace sphorex::procgen
