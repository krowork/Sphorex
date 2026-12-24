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
    return p.weights[0] * values_[v[0]] + p.weights[1] * values_[v[1]] + p.weights[2] * values_[v[2]];
}

std::pair<double, double> SphereField::range(const SphericalTri& tri, int depth) const {
    if (depth < 0 || depth > kMaxDeepDepth) throw std::invalid_argument("SphereField::range: depth out of range");
    const int d = mesh_->depth();
    const std::size_t cell = mesh_->cell_at(tri.centroid());
    if (depth >= d) {
        // Within one of the field's triangles: between the corners.
        const auto& v = mesh_->cell_vertices(cell);
        double lo = max_, hi = min_;
        for (const Vec3& corner : {tri.a, tri.b, tri.c}) {
            const std::array<double, 3> w = mesh_->vertex_weights(cell, corner);
            const double value = w[0] * values_[v[0]] + w[1] * values_[v[1]] + w[2] * values_[v[2]];
            lo = std::min(lo, value);
            hi = std::max(hi, value);
        }
        return {lo, hi};
    }
    // The field's triangles within it follow one another in surface_index()
    // order: those whose index shares its leading bits.
    const int finer = d - depth;
    const std::size_t first = (cell >> finer) << finer;
    const std::size_t last = first + (std::size_t{1} << finer);
    double lo = max_, hi = min_;
    for (std::size_t i = first; i < last; ++i) {
        for (const std::uint32_t v : mesh_->cell_vertices(i)) {
            lo = std::min(lo, values_[v]);
            hi = std::max(hi, values_[v]);
        }
    }
    return {lo, hi};
}

}  // namespace sphorex
