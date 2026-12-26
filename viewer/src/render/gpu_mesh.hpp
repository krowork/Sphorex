// Sphorex Viewer — a mesh on the GPU, as the DeepRenderer, its shadows and its
// sky draw it: of a chunk of the ground, in the MeshArena, or of the clouds,
// in buffers of its own.
#pragma once

#include "render/mesh_arena.hpp"

#include <sphorex/sphorex.hpp>

#include <array>
#include <cstdint>

namespace sphorex::viewer {

struct GpuMesh {
    unsigned int array = 0;
    unsigned int vertices = 0;  ///< its own buffers (none in the arena)
    unsigned int indices = 0;
    /// Its place in arena_, if there (in_arena), else at the start of its own.
    MeshArena::Place place;
    bool in_arena = false;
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
    std::uint64_t serial = 0;  ///< one more for each mesh sent, so that none has another's
    /// ChunkMesh's, after what facing() reads first, next to it.
    std::array<ChunkMesh::WallGroup, ChunkMesh::kWallGroups> opaque_walls{};
};
/// What a mesh is drawn by (its counts, its groups of faces, where it is and
/// how far it reaches), before it is sent: with no buffers nor place yet.
[[nodiscard]] GpuMesh unsent_mesh(const ChunkMesh& mesh);
/// Sends a mesh to the GPU in buffers of its own.
[[nodiscard]] GpuMesh send_mesh(const ChunkMesh& mesh);
/// Drops the buffers of its own, if any.
void drop_mesh(const GpuMesh& mesh);
/// The attributes of a ChunkVertex, from the vertex buffer bound to the
/// vertex array bound.
void set_vertex_attributes();

}  // namespace sphorex::viewer
