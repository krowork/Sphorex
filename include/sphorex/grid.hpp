// Sphorex — partition of the sphere and the ball into cells.
//
// Surface:
//   * 8 octants by the signs of (x, y, z).
//   * Each octant is split into 6 congruent right spherical triangles using
//     the octant centre C = normalize(±1, ±1, ±1), the axis vertices V_i = ±e_i
//     and the geodesic midpoints of its edges M_ij = midpoint(V_i, V_j). This
//     is the spherical projection of the disdyakis dodecahedron (48 faces,
//     angles 90°–60°–45°).
//   * Base triangle t of the octant is the set of directions with
//     |d_i| ≥ |d_j| ≥ |d_k|, where (i, j) = (major axis, middle axis):
//
//        t : 0      1      2      3      4      5
//      (i,j): (x,y)  (y,x)  (y,z)  (z,y)  (z,x)  (x,z)
//
//     and has vertices a = M_ij (right angle), b/c = {C, V_i} (order chosen so
//     the orientation is counter-clockwise). b–c is the hypotenuse.
//   * Each depth level bisects every triangle: 48·2^n cells.
//
// Volume:
//   * M concentric shells between r_min and r_max (RadialLayers).
//   * VolumeCell = spherical triangle × radial interval [r_inner, r_outer].
#pragma once

#include "sphorex/cell_id.hpp"
#include "sphorex/index.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sphorex {

// ---------------------------------------------------------------------------
// Surface
// ---------------------------------------------------------------------------

/// Octant (0..7) of a direction: bit0 = x<0, bit1 = y<0, bit2 = z<0.
/// Zero coordinates (+0 or −0) count as positive.
[[nodiscard]] int octant_of(const Vec3& dir);

/// Base triangle (0..5) within the octant for a direction, from the ordering
/// of |x|, |y|, |z| (ties are broken deterministically).
[[nodiscard]] int base_triangle_of(const Vec3& dir);

/// Axes (0 = x, 1 = y, 2 = z) of base triangle `tri` (0..5), ordered by the
/// size of their coordinate in it: {major, middle, minor}, so that its
/// directions have |d_major| ≥ |d_middle| ≥ |d_minor|.
[[nodiscard]] std::array<int, 3> base_triangle_axes(int tri);

/// Base spherical triangle `tri` (0..5) of octant `octant` (0..7).
[[nodiscard]] SphericalTri base_triangle(int octant, int tri);
/// Base triangle by global index 0..47 (= octant * 6 + tri).
[[nodiscard]] SphericalTri base_triangle(int base_index);
/// The 48 base triangles, indexed by base_index.
[[nodiscard]] std::array<SphericalTri, 48> base_triangles();

/// (Unit) spherical triangle of a cell: starts from the base triangle and
/// follows the bisection path. The radial shell is ignored.
[[nodiscard]] SphericalTri surface_triangle(CellId id);

/// Surface cell: ID (shell 0) + unit triangle.
struct SurfaceCell {
    CellId id;
    SphericalTri tri;
};

/// Every surface cell at depth `depth` (48·2^depth), sorted by CellId.
[[nodiscard]] std::vector<SurfaceCell> surface_cells(int depth);

/// Position of a cell's column in surface_cells(id.depth()):
/// base_index · 2^depth + path. The shell is ignored. Throws
/// std::invalid_argument if the ID is invalid.
[[nodiscard]] std::size_t surface_index(CellId id);

/// The surface cell (shell 0) at position `index` of surface_cells(depth), the
/// inverse of surface_index(). Throws std::invalid_argument if the depth or
/// the index is out of range.
[[nodiscard]] CellId surface_cell_id(std::size_t index, int depth);

/// Finds the surface cell (shell 0) containing direction `dir` at depth
/// `depth`. The direction need not be unit length but must not be zero (the
/// zero vector is treated as +X). Boundaries are assigned deterministically to
/// a single cell.
[[nodiscard]] CellId locate_surface(const Vec3& dir, int depth);

/// The three cells that share an edge with `id`, at the same depth and shell:
/// {across edge b–c, across edge c–a, across edge a–b} (i.e. opposite the
/// vertices a, b and c of surface_triangle(id)). Every cell of a uniform depth
/// has exactly three distinct edge neighbours, and the relation is symmetric.
/// Throws std::invalid_argument if the ID is invalid.
[[nodiscard]] std::array<CellId, 3> edge_neighbors(CellId id);

/// The surface cells of one depth on a sphere of radius `radius`: each cell's
/// centroid, area and the cells across its edges. Cell i is
/// surface_cells(depth)[i] (see surface_index()).
class SurfaceTiling {
public:
    /// Throws std::invalid_argument if the depth is out of range or the
    /// radius is not positive.
    explicit SurfaceTiling(int depth, double radius = 1.0) : SurfaceTiling(depth, radius, false) {}

    [[nodiscard]] int depth() const noexcept { return depth_; }
    [[nodiscard]] double radius() const noexcept { return radius_; }
    /// 48·2^depth.
    [[nodiscard]] std::size_t size() const noexcept { return cells_.size(); }
    [[nodiscard]] const std::vector<SurfaceCell>& cells() const noexcept { return cells_; }
    [[nodiscard]] CellId id(std::size_t i) const { return cells_[i].id; }
    [[nodiscard]] const SphericalTri& tri(std::size_t i) const { return cells_[i].tri; }
    /// Unit direction of the cell's area centroid (SphericalTri::centroid()).
    [[nodiscard]] const Vec3& centroid(std::size_t i) const { return centroid_[i]; }
    /// Area of the cell on the sphere.
    [[nodiscard]] double area(std::size_t i) const { return area_[i]; }
    /// The cells across edges 0, 1, 2 of the cell (SphericalTri::edge(),
    /// edge_neighbors()).
    [[nodiscard]] const std::array<std::uint32_t, 3>& neighbors(std::size_t i) const { return neighbors_[i]; }

protected:
    /// `keep_bisections`: fills bisections_.
    SurfaceTiling(int depth, double radius, bool keep_bisections);

    int depth_ = 0;
    double radius_ = 1.0;
    std::vector<SurfaceCell> cells_;
    std::vector<Vec3> centroid_;
    std::vector<double> area_;
    std::vector<std::array<std::uint32_t, 3>> neighbors_;
    /// The plane that splits a triangle of a coarser level in two, as
    /// SphericalTri::child_containing() takes it.
    struct Bisection {
        Vec3 middle;
        Vec3 apex;
    };
    /// 2^depth for each base triangle: its own at 1, and the halves of the
    /// triangle at n are at 2n and 2n + 1 (0 is not used). Empty unless kept.
    std::vector<Bisection> bisections_;

private:
    /// Fills neighbors_.
    void find_neighbors();
};

/// A field with one value per vertex of a SurfaceMesh (vertex v is
/// SurfaceMesh::vertices()[v]), apart from one per cell, which a function that
/// interpolates between vertices must not be given.
template <class T>
class VertexField {
public:
    VertexField() = default;
    explicit VertexField(std::size_t count, const T& value = T{}) : values_(count, value) {}

    [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }
    [[nodiscard]] bool empty() const noexcept { return values_.empty(); }
    [[nodiscard]] const T& operator[](std::size_t v) const { return values_[v]; }
    [[nodiscard]] T& operator[](std::size_t v) { return values_[v]; }
    [[nodiscard]] std::span<const T> values() const noexcept { return values_; }
    [[nodiscard]] auto begin() const noexcept { return values_.begin(); }
    [[nodiscard]] auto end() const noexcept { return values_.end(); }
    void assign(std::size_t count, const T& value) { values_.assign(count, value); }

private:
    std::vector<T> values_;
};

/// The tiling as a mesh to work on. It adds every edge once, with its length
/// and the distance between the centroids it joins, the vertices the cells
/// share, the gradient of a field and the cell that holds a direction.
class SurfaceMesh : public SurfaceTiling {
public:
    /// An edge between cells a < b.
    struct Edge {
        std::uint32_t a = 0;
        std::uint32_t b = 0;
        double length = 0.0;    ///< along the edge's arc
        double distance = 0.0;  ///< along the arc between the centroids of a and b
        Vec3 direction;         ///< unit chord from a's centroid to b's
    };

    /// Throws std::invalid_argument if the depth is out of range or the
    /// radius is not positive.
    explicit SurfaceMesh(int depth, double radius = 1.0);

    /// The same mesh on a sphere of another radius (no new neighbour search).
    [[nodiscard]] SurfaceMesh scaled(double radius) const;

    /// The cell that holds a direction: surface_index(locate_surface(dir,
    /// depth())), but several times faster, as the bisections are kept.
    [[nodiscard]] std::size_t cell_at(const Vec3& dir) const;
    /// Index in edges() of the cell's edges 0, 1, 2.
    [[nodiscard]] const std::array<std::uint32_t, 3>& cell_edges(std::size_t i) const { return cell_edges_[i]; }
    /// Every edge once (48·2^depth·3/2).
    [[nodiscard]] const std::vector<Edge>& edges() const noexcept { return edges_; }

    /// Gradient of a field with one value per cell, at each centroid and
    /// tangent to the sphere, per unit of length of the radius: the least
    /// squares fit of the differences to the three neighbours, each placed in
    /// the cell's tangent plane at its arc distance (the logarithmic map).
    /// Exact for fields linear in that plane, so its error shrinks with the
    /// cells (first order); a constant field has none. Throws
    /// std::invalid_argument unless field.size() == size().
    void gradient(std::span<const double> field, std::vector<Vec3>& out) const;
    [[nodiscard]] std::vector<Vec3> gradient(std::span<const double> field) const;

    // Vertices, shared by the cells around them (24·2^depth + 2). A field of
    // the cells averaged at the vertices and interpolated linearly within
    // each cell is continuous over the whole sphere and keeps its mean.
    /// Unit directions of the vertices.
    [[nodiscard]] const std::vector<Vec3>& vertices() const noexcept { return vertices_; }
    /// The vertices a, b and c of the cell's triangle.
    [[nodiscard]] const std::array<std::uint32_t, 3>& cell_vertices(std::size_t i) const { return cell_vertices_[i]; }
    /// The cells around a vertex, in increasing order.
    [[nodiscard]] std::span<const std::uint32_t> vertex_cells(std::size_t v) const {
        return {vertex_cells_.data() + vertex_first_[v], vertex_first_[v + 1] - vertex_first_[v]};
    }
    /// Area of the cells around a vertex.
    [[nodiscard]] double vertex_area(std::size_t v) const { return vertex_area_[v]; }
    /// Weights (summing to 1) of cell_vertices(i) at a unit direction in cell
    /// i: linear in the triangle, and on an edge only of its two ends.
    [[nodiscard]] std::array<double, 3> vertex_weights(std::size_t i, const Vec3& dir) const;
    /// A field with one value per cell at a vertex: the mean of the cells
    /// around it, by area.
    template <class T>
    [[nodiscard]] T vertex_mean(std::span<const T> per_cell, std::size_t v) const {
        T sum{};
        for (const std::uint32_t i : vertex_cells(v)) sum += per_cell[i] * area_[i];
        return sum / vertex_area_[v];
    }
    /// vertex_mean() of every vertex. Throws std::invalid_argument unless
    /// per_cell.size() == size().
    template <class T>
    [[nodiscard]] VertexField<T> at_vertices(const std::vector<T>& per_cell) const {
        if (per_cell.size() != size()) {
            throw std::invalid_argument("SurfaceMesh::at_vertices: one value per cell is required");
        }
        VertexField<T> out(vertices_.size());
        for (std::size_t v = 0; v < out.size(); ++v) out[v] = vertex_mean(std::span<const T>(per_cell), v);
        return out;
    }

private:
    /// Finds the vertices and the cells around each.
    void join_vertices();

    std::vector<std::array<std::uint32_t, 3>> cell_edges_;
    std::vector<Edge> edges_;
    /// ∇s_i = Σ_e w_ie (s_j − s_i), j = neighbors(i)[e].
    std::vector<std::array<Vec3, 3>> gradient_weights_;
    std::vector<Vec3> vertices_;
    std::vector<std::array<std::uint32_t, 3>> cell_vertices_;
    std::vector<std::uint32_t> vertex_cells_;  ///< of vertex v from vertex_first_[v]
    std::vector<std::size_t> vertex_first_;
    std::vector<double> vertex_area_;
};

// ---------------------------------------------------------------------------
// Radial shells
// ---------------------------------------------------------------------------

/// Radial partition into M shells: shell s covers [boundary(s), boundary(s+1)).
/// The last shell includes r_max.
class RadialLayers {
public:
    /// Throws std::invalid_argument if r_min < 0, r_max <= r_min or
    /// num_shells ∉ [1, CellId::kMaxShells].
    RadialLayers(double r_min, double r_max, std::uint32_t num_shells, RadialMode mode);

    [[nodiscard]] double r_min() const noexcept { return r_min_; }
    [[nodiscard]] double r_max() const noexcept { return r_max_; }
    [[nodiscard]] std::uint32_t num_shells() const noexcept { return num_shells_; }
    [[nodiscard]] RadialMode mode() const noexcept { return mode_; }

    /// Radius of boundary k (0..M). boundary(0) = r_min, boundary(M) = r_max.
    [[nodiscard]] double boundary(std::uint32_t k) const;
    /// Interval [r_inner, r_outer] of shell `shell`.
    [[nodiscard]] std::pair<double, double> shell_interval(std::uint32_t shell) const;
    /// Shell containing radius `r`, or nullopt if it lies outside
    /// [r_min, r_max] (with a relative tolerance of 1e-12 to absorb rounding).
    [[nodiscard]] std::optional<std::uint32_t> shell_of(double r) const;
    /// Volume of a full spherical shell: 4/3 π (r_o³ − r_i³).
    [[nodiscard]] double shell_volume(std::uint32_t shell) const;

private:
    double r_min_;
    double r_max_;
    std::uint32_t num_shells_;
    RadialMode mode_;
};

// ---------------------------------------------------------------------------
// Volumetric cell
// ---------------------------------------------------------------------------

/// Spherical prism: the cone of `tri` clipped between two radii.
struct VolumeCell {
    CellId id;
    SphericalTri tri;  ///< unit triangle
    double r_inner = 0.0;
    double r_outer = 1.0;

    /// Solid angle (steradians) of the triangle.
    [[nodiscard]] double solid_angle() const { return tri.area(); }
    /// Area of the outer / inner cap.
    [[nodiscard]] double outer_area() const { return tri.area(r_outer); }
    [[nodiscard]] double inner_area() const { return tri.area(r_inner); }
    /// Exact volume: Ω (r_o³ − r_i³) / 3.
    [[nodiscard]] double volume() const;
    /// Exact volumetric centroid:
    ///   c = [3 (r_o⁴ − r_i⁴)] / [4 (r_o³ − r_i³)] · (∫ n dΩ) / Ω.
    /// Note: for very wide and thin cells it can fall slightly below r_inner
    /// (the cell is not convex); use representative_point() when a point
    /// guaranteed to be inside is needed.
    [[nodiscard]] Vec3 centroid() const;
    /// Point guaranteed to be inside the cell: direction of the area centroid
    /// at the volume-median radius cbrt((r_i³ + r_o³) / 2).
    [[nodiscard]] Vec3 representative_point() const;
    /// Does the cell contain point `p`? (boundary included with tolerance `eps`).
    [[nodiscard]] bool contains(const Vec3& p, double eps = 1e-12) const;
    /// The 6 corners: {a, b, c} at r_inner followed by {a, b, c} at r_outer.
    [[nodiscard]] std::array<Vec3, 6> corners() const;
};

// ---------------------------------------------------------------------------
// Full grid
// ---------------------------------------------------------------------------

struct GridConfig {
    double radius = 1.0;           ///< R = r_max
    double r_min = 0.0;            ///< inner radius
    std::uint32_t num_shells = 1;  ///< M
    RadialMode radial_mode = RadialMode::ConstantVolume;
    int depth = 0;                 ///< n: 48·2^n cells per shell

    friend bool operator==(const GridConfig&, const GridConfig&) = default;
};

/// Sphorex grid with a fixed depth and number of shells.
class Grid {
public:
    /// Throws std::invalid_argument if the configuration is invalid.
    explicit Grid(const GridConfig& config = {});

    [[nodiscard]] const GridConfig& config() const noexcept { return config_; }
    [[nodiscard]] const RadialLayers& layers() const noexcept { return layers_; }
    [[nodiscard]] int depth() const noexcept { return config_.depth; }
    [[nodiscard]] double radius() const noexcept { return config_.radius; }

    /// 48·2^depth.
    [[nodiscard]] std::size_t surface_cell_count() const noexcept;
    /// 48·2^depth·M.
    [[nodiscard]] std::size_t cell_count() const noexcept;

    /// Builds the volumetric cell of an ID. Throws std::out_of_range if the ID
    /// is invalid or its shell does not exist in this grid.
    [[nodiscard]] VolumeCell cell(CellId id) const;

    /// Every volumetric cell, sorted by CellId.
    [[nodiscard]] std::vector<VolumeCell> cells() const;
    /// Every surface cell at the grid's depth.
    [[nodiscard]] std::vector<SurfaceCell> surface() const { return surface_cells(config_.depth); }

    /// Cell containing the 3D point, or nullopt if |p| ∉ [r_min, R].
    [[nodiscard]] std::optional<CellId> point_to_cell(const Vec3& point) const;

private:
    GridConfig config_;
    RadialLayers layers_;
};

/// Direct query without building a grid: locates the point at depth
/// `max_depth` with `num_shells` shells in [r_min, r_max].
[[nodiscard]] std::optional<CellId> point_to_cell(const Vec3& point, int max_depth,
                                                  std::uint32_t num_shells, RadialMode mode,
                                                  double r_min = 0.0, double r_max = 1.0);

}  // namespace sphorex
