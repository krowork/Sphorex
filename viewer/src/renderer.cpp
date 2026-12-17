// The renderer: what its passes share, the scene as the GPU takes it, and
// the calls of SceneRenderer, each handed to its pass.
#include "renderer.hpp"

#include "renderer_internal.hpp"
#include "shaders.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace sphorex::viewer::rendering {

SkyColors sky_over(const Vec3& eye, const Lighting& lighting, const Atmosphere& atmosphere) {
    const Vec3 up = eye.normalized();
    SkyColors sky = lighting.mode == Lighting::Mode::DailyMean
                        ? daily_mean_sky_colors(up.z, lighting.star_direction.z, lighting.flux_scale)
                        : sky_colors(dot(up, lighting.star_direction) + atmosphere.horizon_dip(eye.length()),
                                     lighting.air_look);
    if (lighting.mode == Lighting::Mode::Star) {  // in the moon's shadow the sky darkens too
        sky.zenith = sky.zenith * lighting.starlight;
        sky.horizon = sky.horizon * lighting.starlight;
        sky.glow = sky.glow * lighting.starlight;
    }
    return sky;
}

void Buffer::release() {
    if (array != 0) rlUnloadVertexArray(array);
    if (buffer != 0) rlUnloadVertexBuffer(buffer);
    array = buffer = 0;
    capacity = 0;
}

void LitProgram::load(const char* vertex_code, const char* fragment_code) {
    Program::load(vertex_code, fragment_code);
    view_pos_ = location("viewPos");
    sun_dir_ = location("sunDir");
    light_mode_ = location("lightMode");
    flux_scale_ = location("fluxScale");
    air_ = location("air");
    sky_zenith_ = location("skyZenith");
    sky_horizon_ = location("skyHorizon");
    sky_glow_ = location("skyGlow");
    horizon_dip_ = location("horizonDip");
    skylight_ = location("skylightStrength");
    air_shell_ = location("airShell");
    moon_ball_ = location("moonBall");
    star_angle_ = location("starAngle");
}

void LitProgram::set_lighting(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const {
    set(view_pos_, camera.position);
    set(light_mode_, static_cast<int>(lighting.mode));
    set(sun_dir_, lighting.star_direction);
    set(flux_scale_, lighting.flux_scale);
    const Lighting::MoonLook& moon = lighting.moon;
    const bool moon_shown = lighting.mode == Lighting::Mode::Star && moon.radius > 0.0;
    set(moon_ball_, Vector4{static_cast<float>(moon.centre.x), static_cast<float>(moon.centre.y),
                            static_cast<float>(moon.centre.z), moon_shown ? static_cast<float>(moon.radius) : 0.0f});
    set(star_angle_, lighting.star_angle);

    set(air_, lighting.air);
    if (lighting.air <= 0.0) return;
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    set(horizon_dip_, atmosphere.horizon_dip(eye.length()));
    set(skylight_, lighting.air_look.skylight);
    const SkyColors sky = sky_over(eye, lighting, atmosphere);
    set(sky_zenith_, sky.zenith);
    set(sky_horizon_, sky.horizon);
    set(sky_glow_, sky.glow);
    set(air_shell_, Vec3{atmosphere.floor, atmosphere.thickness, atmosphere.extinction});
}

std::string lit_prelude() { return std::string("#version 330\n") + shaders::light_glsl; }

std::string define(const char* name, double value) {
    return std::string("#define ") + name + " " + std::to_string(value) + "\n";
}

View view(const Camera3D& camera, double opaque_radius) {
    const float16 clip = MatrixToFloatV(world_to_clip());
    // Also from among the cells, as on the surface: the ball lies under every
    // face, so the ground hides what is behind it from any eye above it (and
    // View::sees() hides nothing from an eye within it).
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    return View(eye, clip.v, opaque_radius);
}

}  // namespace sphorex::viewer::rendering

namespace sphorex::viewer {

using namespace rendering;

SceneRenderer::SceneRenderer() = default;

SceneRenderer::~SceneRenderer() = default;

void SceneRenderer::upload(const Scene& scene) { upload(scene, prepare(scene)); }

void SceneRenderer::upload(const Scene& scene, Prepared prepared) {
    level_cell_angles_ = prepared.level_cell_angles;
    detail_patches_ = prepared.detail_patches;
    if (!detail_patches_.empty() && patch_neighbors_.empty()) {
        const SurfaceTiling patches(kDetailPatchDepth);
        for (std::size_t p = 0; p < patches.size(); ++p) patch_neighbors_.push_back(patches.neighbors(p));
    }
    faces_.upload(scene, prepared);
    clouds_.upload_columns(prepared);
}

void SceneRenderer::update_colors(const Scene& scene) { faces_.update_colors(scene); }

void SceneRenderer::cast_shadows(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds,
                                 double fade) {
    shadows_.cast(eye, eye_height, star_direction, clouds, fade, faces_, clouds_);
}

bool SceneRenderer::load_stars(const char* path) { return sky_.load_stars(path); }

void SceneRenderer::draw_sky(const Camera3D& camera, const Lighting& lighting) const {
    sky_.draw_sky(camera, lighting, atmosphere(lighting));
}

double SceneRenderer::stars_seen(const Camera3D& camera, const Lighting& lighting) const {
    return sky_.stars_seen(camera, lighting, atmosphere(lighting));
}

void SceneRenderer::draw_moon(const Camera3D& camera, const Lighting& lighting) const {
    sky_.draw_moon(camera, lighting, atmosphere(lighting));
}

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting, bool colors) {
    if (faces_.empty()) return;
    faces_.draw(camera, lighting, atmosphere(lighting), view(camera), outside(camera), colors, shadows_,
                detail(camera, lighting));
}

void SceneRenderer::upload_edges(const SceneEdges& edges) { edges_.upload(edges); }

void SceneRenderer::draw_edges(const Camera3D& camera, Color color, bool faces, const Lighting& lighting) {
    edges_.draw(camera, color, faces, lighting, atmosphere(lighting), view(camera));
}

void SceneRenderer::upload_clouds(const CloudLayer& layer) { clouds_.upload(layer); }

void SceneRenderer::finish_clouds() { clouds_.finish(); }

void SceneRenderer::draw_clouds(const Camera3D& camera, const Lighting& lighting, bool clouds, bool rain,
                                double fade, double streak_seconds, double density, double surface) {
    clouds_.draw(camera, lighting, atmosphere(lighting), view(camera), clouds, rain, fade, streak_seconds, density,
                 surface, detail(camera, lighting).level);
}

bool SceneRenderer::load_streaks(const char* rain_path, const char* snow_path) {
    return clouds_.load_streaks(rain_path, snow_path);
}

Atmosphere SceneRenderer::atmosphere(const Lighting& lighting) const {
    return Atmosphere::over(faces_.opaque_radius(), faces_.highest(), lighting.air_look.haze);
}

View SceneRenderer::view(const Camera3D& camera) const { return rendering::view(camera, faces_.opaque_radius()); }

bool SceneRenderer::outside(const Camera3D& camera) const {
    // The nearest are clipped, which would open the cells right before the camera.
    return Vector3Length(camera.position) > faces_.highest() + 2.0 * rlGetCullDistanceNear();
}

PatchLevels SceneRenderer::detail(const Camera3D& camera, const Lighting& lighting) const {
    PatchLevels levels;
    if (level_cell_angles_.size() < 2 || camera.projection != CAMERA_PERSPECTIVE) return levels;
    const double radius = faces_.highest();
    const double pixels = pixels_per_radian(camera.fovy * DEG2RAD, GetRenderHeight());
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    const Atmosphere air = atmosphere(lighting);
    levels.level.reserve(detail_patches_.size());
    for (const Patch& patch : detail_patches_) {
        const Vec3 nearest = nearest_point(eye, patch);
        // What the air lets through on the way there, as the faces' shader
        // dims them (light.glsl, through_air()), least in the colour that
        // it dims least; from its top, through the thinnest air.
        double seen = 1.0;
        if (lighting.air > 0.0 && nearest.length() > 0.0) {
            seen = std::exp(-lighting.air * kLeastAirColor * air.depth(eye, nearest.normalized() * patch.highest));
        }
        levels.level.push_back(
            detail_level(level_cell_angles_, radius, (nearest - eye).length(), pixels, detail_pixels(seen)));
    }
    levels.uneven.resize(levels.level.size());
    for (std::size_t p = 0; p < levels.level.size(); ++p) {
        for (const std::uint32_t n : patch_neighbors_[p]) levels.uneven[p] |= levels.level[n] != levels.level[p];
    }
    return levels;
}

void draw_segments(const std::vector<Vec3>& points, Color color) {
    // rlVertex3f flushes the batch by itself when it fills up.
    rlBegin(RL_LINES);
    rlColor4ub(color.r, color.g, color.b, color.a);
    for (std::size_t i = 0; i + 1 < points.size(); i += 2) {
        rlVertex3f(static_cast<float>(points[i].x), static_cast<float>(points[i].y),
                   static_cast<float>(points[i].z));
        rlVertex3f(static_cast<float>(points[i + 1].x), static_cast<float>(points[i + 1].y),
                   static_cast<float>(points[i + 1].z));
    }
    rlEnd();
}

}  // namespace sphorex::viewer
