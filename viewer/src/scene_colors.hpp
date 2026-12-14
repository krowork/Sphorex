// Sphorex Viewer — the colours of the cells, of the clouds and of the rain.
#pragma once

#include "scene.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sphorex::viewer {

/// Kite index (0..23): the two base triangles of an octant that share the
/// hypotenuse C–V_i, i.e. the same major axis.
[[nodiscard]] int kite_index(CellId id);
/// Pair index (0..23): the two base triangles of an octant that share the leg
/// C–M_ij, i.e. the same edge midpoint.
[[nodiscard]] int pair_index(CellId id);

/// Colour of a cell for a colour mode.
[[nodiscard]] Rgba cell_color(CellId id, ColorMode mode, std::uint32_t num_shells);
/// Colour of a planet cell (rock or water) for a planet colour mode.
[[nodiscard]] Rgba planet_cell_color(const terrain::VoxelPlanet& planet, const terrain::Column& column,
                                     std::uint32_t shell, ColorMode mode);

/// Colour of the rain modes for a precipitation in mm per day: land from dry
/// sand through ochre and greens to dark forest green (darker = wetter), the
/// sea in one blue that brightens with the rain, and snow falling now white.
inline constexpr Rgba kSnowColor{238, 240, 250, 255};
[[nodiscard]] Rgba rain_color(double mm_per_day, bool water, bool snow = false);
/// Colour of a biome (the sea's is that of shallow water).
[[nodiscard]] Rgba biome_color(surface::Biome biome);
/// What the storms do to the weather of a column at the scene's moment, or
/// with the storms of `weather`.
struct StormEffect {
    double rain = 1.0;      ///< precipitation now over the model's
    double warmth_k = 0.0;  ///< temperature now over the model's (K)
};
[[nodiscard]] StormEffect storm_effect(const Scene& scene, std::size_t column);
[[nodiscard]] StormEffect storm_effect(const Scene& scene, std::size_t column,
                                       const std::optional<clouds::CloudField::Weather>& weather);

/// Per-cell precipitation for a rain colour mode at time t: mm per day now
/// (Rain) or m per year (RainYear); empty for other modes or no precipitation.
[[nodiscard]] std::vector<double> rain_field(const Scene& scene, ColorMode mode, double t_days);
/// Colour of a cell of planet column `column` for a climate colour mode at
/// time t (days). `rain`: the cells' rain_field() for the rain modes;
/// `storm` changes the rain and the temperature of the moment.
[[nodiscard]] Rgba climate_cell_color(const terrain::VoxelPlanet& planet, const climate::ClimateMap& climate,
                                      ColumnIndex column, std::uint32_t shell, double t_days, ColorMode mode,
                                      std::span<const double> rain = {}, const StormEffect& storm = {});

/// Colour (alpha = cover) of the clouds for a sample of them: white, a
/// little greyer where it rains.
[[nodiscard]] Rgba cloud_color(const clouds::CloudField::Sample& sample, clouds::CloudGenus genus);
/// The same for the high clouds of a sample (its high_cover and high_thickness).
[[nodiscard]] Rgba high_cloud_color(const clouds::CloudField::Sample& sample, clouds::CloudGenus genus);
/// Colour of the rain (blue) or snow (whitish) that falls through a cell,
/// more opaque the harder it falls. From the surface only its streaks are
/// seen (SceneRenderer::draw_clouds()).
[[nodiscard]] Rgba falling_color(double mm_per_day, bool snow);

/// Colour of a river (`snowmelt` 0..1 brightens it towards glacial
/// turquoise), frozen when `frozen`.
[[nodiscard]] Rgba river_color(double snowmelt, bool frozen);
/// Colour of a river, lake, dry lake, ice sheet or sea ice cell of column
/// `column` at time t (rivers and lakes freeze in the cold); `fallback` for
/// any other kind.
[[nodiscard]] Rgba water_cell_color(const Scene& scene, ColumnIndex column, procgen::CellKind kind, double t_days,
                                    Rgba fallback);
/// `color` with its alpha standing for how glossy the face is, from 0 =
/// matte (alpha 255) to 1 = water (alpha 0): the faces are opaque, and
/// faces.frag reads the alpha as the share of the star they mirror.
[[nodiscard]] Rgba with_gloss(Rgba color, double gloss);
/// How glossy a cell of column `column` holding `kind` is at time t: 1 for
/// the sea and for rivers and lakes that are not frozen, 0 for the rest.
[[nodiscard]] double water_gloss(const Scene& scene, ColumnIndex column, procgen::CellKind kind, double t_days);
/// Colour of cell `shell` of planet column `column` at time t for the
/// settings' colour mode, with the rivers, lakes and ice over it, and the
/// gloss of open water in its alpha (with_gloss()). `rain`:
/// the cells' rain_field() for the rain modes.
/// The longer one takes what the cell holds and the storms from its arguments
/// instead of the scene.
[[nodiscard]] Rgba planet_cell_display_color(const Scene& scene, ColumnIndex column, std::uint32_t shell,
                                             procgen::CellKind kind, double t_days, std::span<const double> rain,
                                             const std::optional<clouds::CloudField::Weather>& weather);
[[nodiscard]] Rgba planet_cell_display_color(const Scene& scene, ColumnIndex column, std::uint32_t shell,
                                             double t_days, std::span<const double> rain = {});

}  // namespace sphorex::viewer
