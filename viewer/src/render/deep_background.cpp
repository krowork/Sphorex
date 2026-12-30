// What is behind all: see deep_background.hpp.
#include "render/deep_background.hpp"

#include "shaders.hpp"

#include <rlgl.h>

#include <cmath>
#include <span>

namespace sphorex::viewer {

namespace {

/// How bright the far stars (assets/starmap.jpg) are drawn.
constexpr double kStarBrightness = 1.0;

}  // namespace

DeepBackground::DeepBackground() {
    program_.load(shaders::deep_sky_vert, (air_code() + shaders::deep_background_frag).c_str());
    air_uniforms_ = DeepAir::Uniforms::of(program_);
    const auto at = [this](const char* name) { return program_.location(name); };
    Uniforms& w = uniforms_;
    w.opaque_depth = at("opaqueDepth");
    w.cam_right = at("camRight");
    w.cam_up = at("camUp");
    w.cam_ahead = at("camAhead");
    w.tan_half = at("tanHalf");
    w.aspect = at("aspect");
    w.pixel = at("pixel");
    w.sun_angle = at("sunAngle");
    w.star_map = at("starMap");
    w.stars = at("stars");
    w.star_axes = at("starAxes");
    w.moon_dir = at("moonDir");
    w.moon_at = at("moonAt");
    w.moon_axes = at("moonAxes");
    w.moon_albedo = at("moonAlbedo");
    w.sun_color = at("sunColor");
    w.low_sun_color = at("lowSunColor");
}

bool DeepBackground::load_stars(const char* path) {
    if (!FileExists(path)) return false;
    Texture2D stars = LoadTexture(path);
    if (stars.id == 0) return false;
    GenTextureMipmaps(&stars);
    SetTextureFilter(stars, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(stars, TEXTURE_WRAP_REPEAT);
    stars_ = GpuTexture(stars.id);
    return true;
}

void DeepBackground::draw(const Scene& scene, const DeepCamera& camera, const DeepAir& air, const DeepLight& light,
                          const ThemeSun& sun, const WindowTriangle& over_window) const {
    const Uniforms& w = uniforms_;
    const DeepCamera::Frame f = camera.frame();
    const double tan_half = std::tan(0.5 * camera.fovy);
    program_.use();
    program_.set(w.cam_right, f.right);
    program_.set(w.cam_up, f.up);
    program_.set(w.cam_ahead, f.ahead);
    program_.set(w.tan_half, tan_half);
    program_.set(w.aspect, static_cast<double>(scene.width) / scene.height);
    program_.set(w.pixel, 2.0 * tan_half / scene.height);
    air.set(program_, air_uniforms_);
    program_.set(w.sun_angle, light.sun_angle);
    program_.set(w.sun_color, sun.color);
    program_.set(w.low_sun_color, sun.low);
    program_.set(w.stars, stars_ != 0 ? kStarBrightness : 0.0);
    program_.set(w.star_axes, std::span<const Vec3>(light.star_axes));
    // The moon: where it is from the eye, as a direction and the sine of its
    // angular radius, and from the planet's centre in planet radii, for the
    // planet's shadow on it (floats hold both well, unlike metres).
    const DeepLight::Moon& moon = light.moon;
    const Vec3 to_moon = moon.centre - camera.eye;
    const double moon_far = to_moon.length();
    if (moon.present && moon_far > moon.radius_m) {
        const Vec3 d = to_moon / moon_far;
        const Vec3 at = moon.centre / moon.planet_radius_m;
        program_.set(w.moon_dir, Vector4{static_cast<float>(d.x), static_cast<float>(d.y),
                                         static_cast<float>(d.z), static_cast<float>(moon.radius_m / moon_far)});
        program_.set(w.moon_at, Vector4{static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z),
                                        static_cast<float>(moon.radius_m / moon.planet_radius_m)});
        program_.set(w.moon_axes, std::span<const Vec3>(moon.axes));
        program_.set(w.moon_albedo, moon.albedo);
    } else {
        program_.set(w.moon_dir, Vector4{0.0f, 0.0f, 1.0f, 0.0f});
    }
    program_.set(w.opaque_depth, 1);
    program_.set(w.star_map, 2);

    // In the framebuffer without the depths it reads, in place of the
    // colour it was cleared to.
    rlEnableFramebuffer(scene.frame);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(scene.depth);
    rlActiveTextureSlot(2);
    rlEnableTexture(stars_);
    program_.use();
    over_window.draw();
    rlActiveTextureSlot(2);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlEnableColorBlend();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}

}  // namespace sphorex::viewer
