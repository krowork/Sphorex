// A mesh on the GPU: see gpu_mesh.hpp.
#include "render/gpu_mesh.hpp"

#include <rlgl.h>

#include <cstddef>

namespace sphorex::viewer {

void set_vertex_attributes() {
    constexpr int kByte = 0x1400;  // GL_BYTE, which rlgl does not name
    constexpr int stride = sizeof(ChunkVertex);
    rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, 0);
    rlSetVertexAttribute(1, 3, kByte, true, stride, 12);
    rlSetVertexAttribute(2, 1, RL_UNSIGNED_BYTE, false, stride, 15);
    for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
}

GpuMesh unsent_mesh(const ChunkMesh& mesh) {
    GpuMesh gpu;
    gpu.origin = mesh.origin;
    gpu.ground_over = mesh.ground_over_m;
    if (!mesh.empty()) gpu.grid = cell_grid(mesh.key, mesh.origin);
    gpu.opaque = static_cast<int>(mesh.opaque.size());
    gpu.translucent = static_cast<int>(mesh.translucent.size());
    gpu.opaque_caps = mesh.opaque_caps;
    gpu.opaque_walls = mesh.opaque_walls;
    gpu.translucent_caps = mesh.translucent_caps;
    if (!mesh.empty()) {
        // Measured where it was meshed (build_chunk_mesh()).
        gpu.reach = mesh.reach_m;
        gpu.lowest = mesh.lowest_m;
        gpu.highest = mesh.highest_m;
    }
    return gpu;
}

OwnMesh send_mesh(const ChunkMesh& mesh) {
    OwnMesh gpu{.mesh = unsent_mesh(mesh), .array = {}, .vertices = {}, .indices = {}};
    if (!mesh.empty()) {
        constexpr int stride = sizeof(ChunkVertex);
        gpu.array = GpuVertexArray(rlLoadVertexArray());
        gpu.mesh.array = gpu.array;
        rlEnableVertexArray(gpu.array);
        gpu.vertices = GpuBuffer(
            rlLoadVertexBuffer(mesh.vertices.data(), static_cast<int>(mesh.vertices.size()) * stride, false));
        set_vertex_attributes();
        // The opaque faces' indices, then the translucent ones', in one
        // buffer, sent as they are: not joined first.
        const std::size_t opaque_bytes = mesh.opaque.size() * sizeof(std::uint32_t);
        const std::size_t translucent_bytes = mesh.translucent.size() * sizeof(std::uint32_t);
        gpu.indices =
            GpuBuffer(rlLoadVertexBufferElement(nullptr, static_cast<int>(opaque_bytes + translucent_bytes), false));
        if (opaque_bytes > 0) {
            rlUpdateVertexBufferElements(gpu.indices, mesh.opaque.data(), static_cast<int>(opaque_bytes), 0);
        }
        if (translucent_bytes > 0) {
            rlUpdateVertexBufferElements(gpu.indices, mesh.translucent.data(), static_cast<int>(translucent_bytes),
                                         static_cast<int>(opaque_bytes));
        }
        rlDisableVertexArray();
    }
    return gpu;
}

}  // namespace sphorex::viewer
