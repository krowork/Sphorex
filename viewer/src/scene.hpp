// Sphorex Viewer — scene model.
//
// Converts Sphorex cells into render-ready data (triangle soup, edge segments,
// per-cell bounds) according to the current view settings, and performs ray
// picking against it. This file is deliberately free of any windowing or
// graphics dependency so it can be unit tested on its own; the raylib layer
// (renderer / app) only consumes the flat arrays produced here.
#pragma once

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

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
};
inline constexpr int kColorModeCount = 16;

/// True for the colour modes that follow the climate, and so the time.
/// Colour modes that show the storms passing.
[[nodiscard]] constexpr bool is_weather_color(ColorMode mode) {
    return mode == ColorMode::Temperature || mode == ColorMode::Rain;
}
[[nodiscard]] constexpr bool is_climate_color(ColorMode mode) {
    return mode == ColorMode::Temperature || mode == ColorMode::Ice || mode == ColorMode::Rain ||
           mode == ColorMode::RainYear;
}

/// Hides the half of the ball whose cell centroids have a positive coordinate
/// along the chosen axis, exposing the inner shells.
enum class HemisphereCut : std::uint8_t { None, PositiveX, PositiveY, PositiveZ };
inline constexpr int kHemisphereCutCount = 4;

[[nodiscard]] const char* to_string(ColorMode mode);
[[nodiscard]] const char* to_string(HemisphereCut cut);
[[nodiscard]] const char* to_string(RadialMode mode);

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
    /// (procgen::Glaciation) before the climate shown; 0 = none.
    double glacial_kyr = 0.0;
};

/// Grid settings that suit the planet (fine shells near the surface).
void apply_planet_grid_defaults(ViewSettings& settings);

/// Limits that keep the scene interactive.
inline constexpr int kMaxDepth = 14;
inline constexpr std::uint32_t kMaxShells = 128;
inline constexpr std::size_t kTriangleBudget = 3'000'000;
inline constexpr std::size_t kMaxVisibleCells = 1'000'000;

struct Rgba {
    std::uint8_t r = 255, g = 255, b = 255, a = 255;
};

/// The faces of a cell that are drawn: those that no cell next to it covers.
struct CellFaces {
    bool outer = true;
    bool inner = true;
    std::array<bool, 3> walls{true, true, true};  ///< in the order of SphericalTri::edge()
};

/// A cell as shown on screen. The displayed geometry is the Sphorex geometry
/// transformed by p' = pivot + offset + shrink · (p − pivot).
struct SceneCell {
    SphorexCell cell;
    Vec3 pivot;            ///< volumetric centroid (fixed point of the shrink)
    Vec3 offset;           ///< explosion displacement
    double shrink = 1.0;
    Rgba color;
    CellFaces faces;
    std::size_t first_triangle = 0;  ///< into Scene::positions (3 vertices per triangle)
    std::size_t triangle_count = 0;
    std::uint32_t column = 0;      ///< planet column (valid when Scene::planet is set)
    Vec3 bound_center;     ///< bounding sphere of the displayed geometry
    double bound_radius = 0.0;

    [[nodiscard]] Vec3 to_display(const Vec3& p) const { return pivot + offset + shrink * (p - pivot); }
    [[nodiscard]] Vec3 to_cell(const Vec3& p) const { return pivot + (p - pivot - offset) / shrink; }
};

/// Coarser grids show no rivers: their columns are too large for a river to
/// be more than a patch of a few cells.
inline constexpr int kRiverMinDepth = 6;

/// Translucent cells as drawn: a non-indexed triangle soup, as Scene's.
struct CellSoup {
    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<std::uint8_t> colors;

    [[nodiscard]] std::size_t vertex_count() const { return positions.size() / 3; }
};

/// The clouds as drawn: the cloud cells of Scene::planet_cells. Each
/// column's clouds take one colour from its sample (alpha = cover). Only the
/// faces in sight are built: the top and bottom of each column's clouds, and
/// the walls along the side, which show the step in cover from the cloudier
/// side where both columns have clouds. The rain and snow that fall from them
/// are built the same way, apart. Rebuilt with update_clouds() (the clouds
/// move).
struct CloudLayer : CellSoup {
    /// Its caps and walls are tessellated as the planet's cells, at most this much.
    static constexpr int kMaxTessellation = 3;
    int depth = 0;         ///< grid depth of its cells
    int tessellation = 0;  ///< segments per edge of its caps and walls
    /// Column across each edge of each column's triangle, in the order of
    /// SphericalTri::edge() (opposite a, b, c): the columns' neighbours.
    std::vector<std::array<std::uint32_t, 3>> across;
    CellSoup rain;  ///< the rain and snow cells under the clouds
    /// Times of the clouds shown (NaN before the first update).
    double t_days = std::numeric_limits<double>::quiet_NaN();
    double weather_days = std::numeric_limits<double>::quiet_NaN();

    /// No columns to put clouds over (no planet, or not built yet).
    [[nodiscard]] bool empty() const { return across.empty(); }
};

struct Scene {
    ViewSettings settings;        ///< settings actually used
    int tessellation_used = 1;    ///< settings.tessellation, less on fine grids and large scenes
    std::size_t cells_per_shell = 0;  ///< 48·2^n
    std::size_t total_cells = 0;      ///< 48·2^n·M
    std::vector<SceneCell> cells;     ///< visible cells only
    /// The planet as shown (set when settings.planet). In an ice age its sea
    /// is lowered by the ice sheets' water; glaciation->planet() keeps the
    /// sea of the settings.
    std::shared_ptr<const procgen::VoxelPlanet> planet;
    /// Star, orbit and spin of the planet (set when settings.planet).
    std::optional<procgen::StarSystem> star_system;
    /// Climate of the planet's land and sea under its star (set when settings.planet).
    std::shared_ptr<const procgen::ClimateMap> climate;
    /// Ice sheets and orbit after settings.glacial_kyr (set when it is > 0);
    /// then `climate` and `star_system` are those of that time.
    std::shared_ptr<const procgen::Glaciation> glaciation;
    /// Winds, moisture and precipitation of `climate` (set when settings.planet).
    std::shared_ptr<const procgen::Precipitation> precipitation;
    /// The clouds of `precipitation` as seen, from the planet's seed (set
    /// when settings.planet), and the cells that show them.
    std::shared_ptr<const procgen::CloudField> clouds;
    CloudLayer cloud_layer;
    /// Rivers and lakes of `precipitation` on the planet (set when
    /// settings.planet).
    std::shared_ptr<const procgen::Rivers> rivers;
    /// What every cell of the planet holds (set when settings.planet): its
    /// rock, sea and air, its rivers and lakes when they fit (rivers_fit),
    /// its ice sheets, its sea ice as last set by update_water() and its
    /// clouds as last set by update_clouds().
    std::optional<procgen::PlanetCells> planet_cells;
    /// Time (days) of the sea ice and of the river and lake colours (see update_water).
    double water_time_days = std::numeric_limits<double>::quiet_NaN();
    /// Time (days) shown by the climate colours and described for a cell, and
    /// what the storms do to its weather, if they show (see set_moment).
    double color_time_days = 0.0;
    std::optional<procgen::CloudField::Weather> weather;

    // Non-indexed triangle soup: 3 consecutive vertices per triangle.
    std::vector<float> positions;     ///< xyz
    std::vector<float> normals;       ///< xyz
    std::vector<std::uint8_t> colors; ///< rgba

    [[nodiscard]] std::size_t triangle_count() const { return positions.size() / 9; }
};

/// Triangle count of the faces of one cell at tessellation k; a cell that
/// reaches the centre (`to_centre`) has no inner cap and triangular walls.
[[nodiscard]] std::size_t triangles_per_cell(int k, const CellFaces& faces, bool to_centre);

/// The fewest segments per edge, up to `requested`, that keep the flat
/// triangles of a grid of this depth within kMaxSag of the sphere (as a
/// share of its radius): finer ones would not look any rounder.
inline constexpr double kMaxSag = 2e-4;
[[nodiscard]] int useful_tessellation(int depth, int requested);

/// Builds the scene. Throws std::invalid_argument for invalid grid
/// parameters and std::length_error if the visible cell count exceeds
/// kMaxVisibleCells. When `previous` holds a planet that differs from the
/// requested one only in its sea level, the planet is reused and only its
/// water is recomputed (no new terrain), and the climate is solved again
/// starting from the previous one. Climate colours show t = 0.
[[nodiscard]] Scene build_scene(const ViewSettings& settings, const Scene* previous = nullptr);

/// Colour of a cell for a colour mode.
[[nodiscard]] Rgba cell_color(CellId id, ColorMode mode, std::uint32_t num_shells);
/// Colour of a planet cell (rock or water) for a planet colour mode.
[[nodiscard]] Rgba planet_cell_color(const procgen::VoxelPlanet& planet, const procgen::Column& column,
                                     std::uint32_t shell, ColorMode mode);

/// Colour of the rain modes for a precipitation in mm per day: land from dry
/// sand through ochre and greens to dark forest green (darker = wetter), the
/// sea in one blue that brightens with the rain, and snow falling now white.
inline constexpr Rgba kSnowColor{238, 240, 250, 255};
[[nodiscard]] Rgba rain_color(double mm_per_day, bool water, bool snow = false);
/// What the storms do to the weather of a column at the scene's moment.
struct StormEffect {
    double rain = 1.0;      ///< precipitation now over the model's
    double warmth_k = 0.0;  ///< temperature now over the model's (K)
};
[[nodiscard]] StormEffect storm_effect(const Scene& scene, std::size_t column);

/// Per-cell precipitation for a rain colour mode at time t: mm per day now
/// (Rain) or m per year (RainYear); empty for other modes or no precipitation.
[[nodiscard]] std::vector<double> rain_field(const Scene& scene, ColorMode mode, double t_days);
/// Colour of a cell of planet column `column` for a climate colour mode at
/// time t (days). `rain`: the cells' rain_field() for the rain modes;
/// `storm` changes the rain and the temperature of the moment.
[[nodiscard]] Rgba climate_cell_color(const procgen::VoxelPlanet& planet, const procgen::ClimateMap& climate,
                                      std::size_t column, std::uint32_t shell, double t_days, ColorMode mode,
                                      std::span<const double> rain = {}, const StormEffect& storm = {});
/// Sets the moment the climate colours and describe_cell() show: the season
/// of time t, with the storms of `weather_days` if given.
void set_moment(Scene& scene, double t_days, std::optional<double> weather_days = std::nullopt);
/// Recolours the cells for time t when the colour mode follows the climate:
/// updates SceneCell::color and Scene::colors. Returns false (and changes no
/// colour) otherwise. Sets the moment (set_moment()) either way.
bool recolor_climate(Scene& scene, double t_days, std::optional<double> weather_days = std::nullopt);

/// True when the view leaves the planet whole (no cut, explosion, shrink,
/// shell filter or hidden octant), so clouds over it make sense.
[[nodiscard]] bool clouds_fit(const ViewSettings& settings);
/// Colour (alpha = cover) of the clouds for a sample of them: white, a
/// little greyer where it rains.
[[nodiscard]] Rgba cloud_color(const procgen::CloudField::Sample& sample);
/// Colour of the rain (blue) or snow (a bluish white) that falls through a
/// cell, more opaque the harder it falls.
[[nodiscard]] Rgba falling_color(double mm_per_day, bool snow);
/// Rebuilds the cloud cells, and those of their rain, for time t, with the clouds' pattern drawn at
/// `weather_days` (see procgen::CloudField). Returns false when there are
/// no columns to put clouds over.
bool update_clouds(Scene& scene, double t_days, double weather_days);

/// The clouds of one moment, ready to be shown: the two halves of
/// update_clouds(), so that the slow one can run on another thread.
struct CloudUpdate : CellSoup {
    std::vector<procgen::CloudField::Sample> samples;       ///< per column
    std::vector<std::array<std::uint32_t, 2>> shells;       ///< per column (PlanetCells::place_clouds)
    std::vector<procgen::CellKind> falling;                 ///< per column (PlanetCells::place_rain)
    CellSoup rain;                                          ///< as CloudLayer's
    double t_days = 0.0;
    double weather_days = 0.0;
};
/// Works out the clouds of time t; nothing when there are no columns to put
/// them over. Meanwhile another thread may call update_water() and
/// recolor_climate() on the scene, but neither replace it nor apply_clouds().
[[nodiscard]] std::optional<CloudUpdate> compute_clouds(const Scene& scene, double t_days, double weather_days);
/// Puts them in the scene they were worked out for.
void apply_clouds(Scene& scene, CloudUpdate update);
/// Gives the cloud and rain cells back to the air, until update_clouds().
void clear_clouds(Scene& scene);

/// Colour of a river (`snowmelt` 0..1 brightens it towards glacial
/// turquoise), frozen when `frozen`.
[[nodiscard]] Rgba river_color(double snowmelt, bool frozen);
/// Colour of a river, lake, dry lake, ice sheet or sea ice cell of column
/// `column` at time t (rivers and lakes freeze in the cold); `fallback` for
/// any other kind.
[[nodiscard]] Rgba water_cell_color(const Scene& scene, std::size_t column, procgen::CellKind kind, double t_days,
                                    Rgba fallback);
/// Colour of cell `shell` of planet column `column` at time t for the
/// settings' colour mode, with the rivers, lakes and ice over it. `rain`:
/// the cells' rain_field() for the rain modes.
[[nodiscard]] Rgba planet_cell_display_color(const Scene& scene, std::size_t column, std::uint32_t shell,
                                             double t_days, std::span<const double> rain = {});
/// Whether the rivers and lakes take over the planet's cells: on a planet
/// with settings.show_rivers, of depth kRiverMinDepth or finer.
[[nodiscard]] bool rivers_fit(const ViewSettings& settings);
/// What a cell of the planet's column holds (Scene::planet_cells).
[[nodiscard]] procgen::CellKind cell_kind(const Scene& scene, std::size_t column, std::uint32_t shell);
/// Whether a kind of cell is drawn as a solid cell of the planet: the opaque
/// kinds, but the sea and its ice when the water is hidden.
[[nodiscard]] bool drawn_solid(const ViewSettings& settings, procgen::CellKind kind);
/// Sets the sea ice of time t and recolours the top sea cells and the river
/// and lake cells (they freeze and thaw). Returns false (and changes
/// nothing) when there are none.
bool update_water(Scene& scene, double t_days);

/// The full planet configuration, with the grid taken from the settings.
[[nodiscard]] procgen::PlanetConfig planet_config(const ViewSettings& settings);
/// Stores a planet configuration, including its grid, into the settings.
void set_planet_config(ViewSettings& settings, const procgen::PlanetConfig& config);

/// Builds the planet described by the settings (grid + tectonics + sea).
[[nodiscard]] std::shared_ptr<const procgen::VoxelPlanet> build_planet(const ViewSettings& settings);
/// True if two configurations give the same terrain (they may differ in sea
/// level, in the star system and in the climate).
[[nodiscard]] bool same_terrain(const procgen::PlanetConfig& a, const procgen::PlanetConfig& b);
/// True if two configurations give the same climate (it depends on the land
/// and sea, the star and the climate parameters: on every parameter but
/// clouds.*, which only change how the clouds look).
/// `ice_age`: false when no ice age is run, so the glacial and orbital
/// cycle parameters (glacial.*, cycles.*) do not matter either.
[[nodiscard]] bool same_climate(const procgen::PlanetConfig& a, const procgen::PlanetConfig& b, bool ice_age = true);

/// Kite index (0..23): the two base triangles of an octant that share the
/// hypotenuse C–V_i, i.e. the same major axis.
[[nodiscard]] int kite_index(CellId id);
/// Pair index (0..23): the two base triangles of an octant that share the leg
/// C–M_ij, i.e. the same edge midpoint.
[[nodiscard]] int pair_index(CellId id);

struct PickResult {
    std::size_t cell_index = 0;  ///< into Scene::cells
    Vec3 point;                  ///< hit point in display space
    double distance = 0.0;       ///< along the ray
};

/// Closest cell hit by the ray origin + t·dir (t ≥ 0), if any.
[[nodiscard]] std::optional<PickResult> pick(const Scene& scene, const Vec3& origin, const Vec3& dir);

/// Debug check: maps a hit point back to Sphorex space, nudges it into the
/// cell and asks the core which cell contains it. Returns true if the core
/// agrees with the picked cell.
[[nodiscard]] bool verify_pick(const Scene& scene, const PickResult& hit);

/// Edge segments (pairs of display-space points) of one cell: the arcs of its
/// caps plus the three radial edges.
void append_cell_edges(const SceneCell& cell, int tessellation, std::vector<Vec3>& out);

/// Multi-line, human-readable description of a cell for the HUD.
[[nodiscard]] std::vector<std::string> describe_cell(const SceneCell& cell, const Scene& scene);

}  // namespace sphorex::viewer
