#include "sphorex/grid.hpp"
#include "parallel.hpp"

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

constexpr double kRadialTolerance = 1e-12;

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
    if (tri < 0 || tri >= CellId::kTrianglesPerOctant) {
        throw std::invalid_argument("base_triangle_axes: triangle out of range [0, 5]");
    }
    const int major = kMajorAxis[static_cast<std::size_t>(tri)];
    const int middle = kMiddleAxis[static_cast<std::size_t>(tri)];
    return {major, middle, 3 - major - middle};
}

SphericalTri base_triangle(int octant, int tri) {
    if (octant < 0 || octant >= CellId::kNumOctants || tri < 0 ||
        tri >= CellId::kTrianglesPerOctant) {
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
    if (base_index < 0 || base_index >= CellId::kNumBaseTriangles) {
        throw std::invalid_argument("base_triangle: index out of range [0, 47]");
    }
    return base_triangle(base_index / CellId::kTrianglesPerOctant,
                         base_index % CellId::kTrianglesPerOctant);
}

std::array<SphericalTri, 48> base_triangles() {
    std::array<SphericalTri, 48> out{};
    for (int k = 0; k < CellId::kNumBaseTriangles; ++k) {
        out[static_cast<std::size_t>(k)] = base_triangle(k);
    }
    return out;
}

SphericalTri surface_triangle(CellId id) {
    if (!id.is_valid()) {
        throw std::invalid_argument("surface_triangle: invalid CellId");
    }
    SphericalTri tri = base_triangle(id.octant(), id.base_triangle());
    for (int level = 1; level <= id.depth(); ++level) {
        const auto [c0, c1] = tri.bisect();
        tri = id.child_at_level(level) == 0 ? c0 : c1;
    }
    return tri;
}

namespace {

/// Bisects `tri` down to the cells. `node`: its number in the tree of its base
/// triangle, 1 at the root, whose halves are 2·node and 2·node + 1.
/// on_split(node, middle, apex) is told of every bisection, and
/// on_cell(path, tri) of every cell.
template <class OnSplit, class OnCell>
void split_triangle(const SphericalTri& tri, std::size_t node, std::size_t per_base, OnSplit&& on_split,
                    OnCell&& on_cell) {
    if (node >= per_base) {
        on_cell(node - per_base, tri);
        return;
    }
    // As SphericalTri::bisect().
    const Vec3 m = geodesic_midpoint(tri.b, tri.c);
    on_split(node, m, tri.a);
    split_triangle({m, tri.a, tri.b}, 2 * node, per_base, on_split, on_cell);
    split_triangle({m, tri.c, tri.a}, 2 * node + 1, per_base, on_split, on_cell);
}

/// Every surface cell at a depth. on_split(base, node, middle, apex) is told
/// of every bisection, by several threads.
template <class OnSplit>
std::vector<SurfaceCell> split_sphere(int depth, OnSplit&& on_split) {
    check_depth(depth);
    const std::size_t per_base = std::size_t{1} << depth;
    std::vector<SurfaceCell> cells(CellId::kNumBaseTriangles * per_base);
    detail::in_parallel(cells.size(), [&](const detail::Part& part) {
        const auto [first, last] = part.items(CellId::kNumBaseTriangles);
        for (std::size_t base = first; base < last; ++base) {
            const int b = static_cast<int>(base);
            split_triangle(
                base_triangle(b), 1, per_base,
                [&](std::size_t node, const Vec3& middle, const Vec3& apex) { on_split(base, node, middle, apex); },
                [&](std::size_t path, const SphericalTri& tri) {
                    cells[base * per_base + path] = {CellId::from_base_index(b, depth, path), tri};
                });
        }
    });
    return cells;
}

}  // namespace

std::vector<SurfaceCell> surface_cells(int depth) {
    return split_sphere(depth, [](std::size_t, std::size_t, const Vec3&, const Vec3&) {});
}

std::size_t surface_index(CellId id) {
    if (!id.is_valid()) {
        throw std::invalid_argument("surface_index: invalid CellId");
    }
    return (static_cast<std::size_t>(id.base_index()) << id.depth()) | static_cast<std::size_t>(id.path());
}

CellId surface_cell_id(std::size_t index, int depth) {
    check_depth(depth);
    const std::size_t count = static_cast<std::size_t>(CellId::kNumBaseTriangles) << depth;
    if (index >= count) {
        throw std::invalid_argument("surface_cell_id: index out of range [0, 48*2^depth)");
    }
    const std::size_t mask = (std::size_t{1} << depth) - 1;
    return CellId::from_base_index(static_cast<int>(index >> depth), depth, index & mask);
}

CellId locate_surface(const Vec3& dir_in, int depth) {
    check_depth(depth);
    const Vec3 dir = dir_in.length_squared() > 0.0 ? dir_in : Vec3{1.0, 0.0, 0.0};

    // 1) Octant and base triangle: exact comparisons of signs and |coords|.
    const int octant = octant_of(dir);
    const int base = base_triangle_of(dir);
    SphericalTri tri = base_triangle(octant, base);

    // 2) Descend the bisection hierarchy: one side test per level against the
    //    plane separating the two children.
    std::uint64_t path = 0;
    for (int level = 0; level < depth; ++level) {
        const int side = tri.child_containing(dir);
        const auto [c0, c1] = tri.bisect();
        tri = side == 0 ? c0 : c1;
        path = (path << 1) | static_cast<std::uint64_t>(side);
    }
    return CellId::make(octant, base, depth, path, 0);
}

namespace {

/// A direction just across each edge of a cell, in the cell on the other side.
std::array<Vec3, 3> across_edges(const SphericalTri& t) {
    const Vec3 centre = t.vertex_centroid();
    std::array<Vec3, 3> out;
    for (std::size_t e = 0; e < 3; ++e) {
        const auto [u, v] = t.edge(static_cast<int>(e));
        // Step from the edge's midpoint along the tangent direction pointing
        // away from the cell. The step is a tiny fraction of the edge length,
        // so it lands in the cell on the other side.
        const Vec3 m = geodesic_midpoint(u, v);
        Vec3 away = m - centre;
        away -= m * dot(away, m);
        const double step = angle_between(u, v) * 1e-4;
        out[e] = (m + away.normalized() * step).normalized();
    }
    return out;
}

/// The cells across the edges b–c, c–a and a–b of a cell (by surface index
/// at its depth), and for each which edge of that cell is the one they share.
struct EdgeLinks {
    std::array<std::uint32_t, 3> cell;
    std::array<std::uint8_t, 3> twin;
};

/// Those of the base triangles, found from their geometry once.
const std::array<EdgeLinks, CellId::kNumBaseTriangles>& base_links() {
    static const auto links = [] {
        std::array<EdgeLinks, CellId::kNumBaseTriangles> out{};
        for (std::size_t base = 0; base < out.size(); ++base) {
            const std::array<Vec3, 3> across = across_edges(base_triangle(static_cast<int>(base)));
            for (std::size_t e = 0; e < 3; ++e) {
                out[base].cell[e] = static_cast<std::uint32_t>(surface_index(locate_surface(across[e], 0)));
            }
        }
        for (std::size_t base = 0; base < out.size(); ++base) {
            for (std::size_t e = 0; e < 3; ++e) {
                const std::array<std::uint32_t, 3>& other = out[out[base].cell[e]].cell;
                out[base].twin[e] = static_cast<std::uint8_t>(std::ranges::find(other, base) - other.begin());
            }
        }
        return out;
    }();
    return links;
}

/// The links of half `side` of cell i, from those of the cell. Two cells
/// across the edge b–c are split at the same point of it, and walk it in
/// opposite directions: the half with b lies across from the other's half
/// with c. The edges c–a and a–b are not split: each stays whole in one half,
/// the first (m, a, b) keeping a–b and the second (m, c, a) c–a. So every half
/// meets its neighbours by the same edges: the whole one by their own whole
/// one (b–c of a half), the halves of b–c by their a–b and c–a, in turn.
EdgeLinks half_links(std::uint32_t i, const EdgeLinks& links, std::uint32_t side) {
    // The half of a neighbour that keeps the edge shared with i: the second
    // if that is its c–a, the first if its a–b.
    auto half_of = [&](std::size_t e) { return 2 * links.cell[e] + (links.twin[e] == 1 ? 1u : 0u); };
    const std::uint32_t bc = links.cell[0];
    if (side == 0) return {{half_of(2), 2 * bc + 1, 2 * i + 1}, {0, 2, 1}};  // (m, a, b)
    return {{half_of(1), 2 * i, 2 * bc}, {0, 2, 1}};                           // (m, c, a)
}

}  // namespace

std::array<CellId, 3> edge_neighbors(CellId id) {
    const std::size_t index = surface_index(id);  // throws if invalid
    const int depth = id.depth();
    // Down the bisections to the cell, from its base triangle.
    auto cell = static_cast<std::uint32_t>(index >> depth);
    EdgeLinks links = base_links()[cell];
    for (int level = depth - 1; level >= 0; --level) {
        const auto side = static_cast<std::uint32_t>((index >> level) & 1u);
        links = half_links(cell, links, side);
        cell = 2 * cell + side;
    }
    std::array<CellId, 3> out;
    for (std::size_t e = 0; e < 3; ++e) out[e] = surface_cell_id(links.cell[e], depth).with_shell(id.shell());
    return out;
}

SurfaceTiling::SurfaceTiling(int depth, double radius, bool keep_bisections) : depth_(depth), radius_(radius) {
    check_depth(depth);
    if (!(radius > 0.0) || !std::isfinite(radius)) {
        throw std::invalid_argument("SurfaceMesh: radius must be positive");
    }
    if (keep_bisections) {
        const std::size_t per_base = std::size_t{1} << depth;
        bisections_.resize(CellId::kNumBaseTriangles * per_base);
        cells_ = split_sphere(depth, [&](std::size_t base, std::size_t node, const Vec3& middle, const Vec3& apex) {
            bisections_[base * per_base + node] = {middle, apex};
        });
    } else {
        cells_ = surface_cells(depth);
    }
    const std::size_t n = cells_.size();
    centroid_.resize(n);
    area_.resize(n);
    detail::in_parallel(n, [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            centroid_[i] = cells_[i].tri.centroid();
            area_[i] = cells_[i].tri.area(radius);
        }
    });
    find_neighbors();
}

void SurfaceTiling::find_neighbors() {
    // From those of the base triangles, level by level (half_links()).
    const auto& bases = base_links();
    std::vector<EdgeLinks> links(bases.begin(), bases.end());
    std::vector<EdgeLinks> halves;
    for (int level = 0; level < depth_; ++level) {
        halves.resize(2 * links.size());
        detail::in_parallel(links.size(), [&](const detail::Part& part) {
            for (std::size_t i = part.first(); i < part.last(); ++i) {
                const auto cell = static_cast<std::uint32_t>(i);
                halves[2 * i] = half_links(cell, links[i], 0);
                halves[2 * i + 1] = half_links(cell, links[i], 1);
            }
        });
        links.swap(halves);
    }
    neighbors_.resize(links.size());
    for (std::size_t i = 0; i < links.size(); ++i) neighbors_[i] = links[i].cell;
}

SurfaceMesh::SurfaceMesh(int depth, double radius) : SurfaceTiling(depth, radius, true) {
    const std::size_t n = cells_.size();
    cell_edges_.resize(n);
    // Every edge once, from its lower cell; the higher one finds it there.
    edges_.reserve(n * 3 / 2);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 3; ++e) {
            const std::uint32_t j = neighbors_[i][e];
            if (j < i) {
                const auto& back = neighbors_[j];
                const std::size_t f = back[0] == i ? 0 : (back[1] == i ? 1 : 2);
                cell_edges_[i][e] = cell_edges_[j][f];
                continue;
            }
            cell_edges_[i][e] = static_cast<std::uint32_t>(edges_.size());
            edges_.push_back({static_cast<std::uint32_t>(i), j, 0.0, 0.0, {}});
        }
    }
    detail::in_parallel(n, [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            for (std::size_t e = 0; e < 3; ++e) {
                const std::uint32_t j = neighbors_[i][e];
                if (j < i) continue;
                const auto [u, v] = cells_[i].tri.edge(static_cast<int>(e));
                Edge& edge = edges_[cell_edges_[i][e]];
                edge.length = angle_between(u, v) * radius;
                edge.distance = angle_between(centroid_[i], centroid_[j]) * radius;
                edge.direction = (centroid_[j] - centroid_[i]).normalized();
            }
        }
    });
    join_vertices();
    // Least squares gradient: with x_e the neighbours' offsets in the tangent
    // plane, g = (Σ x_e x_eᵀ)⁻¹ Σ x_e Δs_e, so w_e = (Σ x xᵀ)⁻¹ x_e.
    gradient_weights_.resize(n);
    detail::in_parallel(n, [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            const TangentFrame f = tangent_frame(centroid_[i]);
            std::array<double, 3> x{};
            std::array<double, 3> y{};
            double a11 = 0.0, a12 = 0.0, a22 = 0.0;
            for (std::size_t e = 0; e < 3; ++e) {
                const Vec3& c = centroid_[neighbors_[i][e]];
                const Vec3 t = (c - f.up * dot(c, f.up)).normalized() * (angle_between(f.up, c) * radius);
                x[e] = dot(t, f.east);
                y[e] = dot(t, f.north);
                a11 += x[e] * x[e];
                a12 += x[e] * y[e];
                a22 += y[e] * y[e];
            }
            const double det = a11 * a22 - a12 * a12;  // > 0: the three offsets span the plane
            for (std::size_t e = 0; e < 3; ++e) {
                const double gx = (a22 * x[e] - a12 * y[e]) / det;
                const double gy = (a11 * y[e] - a12 * x[e]) / det;
                gradient_weights_[i][e] = f.east * gx + f.north * gy;
            }
        }
    });
}

std::size_t SurfaceMesh::cell_at(const Vec3& dir_in) const {
    // As locate_surface().
    const Vec3 dir = dir_in.length_squared() > 0.0 ? dir_in : Vec3{1.0, 0.0, 0.0};
    const auto base = static_cast<std::size_t>(octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir));
    const std::size_t per_base = std::size_t{1} << depth_;
    const Bisection* const tree = bisections_.data() + base * per_base;
    std::size_t node = 1;
    while (node < per_base) {
        const Bisection& split = tree[node];
        node = 2 * node + (triple(split.middle, split.apex, dir) >= 0.0 ? 0 : 1);
    }
    return base * per_base + node - per_base;
}

void SurfaceMesh::join_vertices() {
    // Every corner of every cell, joined with the corners it meets across the
    // cell's edges: the corners left standing for a group are the vertices.
    const std::size_t n = size();
    auto corner = [&](std::size_t i, std::size_t v) -> const Vec3& {
        const SphericalTri& t = cells_[i].tri;
        return v == 0 ? t.a : v == 1 ? t.b : t.c;
    };
    std::vector<std::size_t> parent(3 * n);
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    auto root = [&](std::size_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 3; ++e) {
            const std::size_t other = neighbors_[i][e];
            for (std::size_t v = 0; v < 3; ++v) {
                if (v == e) continue;  // opposite the edge
                std::size_t same = 0;
                for (std::size_t u = 1; u < 3; ++u) {
                    if ((corner(other, u) - corner(i, v)).length_squared() <
                        (corner(other, same) - corner(i, v)).length_squared()) {
                        same = u;
                    }
                }
                const std::size_t a = root(3 * i + v);
                const std::size_t b = root(3 * other + same);
                parent[std::max(a, b)] = std::min(a, b);
            }
        }
    }
    cell_vertices_.resize(n);
    for (std::size_t x = 0; x < 3 * n; ++x) {
        const std::size_t r = root(x);  // r ≤ x: numbered already unless it is x
        if (r == x) {
            cell_vertices_[x / 3][x % 3] = static_cast<std::uint32_t>(vertices_.size());
            vertices_.push_back(corner(x / 3, x % 3).normalized());
        } else {
            cell_vertices_[x / 3][x % 3] = cell_vertices_[r / 3][r % 3];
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
    vertex_cells_.resize(3 * n);
    std::vector<std::size_t> next(vertex_first_.begin(), vertex_first_.end() - 1);
    for (std::size_t i = 0; i < n; ++i) {
        for (const std::uint32_t v : cell_vertices_[i]) vertex_cells_[next[v]++] = static_cast<std::uint32_t>(i);
    }
}

std::array<double, 3> SurfaceMesh::vertex_weights(std::size_t i, const Vec3& dir) const {
    const SphericalTri& t = cells_[i].tri;
    std::array<double, 3> w{std::max(0.0, dot(dir, cross(t.b, t.c))), std::max(0.0, dot(dir, cross(t.c, t.a))),
                            std::max(0.0, dot(dir, cross(t.a, t.b)))};
    const double sum = w[0] + w[1] + w[2];
    for (double& x : w) x /= sum;
    return w;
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
        for (std::size_t e = 0; e < 3; ++e) {
            out[i] += gradient_weights_[i][e] * (field[neighbors_[i][e]] - field[i]);
        }
    }
}

std::vector<Vec3> SurfaceMesh::gradient(std::span<const double> field) const {
    std::vector<Vec3> out;
    gradient(field, out);
    return out;
}

// ---------------------------------------------------------------------------
// Radial shells
// ---------------------------------------------------------------------------

RadialLayers::RadialLayers(double r_min, double r_max, std::uint32_t num_shells, RadialMode mode)
    : r_min_(r_min), r_max_(r_max), num_shells_(num_shells), mode_(mode) {
    if (!(r_min >= 0.0) || !(r_max > r_min) || !std::isfinite(r_max)) {
        throw std::invalid_argument("RadialLayers: requires 0 <= r_min < r_max");
    }
    if (num_shells == 0 || num_shells > CellId::kMaxShells) {
        throw std::invalid_argument("RadialLayers: num_shells out of range [1, 4096]");
    }
}

double RadialLayers::boundary(std::uint32_t k) const {
    if (k > num_shells_) {
        throw std::out_of_range("RadialLayers::boundary: k > num_shells");
    }
    // Exact endpoints (avoids cbrt rounding at r_min / r_max).
    if (k == 0) return r_min_;
    if (k == num_shells_) return r_max_;
    const double f = static_cast<double>(k) / static_cast<double>(num_shells_);
    switch (mode_) {
        case RadialMode::Linear:
            return r_min_ + f * (r_max_ - r_min_);
        case RadialMode::ConstantVolume: {
            const double r0 = r_min_ * r_min_ * r_min_;
            const double r1 = r_max_ * r_max_ * r_max_;
            return std::cbrt(r0 + f * (r1 - r0));
        }
    }
    return r_min_;  // unreachable
}

std::pair<double, double> RadialLayers::shell_interval(std::uint32_t shell) const {
    if (shell >= num_shells_) {
        throw std::out_of_range("RadialLayers::shell_interval: no such shell");
    }
    return {boundary(shell), boundary(shell + 1)};
}

std::optional<std::uint32_t> RadialLayers::shell_of(double r) const {
    // The negated comparison also rejects NaN.
    if (!(r >= r_min_ * (1.0 - kRadialTolerance)) || !(r <= r_max_ * (1.0 + kRadialTolerance))) {
        return std::nullopt;
    }
    // Analytic estimate (inverse of boundary) ...
    double f = 0.0;
    switch (mode_) {
        case RadialMode::Linear:
            f = (r - r_min_) / (r_max_ - r_min_);
            break;
        case RadialMode::ConstantVolume: {
            const double r0 = r_min_ * r_min_ * r_min_;
            const double r1 = r_max_ * r_max_ * r_max_;
            f = (r * r * r - r0) / (r1 - r0);
            break;
        }
    }
    const double last = static_cast<double>(num_shells_ - 1);
    auto shell = static_cast<std::uint32_t>(
        std::clamp(std::floor(f * static_cast<double>(num_shells_)), 0.0, last));
    // ... and a correction so the result is bit-for-bit consistent with
    // boundary(): shell s is exactly [boundary(s), boundary(s+1)).
    if (shell > 0 && r < boundary(shell)) {
        --shell;
    } else if (shell + 1 < num_shells_ && r >= boundary(shell + 1)) {
        ++shell;
    }
    return shell;
}

double RadialLayers::shell_volume(std::uint32_t shell) const {
    const auto [ri, ro] = shell_interval(shell);
    return 4.0 / 3.0 * kPi * (ro * ro * ro - ri * ri * ri);
}

// ---------------------------------------------------------------------------
// Volumetric cell
// ---------------------------------------------------------------------------

double VolumeCell::volume() const {
    return solid_angle() * (r_outer * r_outer * r_outer - r_inner * r_inner * r_inner) / 3.0;
}

Vec3 VolumeCell::centroid() const {
    const double omega = solid_angle();
    if (!(omega > 0.0)) {
        return representative_point();
    }
    const Vec3 mean_dir = tri.area_moment() / omega;  // |mean_dir| < 1
    const double ri3 = r_inner * r_inner * r_inner;
    const double ro3 = r_outer * r_outer * r_outer;
    if (ro3 - ri3 <= 0.0) {
        return mean_dir * r_outer;  // degenerate cell (zero-thickness shell)
    }
    const double ri4 = ri3 * r_inner;
    const double ro4 = ro3 * r_outer;
    const double radial = 3.0 * (ro4 - ri4) / (4.0 * (ro3 - ri3));
    return mean_dir * radial;
}

Vec3 VolumeCell::representative_point() const {
    const double r_mid = std::cbrt(0.5 * (r_inner * r_inner * r_inner + r_outer * r_outer * r_outer));
    return tri.centroid() * r_mid;
}

bool VolumeCell::contains(const Vec3& p, double eps) const {
    const double r = p.length();
    if (r < r_inner - eps || r > r_outer + eps) {
        return false;
    }
    return r == 0.0 || tri.contains(p, eps);
}

std::array<Vec3, 6> VolumeCell::corners() const {
    return {tri.a * r_inner, tri.b * r_inner, tri.c * r_inner,
            tri.a * r_outer, tri.b * r_outer, tri.c * r_outer};
}

// ---------------------------------------------------------------------------
// Grid
// ---------------------------------------------------------------------------

Grid::Grid(const GridConfig& config)
    : config_(config),
      layers_(config.r_min, config.radius, config.num_shells, config.radial_mode) {
    check_depth(config.depth);
}

std::size_t Grid::surface_cell_count() const noexcept {
    return static_cast<std::size_t>(CellId::kNumBaseTriangles) << config_.depth;
}

std::size_t Grid::cell_count() const noexcept {
    return surface_cell_count() * config_.num_shells;
}

VolumeCell Grid::cell(CellId id) const {
    if (!id.is_valid() || id.shell() >= layers_.num_shells()) {
        throw std::out_of_range("Grid::cell: invalid ID or nonexistent shell");
    }
    const auto [ri, ro] = layers_.shell_interval(id.shell());
    return VolumeCell{id, surface_triangle(id), ri, ro};
}

std::vector<VolumeCell> Grid::cells() const {
    std::vector<VolumeCell> out;
    out.reserve(cell_count());
    const int depth = config_.depth;
    // Loop order = CellId bit order (base, shell, path) so the result comes
    // out sorted.
    for (int b = 0; b < CellId::kNumBaseTriangles; ++b) {
        const std::vector<SphericalTri> tris = subdivide(base_triangle(b), depth);
        for (std::uint32_t s = 0; s < layers_.num_shells(); ++s) {
            const auto [ri, ro] = layers_.shell_interval(s);
            for (std::size_t p = 0; p < tris.size(); ++p) {
                out.push_back({CellId::from_base_index(b, depth, p, s), tris[p], ri, ro});
            }
        }
    }
    return out;
}

std::optional<CellId> Grid::point_to_cell(const Vec3& point) const {
    const double r = point.length();
    const std::optional<std::uint32_t> shell = layers_.shell_of(r);
    if (!shell) {
        return std::nullopt;
    }
    // At the origin the direction is undefined: locate_surface maps it to +X.
    return locate_surface(point, config_.depth).with_shell(*shell);
}

std::optional<CellId> point_to_cell(const Vec3& point, int max_depth, std::uint32_t num_shells,
                                    RadialMode mode, double r_min, double r_max) {
    const RadialLayers layers(r_min, r_max, num_shells, mode);
    const std::optional<std::uint32_t> shell = layers.shell_of(point.length());
    if (!shell) {
        return std::nullopt;
    }
    return locate_surface(point, max_depth).with_shell(*shell);
}

}  // namespace sphorex
