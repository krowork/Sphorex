// Sphorex Viewer — what is far blurred by its distance
// (shaders/deep_blur.frag), over what the DeepRenderer has drawn.
#pragma once

#include "render/shader_program.hpp"
#include "render/window_triangle.hpp"
#include "scene/deep_params.hpp"

namespace sphorex::viewer {

class DeepBlur {
public:
    DeepBlur();
    ~DeepBlur();
    DeepBlur(const DeepBlur&) = delete;
    DeepBlur& operator=(const DeepBlur&) = delete;

    /// For a window of this size (in the render's pixels; 0: none).
    void resize(int width, int height);

    /// What it blurs.
    struct Picture {
        unsigned int color = 0;  ///< the scene's colours
        unsigned int frame = 0;  ///< a framebuffer of them alone
        unsigned int seen = 0;   ///< how far what each pixel shows is
    };
    /// Blurs it in place: the deviation of each pixel first, then across the
    /// window, then up and down; nothing if deep.view.blur_px is 0. `zoom`:
    /// the binoculars', through which it is less.
    void draw(const Picture& picture, const DeepView& view, double zoom, const WindowTriangle& over_window) const;

private:
    void unload_frames();

    Program program_;
    struct Uniforms {
        int picture = -1, seen = -1, direction = -1, log_far = -1, blur_m = -1, most_px = -1, zoom = -1, reach = -1;
        int sigmas = -1, making = -1;
    } uniforms_;
    int width_ = 0, height_ = 0;
    // The colours blurred across the window and their framebuffer, and the
    // deviation of each pixel (half floats) and theirs (0: none).
    unsigned int color_ = 0;
    unsigned int frame_ = 0;
    unsigned int sigma_ = 0;
    unsigned int sigma_frame_ = 0;
};

}  // namespace sphorex::viewer
