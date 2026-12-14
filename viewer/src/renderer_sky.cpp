// The renderer's sky: the far stars, the air seen from the surface, and the moon.
#include "renderer.hpp"

#include "renderer_internal.hpp"
#include "shaders.hpp"

#include <cmath>

namespace sphorex::viewer::rendering {

void smooth_and_repeat(Texture2D& texture) {
    GenTextureMipmaps(&texture);
    SetTextureFilter(texture, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(texture, TEXTURE_WRAP_REPEAT);
}

void SkyPass::WindowProgram::load(const char* vertex_code, const char* fragment_code) {
    LitProgram::load(vertex_code, fragment_code);
    ahead = location("ahead");
    right = location("right");
    above = location("above");
}

void SkyPass::WindowProgram::set_window() const {
    const Matrix world = rlGetMatrixModelview(), lens = rlGetMatrixProjection();
    set(ahead, Vector3{-world.m2, -world.m6, -world.m10});
    set(right, Vector3Scale({world.m0, world.m4, world.m8}, 1.0f / lens.m0));
    set(above, Vector3Scale({world.m1, world.m5, world.m9}, 1.0f / lens.m5));
}

SkyPass::SkyPass() {
    const std::string lit = lit_prelude();
    sky_.load(shaders::sky_vert, (lit + shaders::sky_frag).c_str());
    stars_loc_ = sky_.location("stars");
    star_axes_ = sky_.location("starAxes");
    sky_.set_sampler("starMap", kStarSlot);
    moon_.load(shaders::sky_vert, (lit + shaders::moon_frag).c_str());
    moon_mvp_ = moon_.location("mvp");
    moon_axes_ = moon_.location("moonAxes");
    moon_albedo_ = moon_.location("moonAlbedo");
    planet_radius_ = moon_.location("planetRadius");
    array_ = rlLoadVertexArray();
}

SkyPass::~SkyPass() {
    if (stars_.id != 0) UnloadTexture(stars_);
    rlUnloadVertexArray(array_);
    sky_.unload();
    moon_.unload();
}

bool SkyPass::load_stars(const char* path) {
    if (!FileExists(path)) return false;
    Texture2D stars = LoadTexture(path);
    if (stars.id == 0) return false;
    smooth_and_repeat(stars);
    if (stars_.id != 0) UnloadTexture(stars_);
    stars_ = stars;
    return true;
}

double SkyPass::stars_seen(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const {
    if (!has_stars() || lighting.stars <= 0.0) return 0.0;
    if (lighting.air <= 0.0) return 1.0;
    // As the sky shader dims them, by the light of the sky overhead.
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    const Vec3 zenith = sky_over(eye, lighting, atmosphere).zenith * lighting.air;
    return std::exp(-30.0 * dot(zenith, Vec3{0.30, 0.59, 0.11}));
}

void SkyPass::draw_sky(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const {
    const float stars = has_stars() ? static_cast<float>(lighting.stars) : 0.0f;
    if (lighting.air <= 0.0 && stars <= 0.0f) return;
    rlDrawRenderBatchActive();  // what is batched goes under it
    sky_.set_lighting(camera, lighting, atmosphere);
    sky_.set_window();
    sky_.set(stars_loc_, stars);
    sky_.set(star_axes_, lighting.axes_among_stars);
    sky_.use();
    rlDisableDepthTest();
    rlDisableDepthMask();
    if (stars > 0.0f) {
        rlActiveTextureSlot(kStarSlot);
        rlEnableTexture(stars_.id);
    }
    rlEnableVertexArray(array_);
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

void SkyPass::draw_moon(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const {
    const Lighting::MoonLook& moon = lighting.moon;
    if (lighting.mode != Lighting::Mode::Star || moon.radius <= 0.0) return;
    rlDrawRenderBatchActive();
    moon_.set_lighting(camera, lighting, atmosphere);
    moon_.set_window();
    moon_.use();
    rlSetUniformMatrix(moon_mvp_, world_to_clip());
    moon_.set(moon_axes_, moon.axes);
    moon_.set(moon_albedo_, moon.albedo);
    moon_.set(planet_radius_, moon.planet_radius);
    rlEnableVertexArray(array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    rlDisableShader();
}

}  // namespace sphorex::viewer::rendering
