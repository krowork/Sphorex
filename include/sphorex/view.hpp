// Sphorex — what an eye sees of a ball of cells, and how finely it needs them.
//
//  * Culling. Geometry is culled in patches (Patch): a cone from the origin
//    with the farthest its geometry gets from there, and a sphere that holds
//    it. A View, the eye and the sides of its window, sees a patch unless the
//    patch lies wholly outside a side, or wholly behind an opaque ball around
//    the origin (over the horizon).
//  * Levels of detail. From afar the cells of a fine grid are smaller than a
//    pixel, and those of a coarser depth look the same and take far less to
//    draw. A grid of depth kCoarseFromDepth or finer has coarse levels, two
//    depths apart, down to kCoarsestDepth (coarse_depths(), CoarseLevel).
//    detail_level() picks the coarsest whose cells stay within a number of
//    pixels, from how far they are from the eye (nearest_distance()), the
//    radius of the ball and the pixels a radian of the view takes
//    (pixels_per_radian()). It is picked for each detail patch, a surface
//    triangle of kDetailPatchDepth, which holds consecutive columns in every
//    level: near the eye fine cells, towards the horizon coarse ones. Where
//    haze dims what is seen, larger cells look the same (detail_pixels()).
//    Near the eye even the grid's own cells may look larger than that: a
//    viewer may draw finer ones there, up to refine_depths() deeper.
//  * Radial detail. The shells of a coarse level are grouped too: its
//    heights stand on every shell_stride()-th boundary, the most whose
//    thickness stays within the width of its cells (nearest_boundary()), so
//    a level drawn where its cells look a few pixels wide keeps no step
//    between neighbours that would look smaller than that.
//
// Nothing here depends on how the geometry is drawn: the eye, its window and
// its pixels are numbers.
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sphorex {

// ---------------------------------------------------------------------------
// Culling
// ---------------------------------------------------------------------------

/// Bounds of some geometry that is culled together.
struct Patch {
    /// The cone from the origin that holds it, and the farthest it gets from there.
    Vec3 direction{0.0, 0.0, 1.0};
    double angle = 0.0;
    double highest = 0.0;
    /// The nearest it gets to the origin.
    double lowest = 0.0;
    /// A sphere that holds it.
    Vec3 center;
    double radius = 0.0;
};

/// Bounds of triangles or segments with these vertices (xyz each).
[[nodiscard]] Patch point_patch(std::span<const float> positions);
/// Bounds of what lies between two radii within a cone.
[[nodiscard]] Patch cone_patch(const Vec3& direction, double angle, double lowest, double highest);

/// What an eye sees.
struct View {
    Vec3 eye;
    /// Planes (a, b, c, d) of the sides of the window, through the eye: a
    /// point p is inside where a·x + b·y + c·z + d >= 0. Unit (a, b, c).
    std::array<std::array<double, 4>, 4> sides{};
    /// Ball around the origin that hides what is behind it (0: none).
    double opaque_radius = 0.0;

    /// `clip`: the matrix from the world to clip space, by columns (as OpenGL
    /// takes it). Only its x, y and w rows are used: there are no near and
    /// far planes.
    View(const Vec3& eye, std::span<const float, 16> clip, double opaque_radius);

    /// False only if none of the patch can be seen.
    [[nodiscard]] bool sees(const Patch& patch) const;
};

// ---------------------------------------------------------------------------
// Levels of detail
// ---------------------------------------------------------------------------

/// The cells are drawn up to this size (in pixels, the side of a square of
/// their area) where they are nearest to the eye: the triangles of their
/// edges are about twice as long, and from 4 pixels on coasts begin to show them.
inline constexpr double kDetailPixels = 3.0;

/// Pixels that a radian of the view takes, for a window `pixels` high whose
/// height spans `fovy` radians. Less field of view (a zoom) is more pixels.
[[nodiscard]] double pixels_per_radian(double fovy, double pixels);

/// The coarsest level of detail (an index into `cell_angles`: the angular
/// size of the cells of each level, the finest first) whose cells, on a
/// ball of this radius, look no larger than `pixels` from `distance` away,
/// where a radian of the view takes `pixels_per_radian`. 0 when none does,
/// and from no distance (≤ 0). For the cells under the eye the distance is
/// its height over the ball; for others, see nearest_distance().
[[nodiscard]] int detail_level(std::span<const double> cell_angles, double radius, double distance,
                               double pixels_per_radian, double pixels = kDetailPixels);

/// The most depths finer than a grid's that refine_depths() asks for.
inline constexpr int kMaxRefineDepths = 6;
/// How many depths finer than cells of angular size `cell_angle` (bisected
/// once a depth, so √2 times smaller each) the cells must be to look no
/// larger than `pixels`, as detail_level() sees them; at most `most`, which
/// is also what it asks for from no distance (≤ 0: the eye among them).
/// None where a step of the ground, a shell `step` thick, looks smaller than
/// `pixels` too: finer cells would show no relief of their own.
[[nodiscard]] int refine_depths(double cell_angle, double step, double radius, double distance,
                                double pixels_per_radian, double pixels = kDetailPixels, int most = kMaxRefineDepths);

/// Lowers the depths `extra` asked for of some patches (refine_depths()),
/// the farthest first (`distance` of each), until the cells they add come
/// to at most `budget`: a patch of `cells` cells takes cells·2^extra.
void limit_refinement(std::span<int> extra, std::span<const double> distance, std::size_t cells,
                      std::size_t budget);

/// The point of a patch nearest to the eye: within its cone and between its
/// lowest and highest radius (the eye itself, from within).
[[nodiscard]] Vec3 nearest_point(const Vec3& eye, const Patch& patch);
/// How near the eye gets to a patch (to nearest_point()). Never more than
/// the distance to any of its geometry.
[[nodiscard]] double nearest_distance(const Vec3& eye, const Patch& patch);

/// Through haze or fog, of which only `seen` (0 … 1) of the light gets
/// through, a step in what is drawn shows that much less: the cells may be
/// as much larger than kDetailPixels, up to 1 / kLeastSeen times.
inline constexpr double kLeastSeen = 0.1;
[[nodiscard]] double detail_pixels(double seen);

/// The level of detail is picked for each surface triangle of this depth
/// (48·2^5 = 1536 detail patches). The columns of a grid of depth d ≥ it
/// are sorted so that each patch holds 2^(d − 5) consecutive ones.
inline constexpr int kDetailPatchDepth = 5;
/// The detail patch of column `column` of a grid of depth `depth` (≥ kDetailPatchDepth).
[[nodiscard]] constexpr std::size_t detail_patch(std::size_t column, int depth) {
    return column >> (depth - kDetailPatchDepth);
}
inline constexpr std::size_t kDetailPatches = std::size_t{48} << kDetailPatchDepth;

/// Grids this fine or finer have coarse levels, two depths apart each, down
/// to the coarsest.
inline constexpr int kCoarseFromDepth = 12;
inline constexpr int kCoarsestDepth = 10;
/// The depths of the coarse levels of a grid of this depth, finest first
/// (none for a coarser one).
[[nodiscard]] std::vector<int> coarse_depths(int depth);

/// The columns of a grid at a coarser depth, which the view from afar draws
/// instead of the grid's own where these would be smaller than a pixel.
/// The grid bisects its triangles, so coarse column j holds the grid's
/// columns [j << shift, (j + 1) << shift). It shows the mean of theirs
/// (coarse_means()), or those of one of them, representative(j), as a pixel
/// shows what is at one point of it.
struct CoarseLevel {
    int depth = 0;
    int shift = 0;  ///< the grid's depth less this one
    std::vector<SphericalTri> tris;  ///< of each column (unit), as surface_cells(depth)
    /// Column across each edge of each column (SurfaceTiling::neighbors()).
    std::vector<std::array<std::uint32_t, 3>> across;

    [[nodiscard]] std::size_t size() const { return tris.size(); }
    [[nodiscard]] std::size_t representative(std::size_t j) const {
        return (j << shift) + (std::size_t{1} << (shift - 1));
    }
};

/// The mean of each run of 2^shift consecutive values, as a level `shift`
/// depths coarser holds the columns of a finer one: what a coarse column
/// shows of them. NaN values (a column without any) are left out, and a run
/// of only those gives NaN. Means of means give each level from the one
/// before, two depths apart (shift 2). Throws std::invalid_argument if
/// shift < 0 or the values are not whole runs.
[[nodiscard]] std::vector<double> coarse_means(std::span<const double> values, int shift);

/// The shells that a level whose cells are `cell_length` wide (as a length,
/// at the radii of the shells) draws as one: the largest power of two whose
/// thickest run of shells is no thicker than that, and at least 1.
[[nodiscard]] std::uint32_t shell_stride(const RadialLayers& layers, double cell_length);
/// The boundary of the shells nearest to radius `r` among every `stride`-th
/// one from the bottom, and the top: r_min, boundary(stride), … r_max. NaN
/// gives NaN. Throws std::invalid_argument if `stride` is 0.
[[nodiscard]] double nearest_boundary(const RadialLayers& layers, double r, std::uint32_t stride);
/// The index (0 … num_shells) of that boundary. `r` must not be NaN.
[[nodiscard]] std::uint32_t nearest_boundary_index(const RadialLayers& layers, double r, std::uint32_t stride);
/// A run of shells [first, end) (as boundary indices) on those boundaries:
/// each end at the nearest one, and a run that was not empty at least one
/// stride deep (as near as it fits under the top). An empty one stays empty.
[[nodiscard]] std::array<std::uint32_t, 2> group_shells(const RadialLayers& layers, std::uint32_t first,
                                                        std::uint32_t end, std::uint32_t stride);

/// The coarse level of depth `depth` of a grid of depth `grid_depth`. Throws
/// std::invalid_argument unless 0 ≤ depth < grid_depth ≤ CellId::kMaxDepth.
[[nodiscard]] CoarseLevel coarse_level(int depth, int grid_depth);

}  // namespace sphorex
