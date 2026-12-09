// Sphorex — engine-neutral mesh generation.
//
// MeshData is an indexed triangle list with per-vertex attributes, ready to be
// converted to Unreal's FDynamicMesh3 / ProceduralMeshComponent, to GPU
// buffers, or to OBJ for inspection.
//
// Conventions:
//  * Triangles wind counter-clockwise as seen from the side the normal points
//    to (front face = outside of the cell).
//  * Hard edges (between cap and wall) duplicate vertices so that each face
//    has its own normal.
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <vector>

namespace sphorex {

struct MeshData {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<std::uint32_t> indices;  ///< 3 per triangle

    [[nodiscard]] std::size_t vertex_count() const noexcept { return positions.size(); }
    [[nodiscard]] std::size_t triangle_count() const noexcept { return indices.size() / 3; }
    [[nodiscard]] bool empty() const noexcept { return indices.empty(); }

    /// Appends another mesh, offsetting its indices.
    void append(const MeshData& other);
    void clear();
    /// Checks consistency: attributes of equal size, index count a multiple
    /// of 3 and every index in range.
    [[nodiscard]] bool is_valid() const;
};

enum class UvMode : std::uint8_t {
    /// Cell-local UV: (u, v) = barycentric weights of (b, c) on the caps;
    /// (t along the edge, radial fraction) on the walls.
    CellLocal,
    /// Global octahedral map of the direction (no singularities at the poles).
    /// Since no cell crosses an octant, there are no seams inside a cell.
    Octahedral,
};

struct MeshOptions {
    /// Segments per edge when tessellating curved surfaces (≥ 1).
    /// Each cap produces tessellation² triangles.
    int tessellation = 4;
    UvMode uv_mode = UvMode::CellLocal;
    bool include_outer_cap = true;
    bool include_inner_cap = true;   ///< skipped automatically when r_inner == 0
    bool include_side_walls = true;
    /// Which walls, by the edge they stand on (the order of
    /// SphericalTri::edge()); only with include_side_walls.
    std::array<bool, 3> side_walls{true, true, true};
};

/// Surface of a spherical triangle on the sphere of radius `radius`
/// (outward normals).
[[nodiscard]] MeshData build_surface_mesh(const SphericalTri& tri, double radius,
                                          const MeshOptions& options = {});
/// Surface of several surface cells, concatenated.
[[nodiscard]] MeshData build_surface_mesh(std::span<const SurfaceCell> cells, double radius,
                                          const MeshOptions& options = {});

/// Closed spherical prism of a volumetric cell: outer cap, inner cap (if
/// r_inner > 0) and 3 flat walls (each wall lies in the plane of a great
/// circle, which passes through the origin).
[[nodiscard]] MeshData build_cell_mesh(const SphorexCell& cell, const MeshOptions& options = {});
/// Several volumetric cells, concatenated.
[[nodiscard]] MeshData build_cells_mesh(std::span<const SphorexCell> cells,
                                        const MeshOptions& options = {});

/// Signed volume of a closed mesh (divergence theorem). Positive when the
/// faces are oriented outwards.
[[nodiscard]] double mesh_signed_volume(const MeshData& mesh);
/// Total area of the mesh.
[[nodiscard]] double mesh_area(const MeshData& mesh);

/// Writes the mesh in Wavefront OBJ format (positions, uvs, normals).
void write_obj(const MeshData& mesh, std::ostream& out);

}  // namespace sphorex
