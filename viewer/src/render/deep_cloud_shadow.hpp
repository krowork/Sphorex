// Sphorex Viewer — the shadows that a deep planet's clouds cast: their map as
// the sun sees them (shaders/deep_cloud_shadow.frag), softened
// (shaders/deep_cloud_soften.frag), and how the lit programs
// read it (shaders/deep_shadows.glsl).
#pragma once

#include "render/deep_sky_meshes.hpp"
#include "render/gpu_object.hpp"
#include "render/shader_program.hpp"
#include "render/window_triangle.hpp"
#include "scene/theme.hpp"

#include <sphorex/sphorex.hpp>

#include <cstdint>

namespace sphorex::viewer {

struct DeepAir;

/// The faces of the clouds drawn along the sun's rays onto the ground around
/// the eye: what each lets through multiplied, and the lowest and highest of
/// them. Drawn again when the sky, the sun or the eye have changed enough
/// since the last; none (the eye's share of the sun all over) without clouds
/// or with the sun low.
class CloudShadow {
public:
    /// Makes the program and the map.
    CloudShadow();

    /// Before each frame is drawn: draws the map again if it is to be, for
    /// the eye (from the planet's centre) in this air, with the theme's looks
    /// of the clouds.
    void update(const SkyMeshes& sky, const Vec3& eye, const DeepAir& air, const Theme& theme);
    /// The clouds look otherwise from now on: the next update() draws it again.
    void forget() { drawn_ = false; }

    /// Where a program's uniforms of it are (deep_shadows.glsl).
    struct Uniforms {
        int map = -1, center = -1, u = -1, v = -1, ceiling = -1, on = -1;
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    /// Sets the map as drawn, from the eye now, at its texture slot
    /// (deep_render::kShadowSlot).
    void set(const Program& program, const Uniforms& at, const Vec3& eye) const;

private:
    /// Softens the map just drawn into the one that the programs read.
    void soften() const;

    Program program_;  ///< deep.vert's
    struct MapUniforms {
        int view_proj = -1, offset = -1, eye_world = -1, sea_radius = -1, pass = -1, sky_look = -1;
        int center = -1, sun_dir = -1, ceiling = -1, back_reach = -1, depth_share = -1;
    } uniforms_;
    Program soften_program_;  ///< deep_sky.vert's
    struct SoftenUniforms {
        int sharp = -1, ceiling = -1, texel_m = -1;
    } soften_uniforms_;
    GpuTexture map_, soft_;  ///< as drawn, and softened: the one read
    GpuFramebuffer frame_, soft_frame_;
    WindowTriangle over_map_;
    bool drawn_ = false;
    // What it was drawn by: the sky (SkyMeshes::number()), how far its fade
    // was (1: none) and the sun.
    std::uint64_t sky_ = 0;
    double fade_ = 1.0;
    Vec3 sun_;
    /// Where it lies: its centre (from the planet's centre) and its axes
    /// across the sun's rays, over its whole width.
    Vec3 origin_, u_, v_;
};

}  // namespace sphorex::viewer
