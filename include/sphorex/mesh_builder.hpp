// Sphorex — generación de mallas neutras (sin tipos de ningún motor).
//
// MeshData es un "triangle soup" indexado con atributos por vértice, listo
// para convertirse a FDynamicMesh3 / ProceduralMeshComponent de Unreal, a
// buffers de GPU o a OBJ para inspección.
//
// Convenciones:
//  * Triángulos en sentido antihorario vistos desde el lado hacia el que apunta
//    la normal (cara frontal = exterior de la celda).
//  * Las aristas duras (entre tapa y pared) duplican vértices para que cada
//    cara tenga su propia normal.
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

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
    std::vector<std::uint32_t> indices;  ///< 3 por triángulo

    [[nodiscard]] std::size_t vertex_count() const noexcept { return positions.size(); }
    [[nodiscard]] std::size_t triangle_count() const noexcept { return indices.size() / 3; }
    [[nodiscard]] bool empty() const noexcept { return indices.empty(); }

    /// Añade otra malla desplazando sus índices.
    void append(const MeshData& other);
    void clear();
    /// Comprueba coherencia: atributos del mismo tamaño, índices múltiplo de 3
    /// y dentro de rango.
    [[nodiscard]] bool is_valid() const;
};

enum class UvMode : std::uint8_t {
    /// UV local de la celda: (u, v) = pesos baricéntricos de (b, c) en las
    /// tapas; (t a lo largo de la arista, fracción radial) en las paredes.
    CellLocal,
    /// Mapa octaédrico global de la dirección (sin singularidades en los
    /// polos). Como ninguna celda cruza un octante, no hay costuras dentro de
    /// una celda.
    Octahedral,
};

struct MeshOptions {
    /// Segmentos por arista al teselar las superficies curvas (≥ 1).
    /// Cada tapa genera tessellation² triángulos.
    int tessellation = 4;
    UvMode uv_mode = UvMode::CellLocal;
    bool include_outer_cap = true;
    bool include_inner_cap = true;   ///< se omite automáticamente si r_inner == 0
    bool include_side_walls = true;
};

/// Superficie de un triángulo esférico sobre la esfera de radio `radius`
/// (normales hacia fuera).
[[nodiscard]] MeshData build_surface_mesh(const SphericalTri& tri, double radius,
                                          const MeshOptions& options = {});
/// Superficie de varias celdas superficiales concatenadas.
[[nodiscard]] MeshData build_surface_mesh(std::span<const SurfaceCell> cells, double radius,
                                          const MeshOptions& options = {});

/// Prisma esférico cerrado de una celda volumétrica: tapa exterior, tapa
/// interior (si r_inner > 0) y 3 paredes planas (cada pared está contenida en
/// el plano de un círculo máximo, que pasa por el origen).
[[nodiscard]] MeshData build_cell_mesh(const SphorexCell& cell, const MeshOptions& options = {});
/// Varias celdas volumétricas concatenadas.
[[nodiscard]] MeshData build_cells_mesh(std::span<const SphorexCell> cells,
                                        const MeshOptions& options = {});

/// Volumen con signo de una malla cerrada (teorema de la divergencia). Es
/// positivo si las caras están orientadas hacia fuera.
[[nodiscard]] double mesh_signed_volume(const MeshData& mesh);
/// Área total de la malla.
[[nodiscard]] double mesh_area(const MeshData& mesh);

/// Escribe la malla en formato Wavefront OBJ (posiciones, uvs, normales).
void write_obj(const MeshData& mesh, std::ostream& out);

}  // namespace sphorex
