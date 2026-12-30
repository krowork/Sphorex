// Sphorex Viewer — the fire and the dust of the explosions (blast_looks.hpp)
// among what the DeepRenderer has drawn: hidden by what is nearer
// (shaders/deep_puffs.frag).
#pragma once

#include "render/gpu_object.hpp"
#include "render/shader_program.hpp"
#include "scene/blast_looks.hpp"
#include "scene/deep_camera.hpp"

#include <cstddef>
#include <span>

namespace sphorex::viewer {

class DeepPuffs {
public:
    DeepPuffs();

    /// What they are drawn into, and what is there.
    struct Scene {
        unsigned int frame = 0;  ///< a framebuffer of its colours alone
        unsigned int depth = 0;  ///< the depths of what is opaque
        int width = 0, height = 0;
    };
    /// Blends them over it in their order, the farthest first. `day` (0 … 1)
    /// lights those that do not shine.
    void draw(const Scene& scene, const Matrix& view_projection, const DeepCamera& camera,
              std::span<const BlastLooks::Puff> puffs, double day);

private:
    Program program_;
    struct Uniforms {
        int view_proj = -1, opaque_depth = -1, log_far = -1;
    } uniforms_;
    // Two triangles each, written each frame.
    GpuVertexArray array_;
    GpuBuffer buffer_;
    std::size_t capacity_ = 0;  ///< vertices
};

}  // namespace sphorex::viewer
