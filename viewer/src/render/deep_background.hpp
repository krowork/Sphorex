// Sphorex Viewer — what is behind all that the DeepRenderer draws: the sky,
// the far stars, the sun and the moon (shaders/deep_background.frag).
#pragma once

#include "render/deep_light.hpp"
#include "render/gpu_object.hpp"
#include "render/shader_program.hpp"
#include "render/window_triangle.hpp"
#include "scene/deep_camera.hpp"
#include "scene/theme.hpp"

namespace sphorex::viewer {

class DeepBackground {
public:
    DeepBackground();

    /// Loads the map of the far stars (an equirectangular picture); without
    /// it none are drawn. False if it cannot be read.
    bool load_stars(const char* path);

    /// What it is drawn into, and what is there.
    struct Scene {
        unsigned int frame = 0;  ///< a framebuffer of its colours alone
        unsigned int depth = 0;  ///< the depths of what is opaque
        int width = 0, height = 0;
    };
    /// Draws it where no ground was: the sky of this air, and over the
    /// horizon the stars, the sun and the moon.
    void draw(const Scene& scene, const DeepCamera& camera, const DeepAir& air, const DeepLight& light,
              const ThemeSun& sun, const WindowTriangle& over_window) const;

private:
    Program program_;
    DeepAir::Uniforms air_uniforms_;
    struct Uniforms {
        int opaque_depth = -1, cam_right = -1, cam_up = -1, cam_ahead = -1, tan_half = -1, aspect = -1;
        int pixel = -1, sun_angle = -1, star_map = -1, stars = -1, star_axes = -1;
        int moon_dir = -1, moon_at = -1, moon_axes = -1, moon_albedo = -1;
        int sun_color = -1, low_sun_color = -1;
    } uniforms_;
    GpuTexture stars_;  ///< the map of the stars (0: none)
};

}  // namespace sphorex::viewer
