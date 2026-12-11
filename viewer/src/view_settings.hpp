// Sphorex Viewer — the settings of the view: the grid or the planet to build
// and how to show it. Free of any windowing dependency, like scene.hpp.
#pragma once

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <cstdint>

namespace sphorex::viewer {

/// How cells are coloured.
enum class ColorMode : std::uint8_t {
    Octant,        ///< 8 colours, one per octant
    BaseTriangle,  ///< 48 colours, one per base triangle
    Kite,          ///< pairs of base triangles sharing the hypotenuse C–V (24 kites)
    Pair,          ///< pairs of base triangles sharing the leg C–M (24 halves of octant faces)
    Shell,         ///< gradient by radial shell
    Bisection,     ///< octant hue, shade by the last bisection bit
    Random,        ///< stable pseudo-random colour per cell
    // Planet modes (fall back to Random when the planet is off).
    Terrain,       ///< land / sea floor by elevation, water by depth
    Elevation,     ///< hypsometric gradient of each cell's own elevation
    Plate,         ///< one colour per tectonic plate
    Crust,         ///< continental vs oceanic crust
    Boundary,      ///< nearest boundary type, fading with distance
    // Climate modes: they change with the time (see recolor_climate).
    Temperature,   ///< surface temperature now (climate map, lapse rate on land)
    Ice,           ///< terrain with the ice and snow cover of the moment
    Rain,          ///< precipitation now (snow whitened)
    RainYear,      ///< annual precipitation: deserts and wet lands
    Biome,         ///< biomes of the land, under the ice and snow of the moment
};
inline constexpr int kColorModeCount = 17;

/// Colour modes that show the storms passing.
[[nodiscard]] constexpr bool is_weather_color(ColorMode mode) {
    return mode == ColorMode::Temperature || mode == ColorMode::Rain;
}
/// Colour modes that follow the climate, and so the time.
[[nodiscard]] constexpr bool is_climate_color(ColorMode mode) {
    return mode == ColorMode::Temperature || mode == ColorMode::Ice || mode == ColorMode::Rain ||
           mode == ColorMode::RainYear || mode == ColorMode::Biome;
}

/// Hides the half of the ball whose cell centroids have a positive coordinate
/// along the chosen axis, exposing the inner shells.
enum class HemisphereCut : std::uint8_t { None, PositiveX, PositiveY, PositiveZ };
inline constexpr int kHemisphereCutCount = 4;

[[nodiscard]] const char* to_string(ColorMode mode);
[[nodiscard]] const char* to_string(HemisphereCut cut);
[[nodiscard]] const char* to_string(RadialMode mode);

/// Limits that keep the scene interactive.
inline constexpr int kMaxDepth = 14;
inline constexpr std::uint32_t kMaxShells = 255;  ///< shell boundaries are bytes in CloudFace

/// Coarser grids show no rivers: their columns are too large for a river to
/// be more than a patch of a few cells.
inline constexpr int kRiverMinDepth = 6;

struct ViewSettings {
    // Grid (Sphorex) parameters.
    int depth = 2;
    std::uint32_t num_shells = 3;
    RadialMode radial_mode = RadialMode::ConstantVolume;
    double radius = 1.0;
    double r_min = 0.0;

    // Presentation.
    int tessellation = 3;         ///< requested segments per curved edge
    double explode = 0.0;         ///< 0 = none; radial displacement in units of R
    double shrink = 1.0;          ///< 1 = none; each cell scaled about its centroid
    std::uint8_t octant_mask = 0xFF;  ///< bit k set = octant k visible
    HemisphereCut cut = HemisphereCut::None;
    int shell_filter = -1;        ///< -1 = all shells, otherwise only this shell
    ColorMode color_mode = ColorMode::BaseTriangle;

    // Procedural planet. When enabled, the grid above (depth, shells, radial
    // mode, r_min, radius) is the planet's grid: only rock and water cells are
    // shown, and only those that can be seen (exposed to air or to the cut).
    bool planet = false;
    /// Tectonics, vertical mapping and sea. Its grid (config.voxels.grid) is
    /// ignored: the grid fields above are used instead.
    procgen::PlanetConfig config;
    bool show_water = true;
    /// Rivers and lakes take over the planet's cells (see rivers_fit).
    bool show_rivers = true;
    /// Ice age: thousands of years of orbital cycles and ice sheets
    /// (climate::Glaciation) before the climate shown; 0 = none.
    double glacial_kyr = 0.0;
};

/// Grid settings that suit the planet (fine shells near the surface).
void apply_planet_grid_defaults(ViewSettings& settings);

/// The full planet configuration, with the grid taken from the settings.
[[nodiscard]] procgen::PlanetConfig planet_config(const ViewSettings& settings);
/// Stores a planet configuration, including its grid, into the settings.
void set_planet_config(ViewSettings& settings, const procgen::PlanetConfig& config);

/// True when the view leaves the ball whole: no cut, explosion, shrink,
/// shell filter or hidden octant.
[[nodiscard]] bool is_whole(const ViewSettings& settings);
/// True when the view leaves a planet whole, so clouds over it make sense.
[[nodiscard]] bool clouds_fit(const ViewSettings& settings);
/// Whether the rivers and lakes take over the planet's cells: on a planet
/// with settings.show_rivers, of depth kRiverMinDepth or finer.
[[nodiscard]] bool rivers_fit(const ViewSettings& settings);

}  // namespace sphorex::viewer
