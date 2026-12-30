// Sphorex Viewer — the rain or the snow that falls around the eye, as lines
// over what the DeepRenderer has drawn.
#pragma once

#include "render/gpu_object.hpp"
#include "render/shader_program.hpp"
#include "scene/deep_weather.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace sphorex::viewer {

class DeepStreaks {
public:
    /// Where the uniforms they set are of the program they are drawn with,
    /// that of the chunks and the clouds (deep.frag's mode 3).
    struct Uniforms {
        int mode = -1, offset = -1;
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    /// Blends them over a framebuffer, behind what is nearer by its depths:
    /// falling_streaks(), of these contents. Leaves the program in use.
    void draw(unsigned int frame, const Program& program, const Uniforms& at, std::span<const FallingStreak> streaks,
              std::uint8_t contents);

private:
    // Two vertices each, written each frame.
    GpuVertexArray array_;
    GpuBuffer buffer_;
    std::size_t capacity_ = 0;  ///< vertices
};

}  // namespace sphorex::viewer
