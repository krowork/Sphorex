#include "sphorex/grid.hpp"
#include "detail.hpp"
#include "parallel.hpp"
#include "quarter_holding.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace sphorex {

namespace {

// Base triangle table: (major axis, middle axis) per index t.
// The order walks around the octant centre.
constexpr std::array<int, 6> kMajorAxis = {0, 1, 1, 2, 2, 0};
constexpr std::array<int, 6> kMiddleAxis = {1, 0, 2, 1, 0, 2};

// Inverse: kBaseOf[major][middle] -> t (−1 on the diagonal, never used).
constexpr int kBaseOf[3][3] = {
    {-1, 0, 5},
    {1, -1, 2},
    {4, 3, -1},
};

Vec3 axis_vector(int axis, double sign) {
    switch (axis) {
        case 0: return {sign, 0.0, 0.0};
        case 1: return {0.0, sign, 0.0};
        default: return {0.0, 0.0, sign};
    }
}

void check_depth(int depth) {
    if (depth < 0 || depth > CellId::kMaxDepth) {
        throw std::invalid_argument("Sphorex: depth out of range [0, 40]");
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Surface
// ---------------------------------------------------------------------------

int octant_of(const Vec3& dir) {
    return (dir.x < 0.0 ? 1 : 0) | (dir.y < 0.0 ? 2 : 0) | (dir.z < 0.0 ? 4 : 0);
}

int base_triangle_of(const Vec3& dir) {
    const double m[3] = {std::abs(dir.x), std::abs(dir.y), std::abs(dir.z)};
    // Major axis (ties → lower axis index).
    int major = 0;
    if (m[1] > m[major]) major = 1;
    if (m[2] > m[major]) major = 2;
    // Middle axis among the remaining two (ties → the first one).
    const int o1 = (major + 1) % 3;
    const int o2 = (major + 2) % 3;
    const int first = std::min(o1, o2);
    const int second = std::max(o1, o2);
    const int middle = m[second] > m[first] ? second : first;
    return kBaseOf[major][middle];
}

std::array<int, 3> base_triangle_axes(int tri) {
    if (tri < 0 || tri >= kTrianglesPerOctant) {
        throw std::invalid_argument("base_triangle_axes: triangle out of range [0, 5]");
    }
    const int major = kMajorAxis[static_cast<std::size_t>(tri)];
    const int middle = kMiddleAxis[static_cast<std::size_t>(tri)];
    return {major, middle, 3 - major - middle};
}

SphericalTri base_triangle(int octant, int tri) {
    if (octant < 0 || octant >= kOctants || tri < 0 ||
        tri >= kTrianglesPerOctant) {
        throw std::invalid_argument("base_triangle: octant or triangle out of range");
    }
    const Vec3 signs{(octant & 1) ? -1.0 : 1.0, (octant & 2) ? -1.0 : 1.0,
                     (octant & 4) ? -1.0 : 1.0};
    const int i = kMajorAxis[static_cast<std::size_t>(tri)];
    const int j = kMiddleAxis[static_cast<std::size_t>(tri)];

    const Vec3 vi = axis_vector(i, signs[i]);           // axis vertex (45° angle)
    const Vec3 vj = axis_vector(j, signs[j]);
    const Vec3 mid = geodesic_midpoint(vi, vj);         // edge midpoint (90°)
    const Vec3 center = signs.normalized();             // octant centre (60°)

    // a = right angle, b–c = hypotenuse (refinement edge).
    SphericalTri t{mid, center, vi};
    // Octants with an odd number of negative signs are mirror images: swapping
    // b and c restores counter-clockwise orientation without changing the
    // refinement edge.
    if (t.orientation() < 0.0) {
        std::swap(t.b, t.c);
    }
    return t;
}

SphericalTri base_triangle(int base_index) {
    if (base_index < 0 || base_index >= kBaseTriangles) {
        throw std::invalid_argument("base_triangle: index out of range [0, 47]");
    }
    return base_triangle(base_index / kTrianglesPerOctant,
                         base_index % kTrianglesPerOctant);
}

std::array<SphericalTri, 48> base_triangles() {
    std::array<SphericalTri, 48> out{};
    for (int k = 0; k < kBaseTriangles; ++k) {
        out[static_cast<std::size_t>(k)] = base_triangle(k);
    }
    return out;
}

SphericalQuad surface_quad(CellId id) {
    if (!id.is_valid()) {
        throw std::invalid_argument("surface_quad: invalid CellId");
    }
    return path_quad(id.base(), id.depth(), id.path());
}

std::vector<SurfaceCell> surface_cells(int depth) {
    check_depth(depth);
    const int bits = quad_bits(depth);
    const auto bases = static_cast<std::size_t>(quad_bases(depth));
    std::vector<SurfaceCell> cells(bases << bits);
    detail::in_parallel(cells.size(), [&](const detail::Part& part) {
        const auto [first, last] = part.items(bases);
        for (std::size_t base = first; base < last; ++base) {
            const int b = static_cast<int>(base);
            const auto split = [&](const auto& self, const SphericalQuad& quad, std::uint64_t path, int left) -> void {
                if (left == 0) {
                    cells[(base << bits) | static_cast<std::size_t>(path)] = {CellId::make(b, depth, path), quad};
                    return;
                }
                const std::array<SphericalQuad, 4> quarters = quad.quarters();
                for (std::size_t k = 0; k < 4; ++k) self(self, quarters[k], path << 2 | k, left - 2);
            };
            split(split, path_quad(b, depth & 1, 0), 0, bits);
        }
    });
    return cells;
}

std::size_t surface_index(CellId id) {
    if (!id.is_valid()) {
        throw std::invalid_argument("surface_index: invalid CellId");
    }
    return (static_cast<std::size_t>(id.base()) << quad_bits(id.depth())) | static_cast<std::size_t>(id.path());
}

CellId surface_cell_id(std::size_t index, int depth) {
    check_depth(depth);
    const int bits = quad_bits(depth);
    if (index >= static_cast<std::size_t>(quad_bases(depth)) << bits) {
        throw std::invalid_argument("surface_cell_id: index out of range [0, 24*2^depth)");
    }
    return CellId::make(static_cast<int>(index >> bits), depth, index & ((std::size_t{1} << bits) - 1));
}

CellId locate_surface(const Vec3& dir, int depth) {
    check_depth(depth);
    const QuadPath quad = quad_holding(dir, depth).path;
    return CellId::make(quad.base, depth, quad.path);
}

std::array<CellId, 4> edge_neighbors(CellId id) {
    if (!id.is_valid()) {
        throw std::invalid_argument("edge_neighbors: invalid CellId");
    }
    std::array<CellId, 4> out;
    for (int e = 0; e < 4; ++e) {
        const QuadPath across = quad_across(id.quad(), id.depth(), e).quad;
        out[static_cast<std::size_t>(e)] = CellId::make(across.base, id.depth(), across.path, id.shell());
    }
    return out;
}

SurfaceTiling::SurfaceTiling(int depth, double radius) : depth_(depth), radius_(radius) {
    check_depth(depth);
    if (!(radius > 0.0) || !std::isfinite(radius)) {
        throw std::invalid_argument("SurfaceMesh: radius must be positive");
    }
    cells_ = surface_cells(depth);
    const std::size_t n = cells_.size();
    centroid_.resize(n);
    area_.resize(n);
    neighbors_.resize(n);
    detail::in_parallel(n, [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            centroid_[i] = cells_[i].quad.centroid();
            area_[i] = cells_[i].quad.area() * radius * radius;
            for (int e = 0; e < 4; ++e) {
                const QuadPath across = quad_across(cells_[i].id.quad(), depth, e).quad;
                neighbors_[i][static_cast<std::size_t>(e)] =
                    static_cast<std::uint32_t>(std::size_t{across.base} << quad_bits(depth) | across.path);
            }
        }
    });
}

SurfaceMesh::SurfaceMesh(int depth, double radius) : SurfaceTiling(depth, radius) {
    const std::size_t n = cells_.size();
    cell_edges_.resize(n);
    // Every edge once, from its lower cell; the higher one finds it there.
    edges_.reserve(2 * n);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 4; ++e) {
            const std::uint32_t j = neighbors_[i][e];
            if (j < i) {
                const auto& back = neighbors_[j];
                const auto f = static_cast<std::size_t>(std::ranges::find(back, i) - back.begin());
                cell_edges_[i][e] = cell_edges_[j][f];
                continue;
            }
            cell_edges_[i][e] = static_cast<std::uint32_t>(edges_.size());
            edges_.push_back({static_cast<std::uint32_t>(i), j, 0.0, 0.0, 0.0, {}});
        }
    }
    detail::in_parallel(n, [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            for (std::size_t e = 0; e < 4; ++e) {
                const std::uint32_t j = neighbors_[i][e];
                if (j < i) continue;
                const auto [u, v] = cells_[i].quad.edge(static_cast<int>(e));
                Edge& edge = edges_[cell_edges_[i][e]];
                edge.length = angle_between(u, v) * radius;
                edge.distance = angle_between(centroid_[i], centroid_[j]) * radius;
                edge.direction = cross(v, u).normalized();  // out of i, as it goes round its corners
                const double facing = dot(edge.direction, (centroid_[j] - centroid_[i]).normalized());
                edge.spread = edge.length / edge.distance * facing;
            }
        }
    });
    join_vertices();
    keep_quarters();
    // Least squares gradient: with x_e the neighbours' offsets in the tangent
    // plane, g = (Σ x_e x_eᵀ)⁻¹ Σ x_e Δs_e, so w_e = (Σ x xᵀ)⁻¹ x_e.
    gradient_weights_.resize(n);
    detail::in_parallel(n, [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            const TangentFrame f = tangent_frame(centroid_[i]);
            std::array<double, 4> x{};
            std::array<double, 4> y{};
            double a11 = 0.0, a12 = 0.0, a22 = 0.0;
            for (std::size_t e = 0; e < 4; ++e) {
                const Vec3& c = centroid_[neighbors_[i][e]];
                const Vec3 t = (c - f.up * dot(c, f.up)).normalized() * (angle_between(f.up, c) * radius);
                x[e] = dot(t, f.east);
                y[e] = dot(t, f.north);
                a11 += x[e] * x[e];
                a12 += x[e] * y[e];
                a22 += y[e] * y[e];
            }
            const double det = a11 * a22 - a12 * a12;  // > 0: the offsets span the plane
            for (std::size_t e = 0; e < 4; ++e) {
                const double gx = (a22 * x[e] - a12 * y[e]) / det;
                const double gy = (a11 * y[e] - a12 * x[e]) / det;
                gradient_weights_[i][e] = f.east * gx + f.north * gy;
            }
        }
    });
}

namespace {

/// Quads of a base coarser than those `quarterings` finer: 1 + 4 + 16 + …
std::size_t coarser_quads(int quarterings) { return ((std::size_t{1} << (2 * quarterings)) - 1) / 3; }

}  // namespace

void SurfaceMesh::keep_quarters() {
    const int steps = quad_bits(depth_) / 2;
    const std::size_t per_base = coarser_quads(steps);
    quarters_.resize(static_cast<std::size_t>(quad_bases(depth_)) * per_base);
    for (int base = 0; base < quad_bases(depth_); ++base) {
        const auto split = [&](const auto& self, const SphericalQuad& quad, std::size_t path, int step) -> void {
            if (step == steps) return;
            const std::array<SphericalQuad, 4> quarters = quad.quarters();
            Quarters& kept = quarters_[static_cast<std::size_t>(base) * per_base + coarser_quads(step) + path];
            kept.middle = quarters[0].at[2];
            for (std::uint32_t e = 0; e < 4; ++e) kept.side[e] = quarters[quad_digit(e)].at[(e + 1) % 4];
            for (std::size_t k = 0; k < 4; ++k) self(self, quarters[k], path << 2 | k, step + 1);
        };
        split(split, path_quad(base, depth_ & 1, 0), 0, 0);
    }
}

std::size_t SurfaceMesh::cell_at(const Vec3& dir_in) const {
    // As quad_holding().
    const Vec3 dir = dir_in.length_squared() > 0.0 ? dir_in.normalized() : Vec3{1.0, 0.0, 0.0};
    const std::size_t base = quad_holding(dir_in, depth_ & 1).path.base;  // normalised once
    const int steps = quad_bits(depth_) / 2;
    const Quarters* const kept = quarters_.data() + base * coarser_quads(steps);
    std::size_t path = 0;
    for (int step = 0; step < steps; ++step) {
        const Quarters& q = kept[coarser_quads(step) + path];
        const std::uint32_t corner =
            detail::quarter_holding(q.middle, [&](std::uint32_t e) -> const Vec3& { return q.side[e]; }, dir);
        path = path << 2 | static_cast<std::size_t>(quad_digit(corner));
    }
    return base << (2 * steps) | path;
}

void SurfaceMesh::join_vertices() {
    // Every corner of every cell, joined with the corners it meets across the
    // cell's edges: the corners left standing for a group are the vertices.
    const std::size_t n = size();
    std::vector<std::size_t> parent(4 * n);
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    auto root = [&](std::size_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 4; ++e) {
            // The two go round their edge opposite ways.
            const std::size_t other = neighbors_[i][e];
            const auto its = static_cast<std::size_t>(quad_across(cells_[i].id.quad(), depth_, static_cast<int>(e)).edge);
            for (const auto& [mine, theirs] : {std::pair{e, (its + 1) % 4}, std::pair{(e + 1) % 4, its}}) {
                const std::size_t a = root(4 * i + mine);
                const std::size_t b = root(4 * other + theirs);
                parent[std::max(a, b)] = std::min(a, b);
            }
        }
    }
    cell_vertices_.resize(n);
    for (std::size_t x = 0; x < 4 * n; ++x) {
        const std::size_t r = root(x);  // r ≤ x: numbered already unless it is x
        if (r == x) {
            cell_vertices_[x / 4][x % 4] = static_cast<std::uint32_t>(vertices_.size());
            vertices_.push_back(cells_[x / 4].quad.at[x % 4].normalized());
        } else {
            cell_vertices_[x / 4][x % 4] = cell_vertices_[r / 4][r % 4];
        }
    }
    vertex_first_.assign(vertices_.size() + 1, 0);
    vertex_area_.assign(vertices_.size(), 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        for (const std::uint32_t v : cell_vertices_[i]) {
            ++vertex_first_[v + 1];
            vertex_area_[v] += area_[i];
        }
    }
    std::partial_sum(vertex_first_.begin(), vertex_first_.end(), vertex_first_.begin());
    vertex_cells_.resize(4 * n);
    std::vector<std::size_t> next(vertex_first_.begin(), vertex_first_.end() - 1);
    for (std::size_t i = 0; i < n; ++i) {
        for (const std::uint32_t v : cell_vertices_[i]) vertex_cells_[next[v]++] = static_cast<std::uint32_t>(i);
    }
}

SurfaceMesh SurfaceMesh::scaled(double radius) const {
    if (!(radius > 0.0) || !std::isfinite(radius)) {
        throw std::invalid_argument("SurfaceMesh::scaled: radius must be positive");
    }
    SurfaceMesh out = *this;
    const double f = radius / radius_;
    out.radius_ = radius;
    for (double& a : out.area_) a *= f * f;
    for (double& a : out.vertex_area_) a *= f * f;
    for (Edge& e : out.edges_) {
        e.length *= f;
        e.distance *= f;
    }
    for (auto& w : out.gradient_weights_) {
        for (Vec3& v : w) v /= f;
    }
    return out;
}

void SurfaceMesh::gradient(std::span<const double> field, std::vector<Vec3>& out) const {
    if (field.size() != size()) {
        throw std::invalid_argument("SurfaceMesh::gradient: one value per cell is required");
    }
    out.assign(size(), Vec3{});
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (std::size_t e = 0; e < 4; ++e) {
            out[i] += gradient_weights_[i][e] * (field[neighbors_[i][e]] - field[i]);
        }
    }
}

std::vector<Vec3> SurfaceMesh::gradient(std::span<const double> field) const {
    std::vector<Vec3> out;
    gradient(field, out);
    return out;
}

}  // namespace sphorex
