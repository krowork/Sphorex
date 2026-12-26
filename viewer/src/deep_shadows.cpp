// The shadows of the deep planet's renderer: the map of the clouds'
// shadows as the sun sees them, and how the lit programs read it and the
// terrain's (deep_terrain_shadow.hpp; see deep_renderer.hpp and
// shaders/deep_shadows.glsl).
#include "deep_renderer.hpp"

#include "deep_renderer_shared.hpp"
#include "gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

using deep_render::kShadowSlot;
using deep_render::kSkyLook;
using deep_render::kSkyLooks;

/// The map of the clouds' shadows: texels a side, and how wide it is (m),
/// on the ground around the eye: texels of some 40 m, finer than the
/// clouds' blocks (their edges are softened in deep_shadows.glsl).
constexpr int kShadowSide = 2048;
constexpr double kShadowWidthM = 80'000.0;
/// No weather over this height (m).
constexpr double kShadowCeilingM = 20'000.0;
/// The faces farther than this from the eye (m) away from the sun take
/// none of its light on the map.
constexpr double kShadowBackM = 60'000.0;
/// With the sun under this height (a sine) the map is not drawn: its rays
/// would go too far through the air, and the sun gives little light.
constexpr double kShadowLowestSun = 0.03;
/// The map is drawn again when the sun has turned this much (rad) since,
/// or the eye has gone this far (m) from its centre, or the sky drawn has
/// changed, or the sky's fade into the next gone on this much (or ended):
/// else it stays where it was drawn.
constexpr double kShadowTurnRad = 0.002;
constexpr double kShadowMoveM = 10'000.0;
constexpr double kShadowFadeStep = 0.1;
}  // namespace

/// The program of the clouds' shadows, and their map.
void DeepRenderer::load_cloud_shadows() {
    shadow_program_.load(shaders::deep_vert, shaders::deep_cloud_shadow_frag);
    const auto shadow_at = [this](const char* name) { return shadow_program_.location(name); };
    shadow_uniforms_ = {.view_proj = shadow_at("viewProj"), .offset = shadow_at("offset"),
                        .eye_world = shadow_at("eyeWorld"), .sea_radius = shadow_at("seaRadius"),
                        .pass = shadow_at("pass"), .sky_look = shadow_at("skyLook"),
                        .center = shadow_at("mapCenter"), .sun_dir = shadow_at("sunDir"),
                        .ceiling = shadow_at("ceiling"), .back_reach = shadow_at("backReach"),
                        .depth_share = shadow_at("depthShare")};
    shadow_map_ = rlLoadTexture(nullptr, kShadowSide, kShadowSide, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    // Blended between texels, for the soft edges of the shadows
    // (deep_shadows.glsl); the heights are read each texel on its own.
    rlTextureParameters(shadow_map_, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(shadow_map_, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(shadow_map_, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
    rlTextureParameters(shadow_map_, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
    shadow_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(shadow_frame_, shadow_map_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(shadow_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's map of the clouds' shadows is not complete");
    }
    rlDisableFramebuffer();
}

void DeepRenderer::draw_cloud_shadow(const DeepCamera& camera) {
    if (shadow_frame_ == 0 || dot(air_.sun, air_.up) < kShadowLowestSun ||
        (sky_drawn_.empty() && sky_going_.empty())) {
        shadow_drawn_ = false;
        return;
    }
    const bool fading = !sky_going_.empty() || !sky_coming_.empty();
    const double fade = fading ? sky_fade() : 1.0;
    const bool fade_kept =
        fade >= 1.0 ? shadow_fade_ >= 1.0 : std::abs(fade - shadow_fade_) < kShadowFadeStep;
    const bool fresh = shadow_drawn_ && shadow_sky_ == sky_number_ && fade_kept &&
                       std::acos(std::clamp(dot(shadow_sun_, air_.sun), -1.0, 1.0)) < kShadowTurnRad &&
                       (camera.eye - shadow_origin_).length() < kShadowMoveM;
    if (fresh) return;
    // Its axes over the ground, along the sun's rays: a point is where its
    // ray meets the level of the eye, so that each texel is as wide on the
    // ground however high the sun (across the rays, a low sun would stretch
    // it into squares of hundreds of metres). Its centre on the eye's,
    // moved by less than a texel to fixed texels, so that the shadows do
    // not jump sideways when it is drawn again.
    const Vec3 any = std::abs(air_.up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 east = cross(any, air_.up).normalized();
    const Vec3 north = cross(air_.up, east);
    const double rise = dot(air_.sun, air_.up);
    const Vec3 u = east - air_.up * (dot(air_.sun, east) / rise);
    const Vec3 v = north - air_.up * (dot(air_.sun, north) / rise);
    const double texel = kShadowWidthM / kShadowSide;
    const auto snap = [&](double x) { return texel * std::floor(x / texel) - x; };
    const Vec3 center = east * snap(dot(camera.eye, u)) + north * snap(dot(camera.eye, v));
    shadow_origin_ = camera.eye + center;
    shadow_sun_ = air_.sun;
    shadow_sky_ = sky_number_;
    shadow_fade_ = fade;
    shadow_u_ = u / kShadowWidthM;
    shadow_v_ = v / kShadowWidthM;
    // From the eye to clip space: by u and v over half the width,
    // the depth the same for all (none is tested).
    const double half = 0.5 * kShadowWidthM;
    const std::array<std::array<double, 4>, 4> rows{{{u.x / half, u.y / half, u.z / half, -dot(center, u) / half},
                                                     {v.x / half, v.y / half, v.z / half, -dot(center, v) / half},
                                                     {0.0, 0.0, 0.0, 0.0},
                                                     {0.0, 0.0, 0.0, 1.0}}};
    std::array<float, 16> by_columns{};
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) by_columns[c * 4 + r] = static_cast<float>(rows[r][c]);
    }
    const ShadowUniforms& s = shadow_uniforms_;
    shadow_program_.set(s.view_proj, to_matrix(by_columns));
    shadow_program_.set(s.eye_world, camera.eye);
    shadow_program_.set(s.sea_radius, static_cast<float>(air_.sea_radius));
    shadow_program_.set(s.center, center);
    shadow_program_.set(s.sun_dir, air_.sun);
    shadow_program_.set(s.ceiling, kShadowCeilingM);
    shadow_program_.set(s.back_reach, kShadowBackM);
    SetShaderValueV(shadow_program_.shader, s.sky_look, kSkyLook.data(), SHADER_UNIFORM_VEC4, kSkyLooks);

    // All lets the sun through, and nothing stands in it, until the faces
    // say otherwise.
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(shadow_frame_);
    rlViewport(0, 0, kShadowSide, kShadowSide);
    rlClearColor(255, 0, 0, 255);
    rlClearScreenBuffers();
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    // First what they let through, multiplied (red); then the lowest and
    // highest of them, the most of each (green and blue).
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) {
            rlSetBlendFactors(RL_ZERO, RL_SRC_COLOR, RL_FUNC_ADD);
            rlColorMask(true, false, false, false);
        } else {
            rlSetBlendFactors(RL_ONE, RL_ONE, RL_MAX);
            rlColorMask(false, true, true, false);
        }
        rlSetBlendMode(RL_BLEND_CUSTOM);
        shadow_program_.use();  // raylib leaves none in use as it changes how colours blend
        shadow_program_.set(s.pass, pass);
        // While the sky fades in, those of the last that it has not too.
        const auto cast = [&](const std::shared_ptr<const ChunkMesh>& mesh, double share) {
            const GpuMesh& gpu = sky_meshes_.at(mesh.get()).gpu;
            if (gpu.array == 0 || gpu.translucent == 0) return;
            shadow_program_.set_in_use(s.depth_share, static_cast<float>(share));
            shadow_program_.set_in_use(s.offset, gpu.origin - camera.eye);
            rlEnableVertexArray(gpu.array);
            draw_triangles(static_cast<std::size_t>(gpu.opaque), gpu.translucent);
        };
        for (const auto& mesh : sky_drawn_) cast(mesh, sky_coming_.contains(mesh.get()) ? fade : 1.0);
        for (const auto& mesh : sky_going_) cast(mesh, 1.0 - fade);
        rlDisableVertexArray();
    }
    rlColorMask(true, true, true, true);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlDisableFramebuffer();
    shadow_drawn_ = true;
}

DeepRenderer::LitUniforms DeepRenderer::LitUniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.sunlight = at("sunLight"), .cloud_shadow = at("cloudShadow"), .center = at("shadowCenter"),
            .u = at("shadowU"), .v = at("shadowV"), .ceiling = at("shadowCeiling"), .on = at("shadowOn"),
            .terrain = TerrainShadow::Uniforms::of(program)};
}

void DeepRenderer::set_shadows(const Program& program, const LitUniforms& at, const DeepCamera& camera,
                               const DeepLight& light) const {
    program.set(at.sunlight, static_cast<float>(std::clamp(light.sunlight, 0.0, 1.0)));
    program.set(at.on, shadow_drawn_ ? 1.0f : 0.0f);
    program.set(at.center, shadow_origin_ - camera.eye);
    program.set(at.u, shadow_u_);
    program.set(at.v, shadow_v_);
    program.set(at.ceiling, static_cast<float>(kShadowCeilingM));
    program.set(at.cloud_shadow, kShadowSlot);
    bind_texture(kShadowSlot, shadow_drawn_ ? shadow_map_ : 0, false);
    terrain_shadow_.set(program, at.terrain, camera.eye);
}

}  // namespace sphorex::viewer
