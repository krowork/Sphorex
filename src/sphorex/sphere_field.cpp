#include "sphorex/sphere_field.hpp"

#include "sphorex/ball_layout.hpp"

#include <algorithm>
#include <stdexcept>

namespace sphorex {

SphereField::SphereField(std::shared_ptr<const SurfaceMesh> mesh, std::vector<double> per_vertex)
    : mesh_(std::move(mesh)), values_(std::move(per_vertex)) {
    if (!mesh_) throw std::invalid_argument("SphereField: no mesh");
    if (values_.size() != mesh_->vertices().size()) {
        throw std::invalid_argument("SphereField: one value per vertex of the mesh is required");
    }
    const auto [lo, hi] = std::minmax_element(values_.begin(), values_.end());
    min_ = *lo;
    max_ = *hi;
}

SphereField SphereField::of_cells(std::shared_ptr<const SurfaceMesh> mesh, const std::vector<double>& per_cell) {
    if (!mesh) throw std::invalid_argument("SphereField: no mesh");
    const VertexField<double> at = mesh->at_vertices(per_cell);
    return {std::move(mesh), std::vector<double>(at.begin(), at.end())};
}

SphereField::Point SphereField::locate(const Vec3& dir) const {
    const std::size_t i = mesh_->cell_at(dir);
    return {i, mesh_->vertex_weights(i, dir.normalized())};
}

double SphereField::at(const Point& p) const {
    const auto& v = mesh_->cell_vertices(p.cell);
    return p.weights[0] * values_[v[0]] + p.weights[1] * values_[v[1]] + p.weights[2] * values_[v[2]] +
           p.weights[3] * values_[v[3]];
}

std::pair<double, double> SphereField::range(const SphericalQuad& quad, int depth) const {
    if (depth < 0 || depth > kMaxDeepDepth) throw std::invalid_argument("SphereField::range: depth out of range");
    double lo = max_, hi = min_;
    const auto take = [&](double value) {
        lo = std::min(lo, value);
        hi = std::max(hi, value);
    };
    if (depth < mesh_->depth()) {
        for (const SphericalQuad& quarter : quad.quarters()) {
            const auto [least, most] = range(quarter, depth + 2);
            take(least);
            take(most);
        }
        return {lo, hi};
    }
    // Each of its triangles is within one cell, whichever way the cells of
    // their depth are turned.
    for (const SphericalTri& half : quad.halves()) {
        const std::size_t cell = mesh_->cell_at(half.centroid());
        double left = 1.0, right = 0.0, low = 1.0, high = 0.0;
        for (const Vec3& corner : {half.a, half.b, half.c}) {
            const SphericalQuad::Place at = mesh_->quad(cell).place(corner);
            left = std::min(left, at.x);
            right = std::max(right, at.x);
            low = std::min(low, at.y);
            high = std::max(high, at.y);
        }
        for (const double x : {left, right}) {
            for (const double y : {low, high}) take(at(Point{cell, SphericalQuad::Place{x, y}.weights()}));
        }
    }
    return {lo, hi};
}

}  // namespace sphorex
