// Tests of the meshes built from the cells.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <cmath>
#include <cstddef>
#include <sstream>

using namespace sphorex;

TEST_CASE(surface_mesh_structure) {
    MeshOptions options;
    options.tessellation = 5;
    const SphericalTri tri = base_triangle(2);
    const MeshData mesh = build_surface_mesh(tri, 3.0, options);
    CHECK(mesh.is_valid());
    CHECK(mesh.vertex_count() == 21u);    // (k+1)(k+2)/2
    CHECK(mesh.triangle_count() == 25u);  // k²
    for (std::size_t i = 0; i < mesh.vertex_count(); ++i) {
        CHECK_NEAR(mesh.positions[i].length(), 3.0, 1e-13);
        CHECK_NEAR(mesh.normals[i].length(), 1.0, 1e-14);
        CHECK(dot(mesh.normals[i], mesh.positions[i]) > 0.0);
        CHECK(mesh.uvs[i].u >= 0.0 && mesh.uvs[i].v >= 0.0 && mesh.uvs[i].u + mesh.uvs[i].v <= 1.0 + 1e-15);
    }
    // Counter-clockwise winding as seen from outside.
    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        const Vec3& p0 = mesh.positions[mesh.indices[t]];
        const Vec3& p1 = mesh.positions[mesh.indices[t + 1]];
        const Vec3& p2 = mesh.positions[mesh.indices[t + 2]];
        CHECK(dot(cross(p1 - p0, p2 - p0), p0) > 0.0);
    }
}

TEST_CASE(full_sphere_surface_mesh_area) {
    MeshOptions options;
    options.tessellation = 4;
    options.uv_mode = UvMode::Octahedral;
    const auto cells = surface_cells(3);
    const MeshData mesh = build_surface_mesh(cells, 1.0, options);
    CHECK(mesh.is_valid());
    CHECK(mesh.triangle_count() == cells.size() * 16u);
    for (const Vec2& uv : mesh.uvs) CHECK(uv.u >= 0.0 && uv.u <= 1.0 && uv.v >= 0.0 && uv.v <= 1.0);
    // The inscribed polyhedral mesh has slightly less area than 4π.
    const double area = mesh_area(mesh);
    CHECK(area < 4.0 * kPi && area > 0.998 * 4.0 * kPi);
}

TEST_CASE(cell_mesh_is_closed_and_outward) {
    MeshOptions options;
    options.tessellation = 16;
    for (const double r_inner : {0.0, 0.5}) {
        const SphorexCell cell{CellId::make(5, 3, 2, 0b10, 0), surface_triangle(CellId::make(5, 3, 2, 0b10)),
                               r_inner, 1.2};
        const MeshData mesh = build_cell_mesh(cell, options);
        CHECK(mesh.is_valid());
        // Divergence volume ≈ exact volume (flat facets slightly
        // underestimate it); positive ⇒ faces oriented outwards.
        const double v = mesh_signed_volume(mesh);
        CHECK(v > 0.0);
        CHECK(std::abs(v - cell.volume()) / cell.volume() < 2e-3);
        for (const Vec3& n : mesh.normals) CHECK_NEAR(n.length(), 1.0, 1e-14);
    }
    // A whole shell of closed cells adds up to the shell's volume.
    const SphorexGrid grid({1.0, 0.5, 2, RadialMode::ConstantVolume, 1});
    const auto cells = grid.cells();
    options.tessellation = 8;
    const MeshData all = build_cells_mesh(cells, options);
    CHECK(all.is_valid());
    CHECK_NEAR(mesh_signed_volume(all) / (4.0 / 3.0 * kPi * (1.0 - 0.125)), 1.0, 5e-3);

    std::ostringstream obj;
    write_obj(build_cell_mesh(cells.front(), {}), obj);
    CHECK(obj.str().find("\nf ") != std::string::npos);
}
