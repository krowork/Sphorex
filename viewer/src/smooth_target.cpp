#include "smooth_target.hpp"

#include "gl_calls.hpp"

#include <raylib.h>
#include <rlgl.h>

namespace sphorex::viewer {

void SmoothTarget::release() {
    if (framebuffer_ != 0) {
        rlUnloadFramebuffer(framebuffer_);  // with its depths
        depth_ = 0;
    }
    unload_renderbuffer(color_);
    unload_renderbuffer(depth_);
    framebuffer_ = color_ = depth_ = 0;
    usable_ = false;
}

void SmoothTarget::fit_window() {
    const int width = GetRenderWidth(), height = GetRenderHeight();
    if (width == width_ && height == height_) return;
    release();
    width_ = width;
    height_ = height;
    if (width <= 0 || height <= 0) return;
    color_ = load_renderbuffer(width, height, kSamples, RenderbufferFormat::Color);
    depth_ = load_renderbuffer(width, height, kSamples, RenderbufferFormat::Depth);
    if (color_ == 0 || depth_ == 0) return;
    framebuffer_ = rlLoadFramebuffer();
    rlFramebufferAttach(framebuffer_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_RENDERBUFFER, 0);
    rlFramebufferAttach(framebuffer_, depth_, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_RENDERBUFFER, 0);
    usable_ = rlFramebufferComplete(framebuffer_);
    rlDisableFramebuffer();
}

void SmoothTarget::begin() {
    fit_window();
    if (!usable_) return;
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(framebuffer_);
}

void SmoothTarget::show() {
    if (!usable_) return;
    rlDrawRenderBatchActive();  // what is batched belongs here
    rlDisableFramebuffer();
    rlClearScreenBuffers();
    rlBindFramebuffer(RL_READ_FRAMEBUFFER, framebuffer_);
    constexpr int kColorBit = 0x4000;  // GL_COLOR_BUFFER_BIT, which rlgl does not name
    rlBlitFramebuffer(0, 0, width_, height_, 0, 0, width_, height_, kColorBit);
    rlDisableFramebuffer();
}

}  // namespace sphorex::viewer
