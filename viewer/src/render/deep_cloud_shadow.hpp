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

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace sphorex::viewer {

struct DeepAir;

/// The faces of the clouds drawn along the sun's rays onto the ground around
/// the eye: what each lets through multiplied, and the lowest and highest of
/// them. Drawn again when the sky, the sun or the eye have changed enough
/// since the last, over some frames, while the last is read; none (the eye's share of the sun all over) without clouds
/// or with the sun low.
class CloudShadow {
public:
    /// Makes the program and the map.
    CloudShadow();

    /// Before each frame is drawn: draws some of the map again if it is to be, for
    /// the eye (from the planet's centre) in this air, with the theme's looks
    /// of the clouds.
    void update(const SkyMeshes& sky, const Vec3& eye, const DeepAir& air, const Theme& theme);
    /// The clouds look otherwise from now on: the next update() draws it again.
    void forget() {
        drawn_ = false;
        drawing_.reset();
    }
    /// Has it drawn whole in one frame: for pictures, which need no even
    /// frames.
    void draw_at_once(bool at_once) { at_once_ = at_once; }
    /// Is some of it to be drawn yet?
    [[nodiscard]] bool changing() const noexcept { return drawing_.has_value(); }

    /// Where a program's uniforms of it are (deep_shadows.glsl).
    struct Uniforms {
        int map = -1, center = -1, u = -1, v = -1, ceiling = -1, on = -1;
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    /// Sets the map as drawn, from the eye now, at its texture slot
    /// (deep_render::kShadowSlot).
    void set(const Program& program, const Uniforms& at, const Vec3& eye) const;

private:
    /// What it is drawn by, and where it lies.
    struct Look {
        std::uint64_t sky = 0;  ///< SkyMeshes::number()
        double fade = 1.0;      ///< how far the sky's was (1: none)
        Vec3 sun;
        /// Its centre (from the planet's centre) and its axes across the
        /// sun's rays, over its whole width.
        Vec3 origin, u, v;
    };
    /// One being drawn, over some frames.
    struct Drawing {
        Look look;
        Vec3 eye;             ///< as it began
        bool fading = false;  ///< was the sky, as it began?
        /// The sky's, on the GPU as long as it is the same and its fade goes on.
        std::vector<std::pair<const GpuMesh*, SkyMeshes::Fade>> meshes;
        std::size_t next = 0;  ///< of them, twice over: one pass, then the other
        [[nodiscard]] bool all_in() const noexcept { return next == 2 * meshes.size(); }
    };
    /// Has so much changed since the map read that it is to be drawn in one frame?
    [[nodiscard]] bool lost(const SkyMeshes& sky, const Vec3& eye, const Vec3& sun) const;
    /// Has enough changed since for it to be drawn again?
    [[nodiscard]] bool stale(const SkyMeshes& sky, const Vec3& eye, const Vec3& sun) const;
    void begin(const SkyMeshes& sky, const Vec3& eye, const DeepAir& air, const Theme& theme);
    /// Draws about this many triangles more of drawing_.
    void go_on(std::size_t triangles);
    /// Softens the map drawn into the one that the programs read.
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
    bool drawn_ = false;  ///< soft_, by look_
    Look look_;
    std::optional<Drawing> drawing_;  ///< into map_
    bool at_once_ = false;
};

}  // namespace sphorex::viewer
