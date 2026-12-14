// The renderer's shadows: of the relief and of the clouds, cast by the star.
#include "renderer.hpp"

#include "gl_calls.hpp"
#include "renderer_internal.hpp"
#include "shaders.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace sphorex::viewer::rendering {

void ShadowPass::Map::load() {
    if (tried) return;
    tried = true;
    depths = rlLoadTextureDepth(kShadowBoxes * kTexels, kTexels, false);
    const unsigned int cloud_depths = rlLoadTextureDepth(kShadowBoxes * kCloudTexels, kCloudTexels, false);
    clouds = rlLoadTexture(nullptr, kShadowBoxes * kCloudTexels, kCloudTexels, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    if (depths != 0) compare_depths(depths);
    rlTextureParameters(clouds, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(clouds, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);

    framebuffer = rlLoadFramebuffer();
    rlEnableFramebuffer(framebuffer);
    draw_only_depths();
    rlFramebufferAttach(framebuffer, depths, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    usable = depths != 0 && rlFramebufferComplete(framebuffer);

    cloud_framebuffer = rlLoadFramebuffer();
    rlFramebufferAttach(cloud_framebuffer, clouds, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(cloud_framebuffer, cloud_depths, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    usable = usable && clouds != 0 && cloud_depths != 0 && rlFramebufferComplete(cloud_framebuffer);
    rlDisableFramebuffer();
}

void ShadowPass::Map::release() {
    // With their depths.
    if (framebuffer != 0) rlUnloadFramebuffer(framebuffer);
    if (cloud_framebuffer != 0) rlUnloadFramebuffer(cloud_framebuffer);
    rlUnloadTexture(clouds);
}

ShadowPass::ShadowPass() { program_.load(shaders::edges_vert, shaders::shadow_frag); }

ShadowPass::~ShadowPass() {
    map_.release();
    program_.unload();
}

void ShadowPass::cast(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds, double fade,
                      const FacePass& faces, const CloudPass& cloud_pass) {
    map_.load();
    if (!map_.usable || faces.empty()) return;
    const std::array<ShadowBox, kShadowBoxes> wanted =
        shadow_boxes(eye, eye_height, star_direction, faces.opaque_radius(), faces.highest(), kTexels);
    clouds = clouds && cloud_pass.cast_any();
    fade = cloud_pass.drawn_fade(fade);
    const ShadowRefresh::Sources sources{faces.revision(), clouds ? cloud_pass.revision() : 0, clouds ? fade : 0.0};
    const ShadowRefresh::Due due = refresh_.due(wanted, sources);
    if (std::none_of(due.clouds.begin(), due.clouds.end(), [](bool d) { return d; })) return;  // as they were

    rlDrawRenderBatchActive();
    rlEnableDepthTest();
    rlEnableScissorTest();  // the clears leave the other boxes as they are
    for (int i = 0; i < kShadowBoxes; ++i) {
        const auto n = static_cast<std::size_t>(i);
        if (!due.clouds[n]) continue;
        if (due.depths[n]) {
            boxes_[n] = wanted[n];
            rlEnableFramebuffer(map_.framebuffer);
            rlViewport(i * kTexels, 0, kTexels, kTexels);
            rlScissor(i * kTexels, 0, kTexels, kTexels);
            rlClearScreenBuffers();
            program_.use();
            rlSetUniformMatrix(program_.mvp(), to_matrix(boxes_[n].clip));
            faces.draw_shadow_casters(boxes_[n]);
            rlDisableShader();
        }
        // The clouds of the box as it was drawn, against the depths drawn for it.
        rlEnableFramebuffer(map_.cloud_framebuffer);
        rlViewport(i * kCloudTexels, 0, kCloudTexels, kCloudTexels);
        rlScissor(i * kCloudTexels, 0, kCloudTexels, kCloudTexels);
        rlClearColor(255, 255, 255, 255);  // all goes through
        rlClearScreenBuffers();
        if (clouds) cast_clouds(i, fade, cloud_pass);
    }
    rlDisableScissorTest();
    rlDisableDepthTest();
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
}

void ShadowPass::cast_clouds(int i, double fade, const CloudPass& cloud_pass) const {
    // Against the depths of the faces: the clouds behind them cast nothing on them.
    constexpr int kDepthBit = 0x100;  // GL_DEPTH_BUFFER_BIT, which rlgl does not name
    rlBindFramebuffer(RL_READ_FRAMEBUFFER, map_.framebuffer);
    rlBlitFramebuffer(i * kTexels, 0, kTexels, kTexels, i * kCloudTexels, 0, kCloudTexels, kCloudTexels, kDepthBit);
    rlEnableFramebuffer(map_.cloud_framebuffer);
    rlDisableDepthMask();
    // Each takes its share of what those before it let through.
    rlSetBlendFactors(RL_ZERO, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    cloud_pass.draw_shadow_casters(boxes_[static_cast<std::size_t>(i)], fade);
    EndBlendMode();
    rlEnableDepthMask();
}

}  // namespace sphorex::viewer::rendering
