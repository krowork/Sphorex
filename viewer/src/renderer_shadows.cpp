// The renderer's shadows: of the relief and of the clouds, cast by the star.
#include "renderer.hpp"

#include "gl_calls.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace sphorex::viewer {

using namespace rendering;

void SceneRenderer::ShadowMap::load() {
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

void SceneRenderer::ShadowMap::release() {
    // With their depths.
    if (framebuffer != 0) rlUnloadFramebuffer(framebuffer);
    if (cloud_framebuffer != 0) rlUnloadFramebuffer(cloud_framebuffer);
    rlUnloadTexture(clouds);
}

void SceneRenderer::cast_shadows(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds,
                                 double fade) {
    shadow_map_.load();
    if (!shadow_map_.usable || faces_.array == 0) return;
    constexpr int kTexels = ShadowMap::kTexels, kCloudTexels = ShadowMap::kCloudTexels;
    const std::array<ShadowBox, kShadowBoxes> wanted =
        shadow_boxes(eye, eye_height, star_direction, opaque_radius_, highest_, kTexels);
    clouds = clouds && corner_texture_ != 0 && (!clouds_.blocks.empty() || !high_.blocks.empty());
    fade = drawn_fade(fade);
    const ShadowRefresh::Sources sources{faces_revision_, clouds ? clouds_revision_ : 0, clouds ? fade : 0.0};
    const ShadowRefresh::Due due = shadow_refresh_.due(wanted, sources);
    if (std::none_of(due.clouds.begin(), due.clouds.end(), [](bool d) { return d; })) return;  // as they were

    rlDrawRenderBatchActive();
    rlEnableDepthTest();
    rlEnableScissorTest();  // the clears leave the other boxes as they are
    for (int i = 0; i < kShadowBoxes; ++i) {
        const auto n = static_cast<std::size_t>(i);
        if (!due.clouds[n]) continue;
        if (due.depths[n]) {
            shadow_boxes_[n] = wanted[n];
            const ShadowBox& box = shadow_boxes_[n];
            rlEnableFramebuffer(shadow_map_.framebuffer);
            rlViewport(i * kTexels, 0, kTexels, kTexels);
            rlScissor(i * kTexels, 0, kTexels, kTexels);
            rlClearScreenBuffers();
            rlEnableShader(shadow_shader_.id);
            rlEnableVertexArray(faces_.array);
            rlSetUniformMatrix(shadow_shader_.locs[SHADER_LOC_MATRIX_MVP], to_matrix(box.clip));
            // Only the opaque faces: the water lets the star through to the ground under it.
            const auto opaque = std::span(face_blocks_).first(opaque_face_blocks_);
            draw_in_sight(opaque, blocks_casting(opaque, box), [](const Block& b) { return b.vertices; },
                          [](int first, int count) { rlDrawVertexArray(first, count); });
            rlDisableVertexArray();
            rlDisableShader();
        }
        // The clouds of the box as it was drawn, against the depths drawn for it.
        rlEnableFramebuffer(shadow_map_.cloud_framebuffer);
        rlViewport(i * kCloudTexels, 0, kCloudTexels, kCloudTexels);
        rlScissor(i * kCloudTexels, 0, kCloudTexels, kCloudTexels);
        rlClearColor(255, 255, 255, 255);  // all goes through
        rlClearScreenBuffers();
        if (clouds) cast_cloud_shadows(i, fade);
    }
    rlDisableScissorTest();
    rlDisableDepthTest();
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
}

void SceneRenderer::cast_cloud_shadows(int i, double fade) const {
    // Against the depths of the faces: the clouds behind them cast nothing on them.
    constexpr int kTexels = ShadowMap::kTexels, kCloudTexels = ShadowMap::kCloudTexels;
    constexpr int kDepthBit = 0x100;  // GL_DEPTH_BUFFER_BIT, which rlgl does not name
    rlBindFramebuffer(RL_READ_FRAMEBUFFER, shadow_map_.framebuffer);
    rlBlitFramebuffer(i * kTexels, 0, kTexels, kTexels, i * kCloudTexels, 0, kCloudTexels, kCloudTexels, kDepthBit);
    rlEnableFramebuffer(shadow_map_.cloud_framebuffer);
    rlDisableDepthMask();
    // Each takes its share of what those before it let through.
    rlSetBlendFactors(RL_ZERO, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    const ShadowBox& box = shadow_boxes_[static_cast<std::size_t>(i)];
    begin_cloud_faces(to_matrix(box.clip), fade, 0.0);
    // Each column casts one shadow, from its tops alone, all at one height:
    // what all its clouds let through, without the overlaps and the gaps of
    // those at other heights or of their walls, seen askew from the star.
    rlSetUniform(cap_radius_loc_, &cloud_shadow_radius_, RL_SHADER_UNIFORM_FLOAT, 1);
    // Wherever it is day the star is over the clouds.
    const Vec3 far_away = box.star * (2.0 * static_cast<double>(radii_.back()));
    for (const CloudBuffers* layer : {&high_, &clouds_}) {
        draw_cloud_faces(*layer, blocks_casting(layer->blocks, box), far_away, false, false);
    }
    end_cloud_faces();
    EndBlendMode();
    rlEnableDepthMask();
}

void SceneRenderer::set_shadows(double strength) const {
    const float shadows = shadow_map_.usable ? static_cast<float>(strength) : 0.0f;
    rlSetUniform(shadows_loc_, &shadows, RL_SHADER_UNIFORM_FLOAT, 1);
    if (shadows <= 0.0f) return;
    std::array<Matrix, kShadowBoxes> clips;
    std::array<float, kShadowBoxes> texels{};
    for (std::size_t i = 0; i < clips.size(); ++i) {
        clips[i] = to_matrix(shadow_boxes_[i].clip);
        texels[i] = static_cast<float>(shadow_boxes_[i].texel);
    }
    rlSetUniformMatrices(shadow_clips_loc_, clips.data(), kShadowBoxes);
    rlSetUniform(shadow_texels_loc_, texels.data(), RL_SHADER_UNIFORM_FLOAT, kShadowBoxes);
    rlActiveTextureSlot(kShadowSlot);
    rlEnableTexture(shadow_map_.depths);
    rlActiveTextureSlot(kCloudShadowSlot);
    rlEnableTexture(shadow_map_.clouds);
}

}  // namespace sphorex::viewer
