// Sphorex Viewer — a mesh on the GPU, as the DeepRenderer, its shadows and its
// sky draw it: of a chunk of the ground, in the MeshArena, or of the clouds,
// in buffers of its own.
#pragma once

#include "render/gpu_object.hpp"
#include "render/mesh_arena.hpp"
#include "scene/cell_tones.hpp"

#include <sphorex/sphorex.hpp>

#include <array>
#include <cstdint>

namespace sphorex::viewer {

struct GpuMesh {
    unsigned int array = 0;  ///< the arena's, or OwnMesh's
    /// Its place in the arena, if there, else at the start of its own.
    MeshArena::Place place;
    [[nodiscard]] int base_vertex() const noexcept { return static_cast<int>(place.vertex); }
    int opaque = 0;       ///< indices of opaque faces, from the first
    int translucent = 0;  ///< then of water
    /// Of the opaque faces and of the translucent ones, the caps over
    /// the cells and under them (ChunkMesh's order).
    ChunkMesh::Caps opaque_caps, translucent_caps;
    Vec3 origin;
    double reach = 0.0;  ///< the farthest of its vertices from its origin (m)
    /// The least and the greatest distance of its vertices from the
    /// planet's centre (m).
    double lowest = 0.0, highest = 0.0;
    double ground_over = 0.0;  ///< ChunkMesh::ground_over_m
    CellGrid grid;             ///< its chunk's
    std::uint64_t serial = 0;  ///< one more for each mesh sent, so that none has another's
    /// ChunkMesh's, after what facing() reads first, next to it.
    std::array<ChunkMesh::WallGroup, ChunkMesh::kWallGroups> opaque_walls{};
};
/// What a mesh is drawn by (its counts, its groups of faces, where it is and
/// how far it reaches), before it is sent: with no buffers nor place yet.
[[nodiscard]] GpuMesh unsent_mesh(const ChunkMesh& mesh);
/// A mesh in buffers of its own (none without faces), which go with it.
struct OwnMesh {
    GpuMesh mesh;
    GpuVertexArray array;
    GpuBuffer vertices, indices;
};
/// Sends a mesh to the GPU in buffers of its own.
[[nodiscard]] OwnMesh send_mesh(const ChunkMesh& mesh);
/// The attributes of a ChunkVertex, from the vertex buffer bound to the
/// vertex array bound.
void set_vertex_attributes();

}  // namespace sphorex::viewer
