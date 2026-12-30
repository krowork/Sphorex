// Sphorex — partition of the sphere into cells (the ball's are DeepBall's).
//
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
//   * Each depth level bisects every triangle, and the cells of a depth are
//     its quads, each two triangles that share their hypotenuse
//     (quad_grid.hpp): 24·2^n cells of four sides, about square.
#pragma once

#include "sphorex/cell_id.hpp"
#include "sphorex/index.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/quad_grid.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sphorex {

// ---------------------------------------------------------------------------
// Surface
// ---------------------------------------------------------------------------

inline constexpr int kOctants = 8;
inline constexpr int kTrianglesPerOctant = 6;
inline constexpr int kBaseTriangles = kOctants * kTrianglesPerOctant;  // 48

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

/// (Unit) spherical quad of a cell (path_quad()). The radial shell is ignored.
[[nodiscard]] SphericalQuad surface_quad(CellId id);

/// Surface cell: ID (shell 0) + unit quad.
struct SurfaceCell {
    CellId id;
    SphericalQuad quad;
};

/// Every surface cell at depth `depth` (24·2^depth), sorted by CellId.
[[nodiscard]] std::vector<SurfaceCell> surface_cells(int depth);

/// Position of a cell's column in surface_cells(id.depth()):
/// base · 2^quad_bits(depth) + path. The shell is ignored. Throws
/// std::invalid_argument if the ID is invalid.
[[nodiscard]] std::size_t surface_index(CellId id);

/// The surface cell (shell 0) at position `index` of surface_cells(depth), the
/// inverse of surface_index(). Throws std::invalid_argument if the depth or
/// the index is out of range.
[[nodiscard]] CellId surface_cell_id(std::size_t index, int depth);

/// Finds the surface cell (shell 0) containing direction `dir` at depth
/// `depth` (quad_holding()). The direction need not be unit length but must
/// not be zero (the zero vector is treated as +X). Boundaries are assigned
/// deterministically to a single cell.
[[nodiscard]] CellId locate_surface(const Vec3& dir, int depth);

/// The four cells that share an edge with `id`, at the same depth and shell,
/// across edges 0 to 3 of surface_quad(id). Every cell of a uniform depth
/// has exactly four distinct edge neighbours, and the relation is symmetric.
/// Throws std::invalid_argument if the ID is invalid.
[[nodiscard]] std::array<CellId, 4> edge_neighbors(CellId id);

/// The surface cells of one depth on a sphere of radius `radius`: each cell's
/// centroid, area and the cells across its edges. Cell i is
/// surface_cells(depth)[i] (see surface_index()).
class SurfaceTiling {
public:
    /// Throws std::invalid_argument if the depth is out of range or the
    /// radius is not positive.
    explicit SurfaceTiling(int depth, double radius = 1.0);

    [[nodiscard]] int depth() const noexcept { return depth_; }
    [[nodiscard]] double radius() const noexcept { return radius_; }
    /// 24·2^depth.
    [[nodiscard]] std::size_t size() const noexcept { return cells_.size(); }
    [[nodiscard]] const std::vector<SurfaceCell>& cells() const noexcept { return cells_; }
    [[nodiscard]] CellId id(std::size_t i) const { return cells_[i].id; }
    [[nodiscard]] const SphericalQuad& quad(std::size_t i) const { return cells_[i].quad; }
    /// Unit direction of the cell's area centroid (SphericalQuad::centroid()).
    [[nodiscard]] const Vec3& centroid(std::size_t i) const { return centroid_[i]; }
    /// Area of the cell on the sphere.
    [[nodiscard]] double area(std::size_t i) const { return area_[i]; }
    /// The cells across edges 0 to 3 of the cell (SphericalQuad::edge(),
    /// edge_neighbors()).
    [[nodiscard]] const std::array<std::uint32_t, 4>& neighbors(std::size_t i) const { return neighbors_[i]; }

protected:
    int depth_ = 0;
    double radius_ = 1.0;
    std::vector<SurfaceCell> cells_;
    std::vector<Vec3> centroid_;
    std::vector<double> area_;
    std::vector<std::array<std::uint32_t, 4>> neighbors_;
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
        /// What spreads across it for each unit of the diffusivity and of the
        /// difference between a and b: the length over the distance, times the
        /// cosine of the angle between the way from a to b and `direction`.
        /// The cells lean by up to 30° near the corners of the cube, where
        /// they would mix too fast without it.
        double spread = 0.0;
        Vec3 direction;         ///< unit normal of the edge's arc, from a to b
    };

    /// Throws std::invalid_argument if the depth is out of range or the
    /// radius is not positive.
    explicit SurfaceMesh(int depth, double radius = 1.0);

    /// The same mesh on a sphere of another radius (no new neighbour search).
    [[nodiscard]] SurfaceMesh scaled(double radius) const;

    /// The cell that holds a direction: surface_index(locate_surface(dir,
    /// depth())), but several times faster, as the quarterings are kept.
    [[nodiscard]] std::size_t cell_at(const Vec3& dir) const;
    /// Index in edges() of the cell's edges 0 to 3.
    [[nodiscard]] const std::array<std::uint32_t, 4>& cell_edges(std::size_t i) const { return cell_edges_[i]; }
    /// Every edge once (48·2^depth).
    [[nodiscard]] const std::vector<Edge>& edges() const noexcept { return edges_; }

    /// Gradient of a field with one value per cell, at each centroid and
    /// tangent to the sphere, per unit of length of the radius: the least
    /// squares fit of the differences to the four neighbours, each placed in
    /// the cell's tangent plane at its arc distance (the logarithmic map).
    /// Exact for fields linear in that plane, so its error shrinks with the
    /// cells (first order); a constant field has none. Throws
    /// std::invalid_argument unless field.size() == size().
    void gradient(std::span<const double> field, std::vector<Vec3>& out) const;
    [[nodiscard]] std::vector<Vec3> gradient(std::span<const double> field) const;

    // Vertices, shared by the cells around them (24·2^depth + 2). A field of
    // the cells averaged at the vertices and interpolated bilinearly within
    // each cell is continuous over the whole sphere.
    /// Unit directions of the vertices.
    [[nodiscard]] const std::vector<Vec3>& vertices() const noexcept { return vertices_; }
    /// The vertices at the corners of the cell's quad.
    [[nodiscard]] const std::array<std::uint32_t, 4>& cell_vertices(std::size_t i) const { return cell_vertices_[i]; }
    /// The cells around a vertex, in increasing order.
    [[nodiscard]] std::span<const std::uint32_t> vertex_cells(std::size_t v) const {
        return {vertex_cells_.data() + vertex_first_[v], vertex_first_[v + 1] - vertex_first_[v]};
    }
    /// Area of the cells around a vertex.
    [[nodiscard]] double vertex_area(std::size_t v) const { return vertex_area_[v]; }
    /// Weights (summing to 1) of cell_vertices(i) at a unit direction in cell
    /// i: bilinear in the quad (SphericalQuad::place()), and on an edge only
    /// of its two ends.
    [[nodiscard]] std::array<double, 4> vertex_weights(std::size_t i, const Vec3& dir) const {
        return cells_[i].quad.place(dir).weights();
    }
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
    /// Fills quarters_.
    void keep_quarters();

    /// The middles a quad of a coarser depth is quartered by.
    struct Quarters {
        Vec3 middle;
        std::array<Vec3, 4> side;  ///< of each edge
    };
    /// Of every coarser quad over the cells: base by base, and of each its
    /// depths one after the other, by path.
    std::vector<Quarters> quarters_;
    std::vector<std::array<std::uint32_t, 4>> cell_edges_;
    std::vector<Edge> edges_;
    /// ∇s_i = Σ_e w_ie (s_j − s_i), j = neighbors(i)[e].
    std::vector<std::array<Vec3, 4>> gradient_weights_;
    std::vector<Vec3> vertices_;
    std::vector<std::array<std::uint32_t, 4>> cell_vertices_;
    std::vector<std::uint32_t> vertex_cells_;  ///< of vertex v from vertex_first_[v]
    std::vector<std::size_t> vertex_first_;
    std::vector<double> vertex_area_;
};

}  // namespace sphorex
