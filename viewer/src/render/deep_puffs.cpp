// The fire and the dust of the explosions: see deep_puffs.hpp.
#include "render/deep_puffs.hpp"

#include "render/deep_renderer_shared.hpp"
#include "shaders.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace sphorex::viewer {

namespace {

/// A corner of a puff's square (deep_puffs.vert).
struct PuffVertex {
    std::array<float, 3> place;  ///< from the eye (m)
    std::array<float, 2> corner;
    float radius;
    std::array<float, 4> color;
};
static_assert(sizeof(PuffVertex) == 10 * sizeof(float));

/// How much of the day's light the dust has at night.
constexpr double kNight = 0.12;

}  // namespace

DeepPuffs::DeepPuffs() {
    program_.load(shaders::deep_puffs_vert, shaders::deep_puffs_frag);
    uniforms_ = {.view_proj = program_.location("viewProj"), .opaque_depth = program_.location("opaqueDepth"),
                 .log_far = program_.location("logFar")};
}

void DeepPuffs::draw(const Scene& scene, const Matrix& view_projection, const DeepCamera& camera,
                     std::span<const BlastLooks::Puff> puffs, double day) {
    if (puffs.empty() || scene.frame == 0) return;
    constexpr std::array<std::array<float, 2>, 6> kCorners{{{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}}};
    const DeepCamera::Frame f = camera.frame();
    std::vector<PuffVertex> vertices;
    vertices.reserve(kCorners.size() * puffs.size());
    for (const BlastLooks::Puff& puff : puffs) {
        const Vec3 middle = puff.place - camera.eye;
        const double lit = puff.shines ? 1.0 : kNight + (1.0 - kNight) * std::clamp(day, 0.0, 1.0);
        const auto part = [&](std::size_t k) { return static_cast<float>(std::clamp(lit * puff.color[k], 0.0, 1.0)); };
        const std::array<float, 4> color{part(0), part(1), part(2), static_cast<float>(std::clamp(puff.strength, 0.0, 1.0))};
        for (const std::array<float, 2>& corner : kCorners) {
            const Vec3 at = middle + f.right * (corner[0] * puff.radius) + f.up * (corner[1] * puff.radius);
            vertices.push_back({{static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)},
                                corner, static_cast<float>(puff.radius), color});
        }
    }
    constexpr int stride = sizeof(PuffVertex);
    if (vertices.size() > capacity_) {
        capacity_ = vertices.size();
        array_ = GpuVertexArray(rlLoadVertexArray());
        rlEnableVertexArray(array_);
        buffer_ = GpuBuffer(rlLoadVertexBuffer(nullptr, static_cast<int>(capacity_) * stride, true));
        constexpr std::array<std::array<int, 2>, 4> kParts{{{3, 0}, {2, 12}, {1, 20}, {4, 24}}};  // how many, and where
        for (unsigned int i = 0; i < kParts.size(); ++i) {
            rlSetVertexAttribute(i, kParts[i][0], RL_FLOAT, false, stride, kParts[i][1]);
            rlEnableVertexAttribute(i);
        }
    }
    // In the framebuffer without the depths, which they read. (raylib leaves no
    // program nor vertices in use as it changes how colours blend.)
    rlEnableFramebuffer(scene.frame);
    rlViewport(0, 0, scene.width, scene.height);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY);
    rlActiveTextureSlot(1);
    rlEnableTexture(scene.depth);
    program_.set(uniforms_.view_proj, view_projection);
    program_.set(uniforms_.log_far, std::log2(1.0 + deep_render::kFar));
    program_.set(uniforms_.opaque_depth, 1);
    rlEnableVertexArray(array_);
    rlUpdateVertexBuffer(buffer_, vertices.data(), static_cast<int>(vertices.size()) * stride, 0);
    rlDrawVertexArray(0, static_cast<int>(vertices.size()));
    rlDisableVertexArray();
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}

}  // namespace sphorex::viewer
