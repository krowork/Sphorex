// Sphorex Viewer — the light of a frame of a deep planet, and what the
// renderer's programs share of it: the air they see things through
// (shaders/deep_air.glsl) and the shadows on the sun's light
// (shaders/deep_shadows.glsl).
#pragma once

#include "render/deep_cloud_shadow.hpp"
#include "render/deep_terrain_shadow.hpp"
#include "render/shader_program.hpp"
#include "scene/atmosphere.hpp"
#include "scene/deep_weather.hpp"

#include <sphorex/sphorex.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sphorex::viewer {

/// What the code of a fragments' program starts with, to see through the air:
/// its version and deep_air.glsl.
[[nodiscard]] std::string air_code();
/// And of one lit by the sun: deep_shadows.glsl after it.
[[nodiscard]] std::string lit_code();

/// The sky and the sun.
struct DeepLight {
    Vec3 sun{1.0, 0.0, 0.0};  ///< unit, towards it
    double t_days = 0.0;  ///< the time, for the seasons
    double waves_s = 0.0;  ///< how long the water's waves have drifted (wave_drift())
    /// Angular radius of its disc (rad), as seen from the planet.
    double sun_angle = 0.00465;
    /// The planet's axes among the far stars (StarSystem::body_axes()).
    std::array<Vec3, 3> star_axes{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
    /// Share of the sun's light that the clouds let through to the ground.
    double sunlight = 1.0;
    /// How grey the clouds make the sky (0 … 1).
    double overcast = 0.0;
    /// The cloud the eye is in, if any: how much light it takes per metre
    /// (0: none) and its colour, lit.
    double haze_sigma = 0.0;
    Vec3 haze_color{0.8, 0.8, 0.8};
    /// The moon (star::Moon), if the planet has one, in the world's frame:
    /// planet-centred, in metres.
    struct Moon {
        bool present = false;
        Vec3 centre;
        double radius_m = 0.0;
        /// Its own axes (star::Moon::axes()), which its markings turn with.
        std::array<Vec3, 3> axes{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
        double albedo = 0.12;
        double planet_radius_m = 1.0;  ///< whose shadow it may be in
    } moon;
    /// What falls around the eye (falling_streaks()), if anything.
    std::vector<FallingStreak> falling;
    std::uint8_t falling_contents = 0;
};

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
    double sunlight = 1.0;  ///< the share of the sun's light at the eye (DeepLight::sunlight)
    const CloudShadow& clouds;
    const TerrainShadow& terrain;
    Vec3 eye;  ///< from the planet's centre

    /// Where a program's uniforms of them are.
    struct Uniforms {
        int sunlight = -1;
        CloudShadow::Uniforms clouds;
        TerrainShadow::Uniforms terrain;
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    /// Sets them, with the maps at their texture slots
    /// (deep_render::kShadowSlot and kTerrainSlot).
    void set(const Program& program, const Uniforms& at) const;
};

}  // namespace sphorex::viewer
