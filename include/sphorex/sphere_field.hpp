// Sphorex — a value over the sphere, given at the vertices of the cells of
// one depth and bilinear within each, to be read at any direction and bounded
// over any quad of the grid.
//
// The models of a planet (its climate, its biomes) are worked out on its
// columns, a few hundred kilometres wide. A SphereField carries one of them
// down to any scale: the value at a direction is that of the vertices of the
// cell it is in, weighted as SurfaceMesh::vertex_weights() does, so it
// is continuous, and flat nowhere but where the vertices agree.
//
// Bounds. A part of a cell between great circles lies within the places of its
// corners (SphericalQuad::place()), and over those the field, bilinear, lies
// between its values at their extremes: range() is never too narrow. Over a quad
// of as many cells as it holds whole, it is exact.
#pragma once

#include "sphorex/grid.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace sphorex {

class SphereField {
public:
    /// One value per vertex of the mesh (SurfaceMesh::vertices()). Throws
    /// std::invalid_argument for a null mesh or another number of values.
    SphereField(std::shared_ptr<const SurfaceMesh> mesh, std::vector<double> per_vertex);
    /// From one value per cell: each vertex the mean of the cells around it,
    /// by area (SurfaceMesh::at_vertices()). Throws as the constructor.
    [[nodiscard]] static SphereField of_cells(std::shared_ptr<const SurfaceMesh> mesh,
                                              const std::vector<double>& per_cell);

    [[nodiscard]] const SurfaceMesh& mesh() const noexcept { return *mesh_; }
    [[nodiscard]] int depth() const noexcept { return mesh_->depth(); }
    [[nodiscard]] std::span<const double> values() const noexcept { return values_; }
    /// The least and greatest of all.
    [[nodiscard]] double min() const noexcept { return min_; }
    [[nodiscard]] double max() const noexcept { return max_; }

    /// The value towards a direction (any length but 0).
    [[nodiscard]] double at(const Vec3& dir) const { return at(locate(dir)); }
    /// Where a direction is in the mesh: its cell and the weights of its
    /// vertices. Fields on the same mesh can share it.
    struct Point {
        std::size_t cell = 0;
        std::array<double, 4> weights{};
    };
    [[nodiscard]] Point locate(const Vec3& dir) const;
    /// The value at a point of locate(), of this field or of another on the
    /// same mesh.
    [[nodiscard]] double at(const Point& point) const;
    /// Bounds of at() over a quad of the grid at `depth` (path_quad(), or a
    /// DeepBall's), as the top of this header says. Throws
    /// std::invalid_argument for a depth out of [0, kMaxDeepDepth].
    [[nodiscard]] std::pair<double, double> range(const SphericalQuad& quad, int depth) const;

private:
    std::shared_ptr<const SurfaceMesh> mesh_;
    std::vector<double> values_;
    double min_ = 0.0;
    double max_ = 0.0;
};

}  // namespace sphorex
