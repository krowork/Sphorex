// The air and the shadows that the programs share: see deep_light.hpp.
#include "render/deep_light.hpp"

#include "render/deep_renderer_shared.hpp"
#include "render/gl_calls.hpp"
#include "shaders.hpp"

#include <algorithm>

namespace sphorex::viewer {

using deep_render::kShadowSlot;

std::string air_code() { return std::string("#version 330\n") + shaders::deep_air_glsl; }

std::string lit_code() { return air_code() + shaders::deep_shadows_glsl; }

DeepAir::Uniforms DeepAir::Uniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.sun_dir = at("sunDir"), .eye_up = at("eyeUp"), .horizon = at("horizon"),
            .zenith = at("zenithColor"), .horizon_color = at("horizonColor"), .glow = at("glowColor"),
            .eye_height = at("eyeHeight"), .sigma = at("airSigma"), .scale = at("airScale"), .radius = at("airRadius"),
            .tint = at("airTint")};
}

void DeepAir::set(const Program& program, const Uniforms& at) const {
    program.set(at.sun_dir, sun);
    program.set(at.eye_up, up);
    program.set(at.horizon, horizon);
    program.set(at.zenith, colors.zenith);
    program.set(at.horizon_color, colors.horizon);
    program.set(at.glow, colors.glow);
    program.set(at.eye_height, eye_height);
    program.set(at.sigma, extinction);
    program.set(at.scale, scale_m);
    program.set(at.radius, sea_radius);
    program.set(at.tint, tint);
}

SunShadows::Uniforms SunShadows::Uniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.sunlight = at("sunLight"), .cloud_shadow = at("cloudShadow"), .center = at("shadowCenter"),
            .u = at("shadowU"), .v = at("shadowV"), .ceiling = at("shadowCeiling"), .on = at("shadowOn"),
            .terrain = TerrainShadow::Uniforms::of(program)};
}

void SunShadows::set(const Program& program, const Uniforms& at) const {
    program.set(at.sunlight, static_cast<float>(std::clamp(sunlight, 0.0, 1.0)));
    program.set(at.on, clouds ? 1.0f : 0.0f);
    program.set(at.center, center);
    program.set(at.u, u);
    program.set(at.v, v);
    program.set(at.ceiling, static_cast<float>(ceiling_m));
    program.set(at.cloud_shadow, kShadowSlot);
    bind_texture(kShadowSlot, clouds ? cloud_map : 0u, false);
    terrain.set(program, at.terrain, eye);
}

}  // namespace sphorex::viewer
