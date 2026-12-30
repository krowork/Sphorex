// The shafts of light: see deep_rays.hpp.
#include "render/deep_rays.hpp"

#include "render/deep_renderer_shared.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

namespace {

using deep_render::kFar;
/// The shafts of light are looked for this far through the air at most (m),
/// and the shadowed air dims this much more than the air's extinction alone
/// makes it (deep_rays.frag).
constexpr double kReachM = 20'000.0;
constexpr double kStrength = 3.0;

}  // namespace

DeepRays::DeepRays() {
    program_.load(shaders::deep_sky_vert, (lit_code() + shaders::deep_rays_frag).c_str());
    air_uniforms_ = DeepAir::Uniforms::of(program_);
    shadow_uniforms_ = SunShadows::Uniforms::of(program_);
    const auto at = [this](const char* name) { return program_.location(name); };
    uniforms_ = {.opaque_depth = at("opaqueDepth"), .cam_right = at("camRight"), .cam_up = at("camUp"),
                 .cam_ahead = at("camAhead"), .tan_half = at("tanHalf"), .aspect = at("aspect"),
                 .log_far = at("logFar"), .risen = at("risen"), .clear_sky = at("clearSky"), .reach = at("reach"),
                 .strength = at("strength"), .sun_color = at("sunColor"), .low_sun_color = at("lowSunColor")};
    up_program_.load(shaders::deep_sky_vert, shaders::deep_rays_up_frag);
    up_rays_ = up_program_.location("rays");
    up_depth_ = up_program_.location("opaqueDepth");
}

void DeepRays::resize(int width, int height) {
    frame_ = {};
    color_ = {};
    width_ = width;
    height_ = height;
    if (width <= 0 || height <= 0) return;
    // Each pixel of theirs for two by two of the window's.
    color_ = GpuTexture(
        rlLoadTexture(nullptr, (width + 1) / 2, (height + 1) / 2, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1));
    frame_ = GpuFramebuffer(rlLoadFramebuffer());
    rlFramebufferAttach(frame_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffer of the shafts of light is not complete");
        frame_ = {};
        color_ = {};
    }
    rlDisableFramebuffer();
}

void DeepRays::draw(const Scene& scene, const DeepCamera& camera, const Light& light,
                    const WindowTriangle& over_window) const {
    const double rise = dot(light.air.sun, light.air.up);
    const double risen = std::clamp((rise + 0.01) / 0.03, 0.0, 1.0);
    const double sun = risen * risen * (3.0 - 2.0 * risen);
    if (frame_ == 0 || sun <= 0.0) return;
    const Uniforms& r = uniforms_;
    const DeepCamera::Frame f = camera.frame();
    program_.use();
    light.air.set(program_, air_uniforms_);
    light.shadows.set(program_, shadow_uniforms_);
    program_.set(r.cam_right, f.right);
    program_.set(r.cam_up, f.up);
    program_.set(r.cam_ahead, f.ahead);
    program_.set(r.tan_half, std::tan(0.5 * camera.fovy));
    program_.set(r.aspect, static_cast<double>(width_) / height_);
    program_.set(r.log_far, std::log2(1.0 + kFar));
    program_.set(r.risen, sun);
    program_.set(r.clear_sky, 1.0 - std::clamp(light.overcast, 0.0, 1.0));
    program_.set(r.reach, kReachM);
    program_.set(r.strength, kStrength);
    program_.set(r.sun_color, light.sun.shafts);
    program_.set(r.low_sun_color, light.sun.low);
    program_.set(r.opaque_depth, 1);

    // At half the window's size, each pixel written whole...
    rlEnableFramebuffer(frame_);
    rlViewport(0, 0, (width_ + 1) / 2, (height_ + 1) / 2);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(scene.depth);
    program_.use();
    over_window.draw();

    // ...then over what is drawn, in the framebuffer without the depths
    // they read: their light added, what is there dimmed by their alpha.
    // (raylib leaves no program nor vertices in use as it changes how
    // colours blend: they are taken after.)
    rlEnableFramebuffer(scene.frame);
    rlViewport(0, 0, width_, height_);
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY);
    rlActiveTextureSlot(3);
    rlEnableTexture(color_);
    up_program_.use();
    up_program_.set(up_rays_, 3);
    up_program_.set(up_depth_, 1);
    over_window.draw();
    rlActiveTextureSlot(3);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}

}  // namespace sphorex::viewer
