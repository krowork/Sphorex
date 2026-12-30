// The rain and the snow: see deep_streaks.hpp.
#include "render/deep_streaks.hpp"

#include "render/gl_calls.hpp"
#include "render/gpu_mesh.hpp"

#include <rlgl.h>

#include <vector>

namespace sphorex::viewer {

DeepStreaks::Uniforms DeepStreaks::Uniforms::of(const Program& program) {
    return {.mode = program.location("mode"), .offset = program.location("offset")};
}

void DeepStreaks::draw(unsigned int frame, const Program& program, const Uniforms& at,
                       std::span<const FallingStreak> streaks, std::uint8_t contents) {
    if (streaks.empty()) return;
    const std::size_t count = 2 * streaks.size();
    const Vec3 up{0.0, 0.0, 1.0};  // not read: what falls is lit by the sky alone
    std::vector<ChunkVertex> vertices;
    vertices.reserve(count);
    const std::uint32_t packed = ChunkVertex::pack(up, contents);
    const auto vertex = [&](const Vec3& p) {
        vertices.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}, packed});
    };
    for (const FallingStreak& streak : streaks) {
        vertex(streak.head);
        vertex(streak.tail);
    }
    constexpr int stride = sizeof(ChunkVertex);
    if (count > capacity_) {
        capacity_ = count;
        array_ = GpuVertexArray(rlLoadVertexArray());
        rlEnableVertexArray(array_);
        buffer_ = GpuBuffer(rlLoadVertexBuffer(nullptr, static_cast<int>(count) * stride, true));
        set_vertex_attributes();
    } else {
        rlEnableVertexArray(array_);
    }
    rlUpdateVertexBuffer(buffer_, vertices.data(), static_cast<int>(count) * stride, 0);
    // Over the scene's depths, without writing them.
    rlEnableFramebuffer(frame);
    rlEnableDepthTest();
    rlDisableDepthMask();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    program.set(at.mode, 3);
    program.set(at.offset, Vec3{});
    draw_line_array(0, static_cast<int>(count));
    rlDisableVertexArray();
    rlEnableDepthMask();
}

}  // namespace sphorex::viewer
