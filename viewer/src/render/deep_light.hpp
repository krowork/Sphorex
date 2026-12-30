// Sphorex Viewer — what the programs of a deep planet's renderer share of the
// light of a frame: the air they see things through (shaders/deep_air.glsl)
// and the shadows on the sun's light (shaders/deep_shadows.glsl).
#pragma once

#include "render/deep_terrain_shadow.hpp"
#include "render/shader_program.hpp"
#include "scene/atmosphere.hpp"

#include <sphorex/sphorex.hpp>

#include <string>

namespace sphorex::viewer {

/// What the code of a fragments' program starts with, to see through the air:
/// its version and deep_air.glsl.
[[nodiscard]] std::string air_code();
/// And of one lit by the sun: deep_shadows.glsl after it.
[[nodiscard]] std::string lit_code();

/// The air of a frame.
struct DeepAir {
    Vec3 sun{1.0, 0.0, 0.0};  ///< unit, towards it
    Vec3 up{0.0, 0.0, 1.0};   ///< the eye's
    double horizon = 0.0;     ///< a sine
    SkyColors colors{};
    double eye_height = 0.0;  ///< over the sea (m)
    double sea_radius = 1.0;  ///< m
    double extinction = 0.0;  ///< at the sea's level, mean of the colours (1/m)
    double scale_m = 1.0;     ///< the height it thins out over
    Vec3 tint{1.0, 1.0, 1.0};  ///< Theme::air_tint

    /// Where a program's uniforms of it are.
    struct Uniforms {
        int sun_dir = -1, eye_up = -1, horizon = -1, zenith = -1, horizon_color = -1, glow = -1;
        int eye_height = -1, sigma = -1, scale = -1, radius = -1, tint = -1;
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    void set(const Program& program, const Uniforms& at) const;
};

/// The maps of the shadows as drawn, from the eye now.
struct SunShadows {
    double sunlight = 1.0;       ///< the share of the sun's light at the eye (DeepLight::sunlight)
    bool clouds = false;         ///< is there a map of the clouds' shadows?
    unsigned int cloud_map = 0;  ///< its texture
    /// Where it lies: its centre from the eye, and its axes over its whole width.
    Vec3 center, u, v;
    double ceiling_m = 0.0;  ///< no weather over this height
    const TerrainShadow& terrain;
    Vec3 eye;  ///< from the planet's centre

    /// Where a program's uniforms of them are.
    struct Uniforms {
        int sunlight = -1, cloud_shadow = -1, center = -1, u = -1, v = -1, ceiling = -1, on = -1;
        TerrainShadow::Uniforms terrain;
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    /// Sets them, with the maps at their texture slots
    /// (deep_render::kShadowSlot and kTerrainSlot).
    void set(const Program& program, const Uniforms& at) const;
};

}  // namespace sphorex::viewer
