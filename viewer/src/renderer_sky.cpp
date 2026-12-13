// The renderer's sky: the far stars, the moon and the streaks of rain and snow.
#include "renderer.hpp"

#include "renderer_internal.hpp"

#include <array>
#include <cmath>
#include <cstddef>

namespace sphorex::viewer {

using namespace rendering;

bool SceneRenderer::load_stars(const char* path) {
    if (!FileExists(path)) return false;
    Texture2D stars = LoadTexture(path);
    if (stars.id == 0) return false;
    // From afar each pixel takes in several of the map: a blend of them, not one.
    GenTextureMipmaps(&stars);
    SetTextureFilter(stars, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(stars, TEXTURE_WRAP_REPEAT);
    if (stars_.id != 0) UnloadTexture(stars_);
    stars_ = stars;
    return true;
}

bool SceneRenderer::Streaks::load(const char* path) {
    if (!FileExists(path)) return false;
    int count = 0;
    Image image = LoadImageAnim(path, &count);  // the frames one under the other
    if (image.data == nullptr || count <= 0) return false;
    Texture2D loaded = LoadTextureFromImage(image);
    UnloadImage(image);
    if (loaded.id == 0) return false;
    // From afar each pixel takes in several of the tile: a blend of them, not one.
    GenTextureMipmaps(&loaded);
    SetTextureFilter(loaded, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(loaded, TEXTURE_WRAP_REPEAT);
    if (texture.id != 0) UnloadTexture(texture);
    texture = loaded;
    frames = count;
    return true;
}

bool SceneRenderer::load_streaks(const char* rain, const char* snow) {
    const bool both = rain_streaks_.load(rain);
    return snow_streaks_.load(snow) && both;
}

double SceneRenderer::stars_seen(const Camera3D& camera, const Lighting& lighting) const {
    if (!has_stars() || lighting.stars <= 0.0) return 0.0;
    if (lighting.air <= 0.0) return 1.0;
    // As the sky shader dims them, by the light of the sky overhead.
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    const Vec3 zenith = sky_over(eye, lighting, atmosphere(lighting)).zenith * lighting.air;
    return std::exp(-30.0 * dot(zenith, Vec3{0.30, 0.59, 0.11}));
}

void SceneRenderer::draw_sky(const Camera3D& camera, const Lighting& lighting) const {
    const float stars = has_stars() ? static_cast<float>(lighting.stars) : 0.0f;
    if (lighting.air <= 0.0 && stars <= 0.0f) return;
    rlDrawRenderBatchActive();  // what is batched goes under it
    sky_shader_.set(camera, lighting, atmosphere(lighting));
    set_window_directions(sky_shader_.shader, ahead_loc_, right_loc_, above_loc_);
    SetShaderValue(sky_shader_.shader, stars_loc_, &stars, SHADER_UNIFORM_FLOAT);
    std::array<float, 9> axes{};
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3& a = lighting.axes_among_stars[i];
        axes[3 * i] = static_cast<float>(a.x);
        axes[3 * i + 1] = static_cast<float>(a.y);
        axes[3 * i + 2] = static_cast<float>(a.z);
    }
    SetShaderValueV(sky_shader_.shader, star_axes_loc_, axes.data(), SHADER_UNIFORM_VEC3, 3);
    rlEnableShader(sky_shader_.shader.id);
    rlDisableDepthTest();
    rlDisableDepthMask();
    if (stars > 0.0f) {
        rlActiveTextureSlot(kStarSlot);
        rlEnableTexture(stars_.id);
    }
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    if (stars > 0.0f) {
        rlDisableTexture();
        rlActiveTextureSlot(0);
    }
    rlEnableDepthMask();
    rlEnableDepthTest();
    rlDisableShader();
}

void SceneRenderer::set_window_directions(const Shader& shader, int ahead_loc, int right_loc, int above_loc) {
    const Matrix world = rlGetMatrixModelview(), lens = rlGetMatrixProjection();
    const Vector3 ahead{-world.m2, -world.m6, -world.m10};
    const Vector3 right = Vector3Scale({world.m0, world.m4, world.m8}, 1.0f / lens.m0);
    const Vector3 above = Vector3Scale({world.m1, world.m5, world.m9}, 1.0f / lens.m5);
    SetShaderValue(shader, ahead_loc, &ahead, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, right_loc, &right, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, above_loc, &above, SHADER_UNIFORM_VEC3);
}

void SceneRenderer::draw_moon(const Camera3D& camera, const Lighting& lighting) const {
    const Lighting::MoonLook& moon = lighting.moon;
    if (lighting.mode != Lighting::Mode::Star || moon.radius <= 0.0) return;
    rlDrawRenderBatchActive();
    moon_shader_.set(camera, lighting, atmosphere(lighting));
    set_window_directions(moon_shader_.shader, moon_ahead_loc_, moon_right_loc_, moon_above_loc_);
    rlEnableShader(moon_shader_.shader.id);
    rlSetUniformMatrix(moon_mvp_loc_, world_to_clip());
    std::array<float, 9> axes{};
    for (std::size_t i = 0; i < 3; ++i) {
        axes[3 * i] = static_cast<float>(moon.axes[i].x);
        axes[3 * i + 1] = static_cast<float>(moon.axes[i].y);
        axes[3 * i + 2] = static_cast<float>(moon.axes[i].z);
    }
    SetShaderValueV(moon_shader_.shader, moon_axes_loc_, axes.data(), SHADER_UNIFORM_VEC3, 3);
    const float albedo = static_cast<float>(moon.albedo);
    SetShaderValue(moon_shader_.shader, moon_albedo_loc_, &albedo, SHADER_UNIFORM_FLOAT);
    const float planet_radius = static_cast<float>(moon.planet_radius);
    SetShaderValue(moon_shader_.shader, planet_radius_loc_, &planet_radius, SHADER_UNIFORM_FLOAT);
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    rlDisableShader();
}

}  // namespace sphorex::viewer
