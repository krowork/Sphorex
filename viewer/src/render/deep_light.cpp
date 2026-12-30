// The air and the shadows that the programs share: see deep_light.hpp.
#include "render/deep_light.hpp"

#include "shaders.hpp"

#include <algorithm>

namespace sphorex::viewer {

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
    return {.sunlight = program.location("sunLight"), .clouds = CloudShadow::Uniforms::of(program),
            .terrain = TerrainShadow::Uniforms::of(program)};
}

void SunShadows::set(const Program& program, const Uniforms& at) const {
    program.set(at.sunlight, static_cast<float>(std::clamp(sunlight, 0.0, 1.0)));
    clouds.set(program, at.clouds, eye);
    terrain.set(program, at.terrain, eye);
}

}  // namespace sphorex::viewer
