// Sphorex Viewer — scene model.
//
// Converts Sphorex cells into render-ready data (triangle soup, edge segments,
// per-cell bounds) according to the current view settings. This file is
// deliberately free of any windowing or graphics dependency so it can be unit
// tested on its own; the raylib layer (renderer / app) only consumes the flat
// arrays produced here.
//
// The settings are in view_settings.hpp; what changes with the time, in
// scene_layers.hpp; the colours, in scene_colors.hpp; and picking and
// describing cells, in scene_pick.hpp.
#pragma once

#include "view_settings.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace sphorex::viewer {

/// Limits that keep the scene interactive.
inline constexpr std::size_t kTriangleBudget = 3'000'000;
inline constexpr std::size_t kMaxVisibleCells = 16'000'000;  ///< a planet of depth 16 shows ~5.8 M

inline constexpr double kRadToDeg = 180.0 / kPi;  ///< one radian, in degrees

struct Rgba {
    std::uint8_t r = 255, g = 255, b = 255, a = 255;

    friend bool operator==(const Rgba&, const Rgba&) = default;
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
    VolumeCell cell;
    Vec3 pivot;            ///< volumetric centroid (fixed point of the shrink)
    Vec3 offset;           ///< explosion displacement
    double shrink = 1.0;
    CellFaces faces;
    std::size_t first_triangle = 0;  ///< into SceneGeometry::positions (3 vertices per triangle)
    std::size_t triangle_count = 0;
    std::uint32_t column = 0;      ///< planet column (valid when the scene has a planet)
    /// Of water (drawn_as_water()): the water cells from it down to the
    /// ground, itself included, up to kMaxWaterShells; it lets through less
    /// the more there are. 0: not water.
    std::uint8_t water_shells = 0;
    static constexpr std::uint8_t kMaxWaterShells = 15;
    Vec3 bound_center;     ///< bounding sphere of the displayed geometry
    double bound_radius = 0.0;

    [[nodiscard]] Vec3 to_display(const Vec3& p) const { return pivot + offset + shrink * (p - pivot); }
    [[nodiscard]] Vec3 to_cell(const Vec3& p) const { return pivot + (p - pivot - offset) / shrink; }
};

/// Consecutive cells of a scene, which the grid's order keeps close together,
/// and a sphere that holds what is displayed of them: pick() skips them at once.
struct CellBlock {
    static constexpr std::size_t kCells = 256;
    std::size_t first = 0;  ///< cells [first, end)
    std::size_t end = 0;
    Vec3 bound_center;
    double bound_radius = 0.0;
};

/// A face of a run of translucent cells [first, end) of a planet column. The
/// GPU works out its geometry from this and the column's triangle (see
/// renderer.cpp), so this is all that is sent when the clouds move. Its layout
/// is that of the vertex buffer.
struct CloudFace {
    /// `streaks`: the bit of snow (else rain) and, under it, how opaque the
    /// moving streaks drawn over the face are, from 0 = none to kMaxStreaks.
    static constexpr std::uint8_t kSnow = 0x80, kMaxStreaks = 0x7F;

    float column = 0.0f;  ///< planet column (a float, as raylib's attributes; exact up to 2^24)
    Rgba color;           ///< clear (alpha 0) if it goes away with the clouds before
    /// Of a wall: its edge of the column's triangle (SphericalTri::edge()). Of
    /// the caps: 0; one CloudFace stands for both, at the two ends of the run.
    std::uint8_t side = 0;
    std::uint8_t first = 0;
    std::uint8_t end = 0;
    std::uint8_t streaks = 0;  ///< of the rain's walls (see kSnow); 0 on the clouds and the caps
    Rgba before;  ///< colour it fades from: that of the clouds before, clear if they had no such face

    friend bool operator==(const CloudFace&, const CloudFace&) = default;
};
static_assert(sizeof(CloudFace) == 16 && kMaxShells < 256);

/// Translucent cells as drawn.
struct CloudFaces {
    std::vector<CloudFace> caps;   ///< top and bottom together, by column
    std::vector<CloudFace> walls;  ///< by column
    /// The faces of each block of columns (see cloud_block_columns()), to
    /// draw only the blocks in sight.
    struct Block {
        std::uint32_t caps_end = 0;  ///< its caps go from the end of the block before to this one
        std::uint32_t walls_end = 0;
        std::uint8_t first = 255;  ///< shells [first, end) its cells are in (none when first >= end)
        std::uint8_t end = 0;
    };
    std::vector<Block> blocks;
};

/// Consecutive columns in each CloudFaces::Block: those of a triangle of a
/// coarser grid, so they are next to each other.
[[nodiscard]] constexpr std::size_t cloud_block_columns(std::size_t column_count) {
    constexpr std::size_t kMaxBlocks = 48u << 5;
    return column_count <= kMaxBlocks ? 1 : column_count / kMaxBlocks;
}
/// The blocks of so many columns.
[[nodiscard]] constexpr std::size_t cloud_block_count(std::size_t column_count) {
    const std::size_t per_block = cloud_block_columns(column_count);
    return (column_count + per_block - 1) / per_block;
}

/// The planet's columns at a coarser depth, which the view from afar draws
/// instead of the planet's own where these would be smaller than a pixel.
/// The grid bisects its triangles, so coarse column j holds the planet's
/// columns [j << shift, (j + 1) << shift); it shows the cells of one of them,
/// representative(j), as a pixel shows what is at one point of it.
struct CoarseLevel {
    int depth = 0;
    int shift = 0;  ///< the planet's depth less this one
    std::vector<SphericalTri> tris;  ///< of each column (unit), as surface_cells(depth)
    /// Column across each edge of each column, as CloudLayer::across.
    std::vector<std::array<std::uint32_t, 3>> across;

    [[nodiscard]] std::size_t size() const { return tris.size(); }
    [[nodiscard]] std::size_t representative(std::size_t j) const {
        return (j << shift) + (std::size_t{1} << (shift - 1));
    }
};

/// Planets this fine or finer have coarse levels, two depths apart each,
/// down to the coarsest.
inline constexpr int kCoarseFromDepth = 12;
inline constexpr int kCoarsestDepth = 10;
/// The depths of the coarse levels of a planet of this depth, finest first
/// (none for a coarser one).
[[nodiscard]] std::vector<int> coarse_depths(int depth);

/// The columns the clouds are drawn over, which are those of the planet and
/// never change with it: a new scene of the same grid shares them.
struct CloudMesh {
    /// Its caps and walls are tessellated as the planet's cells, at most this much.
    static constexpr int kMaxTessellation = 3;
    int depth = 0;         ///< grid depth of its cells
    int tessellation = 0;  ///< segments per edge of its caps and walls
    /// Column across each edge of each column's triangle, in the order of
    /// SphericalTri::edge() (opposite a, b, c): the columns' neighbours.
    std::vector<std::array<std::uint32_t, 3>> across;
    /// The planet's columns at coarser depths (coarse_depths()), or none when
    /// the view does not leave the planet whole (clouds_fit()). Each list of
    /// faces (CloudFaces) has those of the planet's columns and then, in turn,
    /// those of each level's, by blocks of their own (cloud_block_count()):
    /// the columns of each level are numbered on from those before
    /// (level_columns()).
    std::shared_ptr<const std::vector<CoarseLevel>> coarse;

    /// The columns of the planet, then those of each coarse level.
    [[nodiscard]] std::vector<std::size_t> level_columns() const;
};

/// The clouds as drawn: the cloud cells of Scene::planet_cells. Each
/// column's clouds take one colour from its sample (alpha = cover). Only the
/// faces in sight are listed: the top and bottom of each column's clouds, and
/// the walls along the side, which show the step in cover from the cloudier
/// side where both columns have clouds. The rain and snow that fall from them
/// are listed the same way, apart, with every wall between two columns of
/// rain (once, from the heavier side), on which the streaks of the falling
/// rain and snow are drawn (CloudFace::streaks). The high clouds over them
/// are listed apart too. Replaced with update_clouds() (the clouds
/// move); its mesh stays.
struct CloudLayer : CloudFaces {
    std::shared_ptr<const CloudMesh> mesh;  ///< null before the planet is built
    CloudFaces rain;  ///< the rain and snow cells under the clouds
    CloudFaces high;  ///< the high clouds over them
    /// Columns of each genus: of their clouds and of their high clouds (a
    /// column with both counts twice).
    std::array<std::uint32_t, clouds::kCloudGenusCount> genera{};
    /// Times of the clouds shown (NaN before the first update).
    double t_days = std::numeric_limits<double>::quiet_NaN();
    double weather_days = std::numeric_limits<double>::quiet_NaN();

    /// No columns to put clouds over (no planet, or not built yet).
    [[nodiscard]] bool empty() const { return !mesh || mesh->across.empty(); }
};

/// The cells shown and their triangles: set when a scene is built, and never
/// changed after.
struct SceneGeometry {
    int tessellation_used = 1;    ///< settings.tessellation, less on fine grids and large scenes
    std::size_t cells_per_shell = 0;  ///< 48·2^n
    std::size_t total_cells = 0;      ///< 48·2^n·M
    std::vector<SceneCell> cells;     ///< visible cells only
    /// The cells from this one on are water, after all the rest: they are
    /// drawn see-through, over the ground under them.
    std::size_t first_water_cell = 0;
    std::vector<CellBlock> cell_blocks;  ///< all of them, in order

    // Non-indexed triangle soup: 3 consecutive vertices per triangle.
    std::vector<float> positions;     ///< xyz
    std::vector<float> normals;       ///< xyz

    [[nodiscard]] std::size_t triangle_count() const { return positions.size() / 9; }
};

/// What is shown, in three parts: the models of the planet (when
/// settings.planet, else unset), built from planet_config(settings) and
/// settings.glacial_kyr, and the cells shown, which never change once
/// built; and what changes as the time runs (scene_layers.hpp): the cells'
/// colours, what the planet's cells hold, the clouds and the moment. The
/// threads that work out the next of those read the first two freely, and
/// the last as scene_layers.hpp says.
struct Scene {
    ViewSettings settings;          ///< settings actually used
    procgen::PlanetModels models;   ///< shared models, which nothing changes
    SceneGeometry geometry;

    // What changes with the time.
    std::vector<Rgba> colors;       ///< of each cell of geometry.cells
    /// The cells that show the planet's clouds.
    CloudLayer cloud_layer;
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
    std::optional<clouds::CloudField::Weather> weather;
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
/// requested one only in its sea level, its terrain is shared rather than
/// generated again, and the climate is solved again
/// starting from the previous one. Climate colours show t = 0.
/// Reports how far it has gone into `progress` (see scene_cost()), and
/// throws Cancelled if it is cancelled.
[[nodiscard]] Scene build_scene(const ViewSettings& settings, const Scene* previous = nullptr,
                                ProgressSpan progress = {});

/// What build_scene() reads of a scene built before, copied: another thread
/// can build from it while this one goes on changing that scene (its clouds,
/// colours and ice). It shares the models, which nothing changes.
[[nodiscard]] Scene reusable_part(const Scene& scene);

/// What build_scene() takes for these settings, from nothing, in the unit of
/// procgen::planet_models_cost(): an estimate, to share out a progress bar.
[[nodiscard]] double scene_cost(const ViewSettings& settings);
/// The same for setting the colours, the water and the clouds of a new scene
/// at its time (SceneUpdater), and for the renderer to prepare its buffers.
[[nodiscard]] double scene_layers_cost(const ViewSettings& settings);
[[nodiscard]] double scene_upload_cost(const ViewSettings& settings);

/// What a cell of the planet's column holds (Scene::planet_cells).
[[nodiscard]] procgen::CellKind cell_kind(const Scene& scene, std::size_t column, std::uint32_t shell);
/// Whether a kind of cell is drawn as a solid cell of the planet: the opaque
/// kinds, but the sea and its ice when the water is hidden.
[[nodiscard]] bool drawn_solid(const ViewSettings& settings, procgen::CellKind kind);
/// Whether a kind of cell is drawn as water, which lets the ground under it
/// be seen (when it is not frozen): the sea, its ice, rivers and lakes. It
/// hides no face of the cells that are not.
[[nodiscard]] bool drawn_as_water(procgen::CellKind kind);

}  // namespace sphorex::viewer
