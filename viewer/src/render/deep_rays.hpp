// Sphorex Viewer — the shafts of the sun's light through the air, over what
// the DeepRenderer has drawn (shaders/deep_rays.frag, deep_rays_up.frag).
#pragma once

#include "render/deep_light.hpp"
#include "render/gpu_object.hpp"
#include "render/shader_program.hpp"
#include "render/window_triangle.hpp"
#include "scene/deep_camera.hpp"
#include "scene/theme.hpp"

namespace sphorex::viewer {

/// What the air in the shadows of the terrain and the clouds does not
/// scatter of the sun's light, taken from what is drawn: at half the
/// window's size, and then laid over it.
class DeepRays {
public:
    DeepRays();

    /// For a window of this size (in the render's pixels; 0: none).
    void resize(int width, int height);

    /// What they are laid over.
    struct Scene {
        unsigned int frame = 0;  ///< a framebuffer of its colours alone
        unsigned int depth = 0;  ///< the depths of what is opaque
    };
    /// The light of the frame.
    struct Light {
        const DeepAir& air;
        const SunShadows& shadows;
        const ThemeSun& sun;
        double overcast = 0.0;  ///< how grey the sky is (0 … 1)
    };
    /// Lays them over the scene; none at night or under a grey sky.
    void draw(const Scene& scene, const DeepCamera& camera, const Light& light, const WindowTriangle& over_window) const;

private:
    Program program_;
    DeepAir::Uniforms air_uniforms_;
    SunShadows::Uniforms shadow_uniforms_;
    struct Uniforms {
        int opaque_depth = -1, cam_right = -1, cam_up = -1, cam_ahead = -1, tan_half = -1, aspect = -1;
        int log_far = -1, risen = -1, clear_sky = -1, reach = -1, strength = -1;
        int sun_color = -1, low_sun_color = -1;
    } uniforms_;
    // The program that lays them over the window, with where its two
    // textures are.
    Program up_program_;
    int up_rays_ = -1, up_depth_ = -1;
    int width_ = 0, height_ = 0;
    // At half the window's size: their colours (premultiplied, in half
    // floats) and framebuffer (0: none).
    GpuTexture color_;
    GpuFramebuffer frame_;
};

}  // namespace sphorex::viewer
