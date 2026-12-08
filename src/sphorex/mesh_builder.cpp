#include "sphorex/mesh_builder.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <utility>

namespace sphorex {

// ---------------------------------------------------------------------------
// MeshData
// ---------------------------------------------------------------------------

void MeshData::append(const MeshData& other) {
    const auto offset = static_cast<std::uint32_t>(positions.size());
    positions.insert(positions.end(), other.positions.begin(), other.positions.end());
    normals.insert(normals.end(), other.normals.begin(), other.normals.end());
    uvs.insert(uvs.end(), other.uvs.begin(), other.uvs.end());
    indices.reserve(indices.size() + other.indices.size());
    for (const std::uint32_t i : other.indices) {
        indices.push_back(i + offset);
    }
}

void MeshData::clear() {
    positions.clear();
    normals.clear();
    uvs.clear();
    indices.clear();
}

bool MeshData::is_valid() const {
    if (normals.size() != positions.size() || uvs.size() != positions.size() ||
        indices.size() % 3 != 0) {
        return false;
    }
    return std::all_of(indices.begin(), indices.end(),
                       [n = positions.size()](std::uint32_t i) { return i < n; });
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

namespace {

/// Octahedral map: projects the direction onto the octahedron
/// |x|+|y|+|z| = 1 and unfolds the southern hemisphere onto the corners of the
/// square [0,1]².
Vec2 octahedral_uv(const Vec3& d) {
    auto sign_not_zero = [](double v) { return v < 0.0 ? -1.0 : 1.0; };
    const double l1 = std::abs(d.x) + std::abs(d.y) + std::abs(d.z);
    if (l1 <= 0.0) {
        return {0.5, 0.5};
    }
    double u = d.x / l1;
    double v = d.y / l1;
    if (d.z < 0.0) {
        const double fu = (1.0 - std::abs(v)) * sign_not_zero(u);
        const double fv = (1.0 - std::abs(u)) * sign_not_zero(v);
        u = fu;
        v = fv;
    }
    return {0.5 * u + 0.5, 0.5 * v + 0.5};
}

/// Tessellation lattice point: linear interpolation of the vertices followed
/// by normalization. On the edges (one zero weight) the result lies exactly on
/// the great-circle arc, so caps and walls sharing an edge produce the same
/// positions (watertight mesh).
Vec3 lattice_dir(const Vec3& a, const Vec3& b, const Vec3& c, int k, int i, int j) {
    const double wa = static_cast<double>(k - i - j);
    const double wb = static_cast<double>(i);
    const double wc = static_cast<double>(j);
    return (wa * a + wb * b + wc * c).normalized();
}

Vec3 edge_dir(const Vec3& u, const Vec3& v, int k, int s) {
    return (static_cast<double>(k - s) * u + static_cast<double>(s) * v).normalized();
}

class Builder {
public:
    explicit Builder(MeshData& mesh) : mesh_(mesh) {}

    std::uint32_t add_vertex(const Vec3& p, const Vec3& n, const Vec2& uv) {
        if (mesh_.positions.size() >= std::numeric_limits<std::uint32_t>::max()) {
            throw std::length_error("MeshData: too many vertices for 32-bit indices");
        }
        mesh_.positions.push_back(p);
        mesh_.normals.push_back(n);
        mesh_.uvs.push_back(uv);
        return static_cast<std::uint32_t>(mesh_.positions.size() - 1);
    }

    /// Adds a triangle, oriented so that its geometric normal points towards
    /// `outward`. Degenerate (zero-area) triangles are dropped.
    void add_triangle(std::uint32_t i0, std::uint32_t i1, std::uint32_t i2, const Vec3& outward) {
        const Vec3& p0 = mesh_.positions[i0];
        const Vec3& p1 = mesh_.positions[i1];
        const Vec3& p2 = mesh_.positions[i2];
        const Vec3 n = cross(p1 - p0, p2 - p0);
        if (n.length_squared() <= std::numeric_limits<double>::min()) {
            return;
        }
        if (dot(n, outward) < 0.0) {
            std::swap(i1, i2);
        }
        mesh_.indices.insert(mesh_.indices.end(), {i0, i1, i2});
    }

private:
    MeshData& mesh_;
};

/// Tessellated spherical cap at radius `radius`. `facing_out` = normals point
/// away from the sphere (outer cap); otherwise towards the origin.
void emit_cap(Builder& builder, const SphericalTri& tri, double radius, int k, UvMode uv_mode,
              bool facing_out) {
    const double sign = facing_out ? 1.0 : -1.0;
    const auto stride = static_cast<std::size_t>(k + 1);
    std::vector<std::uint32_t> ids(stride * stride, 0);
    auto at = [&](int i, int j) -> std::uint32_t& {
        return ids[static_cast<std::size_t>(i) * stride + static_cast<std::size_t>(j)];
    };

    const double inv_k = 1.0 / static_cast<double>(k);
    for (int i = 0; i <= k; ++i) {
        for (int j = 0; i + j <= k; ++j) {
            const Vec3 dir = lattice_dir(tri.a, tri.b, tri.c, k, i, j);
            const Vec2 uv = uv_mode == UvMode::Octahedral
                                ? octahedral_uv(dir)
                                : Vec2{static_cast<double>(i) * inv_k, static_cast<double>(j) * inv_k};
            at(i, j) = builder.add_vertex(dir * radius, dir * sign, uv);
        }
    }

    const Vec3 outward = tri.vertex_centroid() * sign;
    for (int i = 0; i < k; ++i) {
        for (int j = 0; i + j < k; ++j) {
            builder.add_triangle(at(i, j), at(i + 1, j), at(i, j + 1), outward);
            if (i + j + 1 < k) {
                builder.add_triangle(at(i + 1, j), at(i + 1, j + 1), at(i, j + 1), outward);
            }
        }
    }
}

/// Flat side wall under edge u→v (walked counter-clockwise). It lies in the
/// plane of the u–v great circle; since the third vertex w satisfies
/// (u×v)·w > 0, the outward normal is −normalize(u×v).
void emit_wall(Builder& builder, const Vec3& u, const Vec3& v, double r_inner, double r_outer,
               int k, UvMode uv_mode) {
    const Vec3 normal = -cross(u, v).normalized();
    const double inv_k = 1.0 / static_cast<double>(k);

    std::vector<std::uint32_t> inner(static_cast<std::size_t>(k + 1));
    std::vector<std::uint32_t> outer(static_cast<std::size_t>(k + 1));
    // With r_inner == 0 every inner edge collapses onto the origin: a single
    // vertex is shared and the degenerate faces are dropped.
    const bool apex = r_inner <= 0.0;
    const std::uint32_t apex_id =
        apex ? builder.add_vertex({}, normal, uv_mode == UvMode::Octahedral ? Vec2{0.5, 0.5}
                                                                           : Vec2{0.5, 0.0})
             : 0;

    for (int s = 0; s <= k; ++s) {
        const auto idx = static_cast<std::size_t>(s);
        const Vec3 dir = edge_dir(u, v, k, s);
        const double t = static_cast<double>(s) * inv_k;
        const Vec2 uv_in = uv_mode == UvMode::Octahedral ? octahedral_uv(dir) : Vec2{t, 0.0};
        const Vec2 uv_out = uv_mode == UvMode::Octahedral ? octahedral_uv(dir) : Vec2{t, 1.0};
        inner[idx] = apex ? apex_id : builder.add_vertex(dir * r_inner, normal, uv_in);
        outer[idx] = builder.add_vertex(dir * r_outer, normal, uv_out);
    }
    for (std::size_t s = 0; s < static_cast<std::size_t>(k); ++s) {
        builder.add_triangle(inner[s], inner[s + 1], outer[s + 1], normal);
        builder.add_triangle(inner[s], outer[s + 1], outer[s], normal);
    }
}

int checked_tessellation(const MeshOptions& options) {
    if (options.tessellation < 1 || options.tessellation > 1024) {
        throw std::invalid_argument("MeshOptions: tessellation out of range [1, 1024]");
    }
    return options.tessellation;
}

}  // namespace

MeshData build_surface_mesh(const SphericalTri& tri, double radius, const MeshOptions& options) {
    const int k = checked_tessellation(options);
    MeshData mesh;
    Builder builder(mesh);
    emit_cap(builder, tri, radius, k, options.uv_mode, /*facing_out=*/true);
    return mesh;
}

MeshData build_surface_mesh(std::span<const SurfaceCell> cells, double radius,
                            const MeshOptions& options) {
    const int k = checked_tessellation(options);
    MeshData mesh;
    const std::size_t verts_per_cell = static_cast<std::size_t>((k + 1) * (k + 2) / 2);
    mesh.positions.reserve(cells.size() * verts_per_cell);
    mesh.normals.reserve(cells.size() * verts_per_cell);
    mesh.uvs.reserve(cells.size() * verts_per_cell);
    mesh.indices.reserve(cells.size() * static_cast<std::size_t>(3 * k * k));
    Builder builder(mesh);
    for (const SurfaceCell& cell : cells) {
        emit_cap(builder, cell.tri, radius, k, options.uv_mode, true);
    }
    return mesh;
}

MeshData build_cell_mesh(const SphorexCell& cell, const MeshOptions& options) {
    const int k = checked_tessellation(options);
    MeshData mesh;
    Builder builder(mesh);
    const SphericalTri& t = cell.tri;
    if (options.include_outer_cap && cell.r_outer > 0.0) {
        emit_cap(builder, t, cell.r_outer, k, options.uv_mode, /*facing_out=*/true);
    }
    if (options.include_inner_cap && cell.r_inner > 0.0) {
        emit_cap(builder, t, cell.r_inner, k, options.uv_mode, /*facing_out=*/false);
    }
    if (options.include_side_walls && cell.r_outer > cell.r_inner) {
        emit_wall(builder, t.a, t.b, cell.r_inner, cell.r_outer, k, options.uv_mode);
        emit_wall(builder, t.b, t.c, cell.r_inner, cell.r_outer, k, options.uv_mode);
        emit_wall(builder, t.c, t.a, cell.r_inner, cell.r_outer, k, options.uv_mode);
    }
    return mesh;
}

MeshData build_cells_mesh(std::span<const SphorexCell> cells, const MeshOptions& options) {
    MeshData mesh;
    for (const SphorexCell& cell : cells) {
        mesh.append(build_cell_mesh(cell, options));
    }
    return mesh;
}

double mesh_signed_volume(const MeshData& mesh) {
    double six_v = 0.0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        six_v += triple(mesh.positions[mesh.indices[t]], mesh.positions[mesh.indices[t + 1]],
                        mesh.positions[mesh.indices[t + 2]]);
    }
    return six_v / 6.0;
}

double mesh_area(const MeshData& mesh) {
    double twice = 0.0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const Vec3& p0 = mesh.positions[mesh.indices[t]];
        const Vec3& p1 = mesh.positions[mesh.indices[t + 1]];
        const Vec3& p2 = mesh.positions[mesh.indices[t + 2]];
        twice += cross(p1 - p0, p2 - p0).length();
    }
    return 0.5 * twice;
}

void write_obj(const MeshData& mesh, std::ostream& out) {
    out << "# Sphorex mesh: " << mesh.vertex_count() << " vertices, " << mesh.triangle_count()
        << " triangles\n";
    for (const Vec3& p : mesh.positions) out << "v " << p.x << ' ' << p.y << ' ' << p.z << '\n';
    for (const Vec2& t : mesh.uvs) out << "vt " << t.u << ' ' << t.v << '\n';
    for (const Vec3& n : mesh.normals) out << "vn " << n.x << ' ' << n.y << ' ' << n.z << '\n';
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        out << 'f';
        for (std::size_t c = 0; c < 3; ++c) {
            const std::uint32_t i = mesh.indices[t + c] + 1;  // OBJ indices are 1-based
            out << ' ' << i << '/' << i << '/' << i;
        }
        out << '\n';
    }
}

}  // namespace sphorex
