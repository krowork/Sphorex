// The blur of what is far: see deep_blur.hpp.
#include "render/deep_blur.hpp"

#include "render/deep_renderer_shared.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace sphorex::viewer {

using deep_render::kFar;

DeepBlur::DeepBlur() {
    program_.load(shaders::deep_sky_vert, shaders::deep_blur_frag);
    const auto at = [this](const char* name) { return program_.location(name); };
    uniforms_ = {.picture = at("picture"), .seen = at("seen"), .direction = at("direction"),
                 .log_far = at("logFar"), .blur_m = at("blurM"), .most_px = at("mostPx"), .zoom = at("zoom"),
                 .reach = at("reach"), .sigmas = at("sigmas"), .making = at("making")};
}

DeepBlur::~DeepBlur() {
    unload_frames();
    program_.unload();
}

void DeepBlur::unload_frames() {
    if (frame_ == 0) return;
    rlUnloadFramebuffer(frame_);
    rlUnloadTexture(color_);
    rlUnloadFramebuffer(sigma_frame_);
    rlUnloadTexture(sigma_);
    frame_ = color_ = sigma_frame_ = sigma_ = 0;
}

void DeepBlur::resize(int width, int height) {
    unload_frames();
    width_ = width;
    height_ = height;
    if (width <= 0 || height <= 0) return;
    color_ = rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(frame_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    sigma_ = rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R16, 1);
    sigma_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(sigma_frame_, sigma_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(frame_) || !rlFramebufferComplete(sigma_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffers of the blur are not complete");
        unload_frames();
    }
    rlDisableFramebuffer();
}

void DeepBlur::draw(const Picture& picture, const DeepView& view, double zoom, const WindowTriangle& over_window) const {
    if (view.blur_px <= 0.0 || frame_ == 0) return;
    // In the window's pixels, as raylib counts them, of the render's.
    const double most = view.blur_px * width_ / std::max(1, GetScreenWidth());
    const Uniforms& b = uniforms_;
    program_.set(b.log_far, std::log2(1.0 + kFar));
    program_.set(b.blur_m, view.blur_m);
    program_.set(b.most_px, most);
    program_.set(b.zoom, zoom);
    program_.set(b.reach, std::clamp(static_cast<int>(std::ceil(2.5 * most)), 1, 16));
    program_.set(b.picture, 3);
    program_.set(b.seen, 1);
    program_.set(b.sigmas, 2);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(picture.seen);
    // The deviation of each pixel...
    rlEnableFramebuffer(sigma_frame_);
    rlViewport(0, 0, width_, height_);
    program_.set(b.making, 1);
    over_window.draw();
    program_.set(b.making, 0);
    rlActiveTextureSlot(2);
    rlEnableTexture(sigma_);
    // ...then across into color_, then up and down back into the scene's.
    const std::array<std::pair<unsigned int, unsigned int>, 2> passes{{{frame_, picture.color}, {picture.frame, color_}}};
    for (std::size_t k = 0; k < passes.size(); ++k) {
        rlEnableFramebuffer(passes[k].first);
        rlViewport(0, 0, width_, height_);
        rlActiveTextureSlot(3);
        rlEnableTexture(passes[k].second);
        program_.set(b.direction, k == 0 ? Vector2{1.0f, 0.0f} : Vector2{0.0f, 1.0f});
        over_window.draw();
    }
    rlActiveTextureSlot(3);
    rlDisableTexture();
    rlActiveTextureSlot(2);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlEnableColorBlend();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}

}  // namespace sphorex::viewer
