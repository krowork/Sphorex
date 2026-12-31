// The shadows of the clouds: see deep_cloud_shadow.hpp.
#include "render/deep_cloud_shadow.hpp"

#include "render/deep_light.hpp"
#include "render/deep_renderer_shared.hpp"
#include "render/gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <cstddef>

namespace sphorex::viewer {

namespace {

using deep_render::kShadowSlot;

/// The map of the clouds' shadows: texels a side, and how wide it is (m),
/// on the ground around the eye: texels of some 40 m, finer than the
/// clouds' blocks (their edges are softened in deep_cloud_soften.frag).
constexpr int kSide = 2048;
constexpr double kWidthM = 80'000.0;
/// No weather over this height (m).
constexpr double kCeilingM = 20'000.0;
/// The faces farther than this from the eye (m) away from the sun take
/// none of its light on the map.
constexpr double kBackM = 60'000.0;
/// With the sun under this height (a sine) the map is not drawn: its rays
/// would go too far through the air, and the sun gives little light.
constexpr double kLowestSun = 0.03;
/// The map is drawn again when the sun has turned this much (rad) since,
/// or the eye has gone this far (m) from its centre, or the sky drawn has
/// changed, or the sky's fade into the next gone on this much (or ended):
/// else it stays where it was drawn.
constexpr double kTurnRad = 0.002;
constexpr double kMoveM = 10'000.0;
constexpr double kFadeStep = 0.1;
/// It is drawn over some frames, about this many triangles in each, some 2
/// ms of the GPU's, and softened in one more: in one frame it took 12 to 25
/// ms. Once the sun or the eye have gone this many times as far as that, or
/// the sky has changed twice, all of it in one.
constexpr std::size_t kTriangles = 750'000;
constexpr double kLost = 3.0;

/// Between two directions (rad).
double angle(const Vec3& a, const Vec3& b) { return std::acos(std::clamp(dot(a, b), -1.0, 1.0)); }

/// How far the fade into this sky is (1: none, or over).
double fade_of(const SkyMeshes& sky) { return sky.fading() ? sky.fade() : 1.0; }

}  // namespace

CloudShadow::CloudShadow() {
    program_.load(shaders::deep_vert, shaders::deep_cloud_shadow_frag);
    const auto at = [this](const char* name) { return program_.location(name); };
    uniforms_ = {.view_proj = at("viewProj"), .offset = at("offset"), .eye_world = at("eyeWorld"),
                 .sea_radius = at("seaRadius"), .pass = at("pass"), .sky_look = at("skyLook"),
                 .center = at("mapCenter"), .sun_dir = at("sunDir"), .ceiling = at("ceiling"),
                 .back_reach = at("backReach"), .depth_share = at("depthShare")};
    soften_program_.load(shaders::deep_sky_vert, shaders::deep_cloud_soften_frag);
    soften_uniforms_ = {.sharp = soften_program_.location("sharp"), .ceiling = soften_program_.location("ceiling"),
                        .texel_m = soften_program_.location("texelM")};
    const auto load = [](GpuTexture& map, GpuFramebuffer& frame) {
        map = GpuTexture(rlLoadTexture(nullptr, kSide, kSide, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1));
        // Blended between texels, for the soft edges of the shadows
        // (deep_cloud_soften.frag); the heights are read each texel on its own.
        rlTextureParameters(map, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
        rlTextureParameters(map, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
        rlTextureParameters(map, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
        rlTextureParameters(map, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
        frame = GpuFramebuffer(rlLoadFramebuffer());
        rlFramebufferAttach(frame, map, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
        if (!rlFramebufferComplete(frame)) {
            TraceLog(LOG_WARNING, "Sphorex: the deep planet's map of the clouds' shadows is not complete");
        }
    };
    load(map_, frame_);
    load(soft_, soft_frame_);
    rlDisableFramebuffer();
}

void CloudShadow::update(const SkyMeshes& sky, const Vec3& eye, const DeepAir& air, const Theme& theme) {
    if (frame_ == 0 || dot(air.sun, air.up) < kLowestSun || (sky.drawn().empty() && sky.going().empty())) {
        forget();
        return;
    }
    // Its meshes may be gone from the GPU with another sky, or once the last
    // has faded out: what was being drawn of them is dropped.
    if (drawing_ && !drawing_->all_in() &&
        (drawing_->look.sky != sky.number() || (drawing_->fading && !sky.fading()))) {
        drawing_.reset();
    }
    const bool whole = at_once_ || lost(sky, eye, air.sun);
    if (whole && (!drawn_ || stale(sky, eye, air.sun))) {
        begin(sky, eye, air, theme);
    } else if (!drawing_ && stale(sky, eye, air.sun)) {
        begin(sky, eye, air, theme);
    }
    if (!drawing_) return;
    if (!drawing_->all_in()) {
        go_on(whole ? std::numeric_limits<std::size_t>::max() : kTriangles);
        if (!whole) return;  // softened in the next frame, or later
    }
    soften();
    look_ = drawing_->look;
    drawing_.reset();
    drawn_ = true;
}

bool CloudShadow::lost(const SkyMeshes& sky, const Vec3& eye, const Vec3& sun) const {
    return !drawn_ || sky.number() > look_.sky + 1 || angle(look_.sun, sun) > kLost * kTurnRad ||
           (eye - look_.origin).length() > kLost * kMoveM;
}

bool CloudShadow::stale(const SkyMeshes& sky, const Vec3& eye, const Vec3& sun) const {
    const double fade = fade_of(sky);
    const bool fade_kept = fade >= 1.0 ? look_.fade >= 1.0 : std::abs(fade - look_.fade) < kFadeStep;
    return look_.sky != sky.number() || !fade_kept || angle(look_.sun, sun) >= kTurnRad ||
           (eye - look_.origin).length() >= kMoveM;
}

void CloudShadow::begin(const SkyMeshes& sky, const Vec3& eye, const DeepAir& air, const Theme& theme) {
    // Its axes over the ground, along the sun's rays: a point is where its
    // ray meets the level of the eye, so that each texel is as wide on the
    // ground however high the sun (across the rays, a low sun would stretch
    // it into squares of hundreds of metres). Its centre on the eye's,
    // moved by less than a texel to fixed texels, so that the shadows do
    // not jump sideways when it is drawn again.
    const Vec3 any = std::abs(air.up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 east = cross(any, air.up).normalized();
    const Vec3 north = cross(air.up, east);
    const double rise = dot(air.sun, air.up);
    const Vec3 u = east - air.up * (dot(air.sun, east) / rise);
    const Vec3 v = north - air.up * (dot(air.sun, north) / rise);
    const double texel = kWidthM / kSide;
    const auto snap = [&](double x) { return texel * std::floor(x / texel) - x; };
    const Vec3 center = east * snap(dot(eye, u)) + north * snap(dot(eye, v));
    Drawing& drawing = drawing_.emplace();
    drawing.eye = eye;
    drawing.fading = sky.fading();
    drawing.look = {.sky = sky.number(), .fade = fade_of(sky), .sun = air.sun, .origin = eye + center,
                    .u = u / kWidthM, .v = v / kWidthM};
    // While the sky fades in, those of the last that it has not too.
    sky.for_each([&](const GpuMesh& gpu, SkyMeshes::Fade fade) { drawing.meshes.emplace_back(&gpu, fade); });
    // From the eye to clip space: by u and v over half the width,
    // the depth the same for all (none is tested).
    const double half = 0.5 * kWidthM;
    const std::array<std::array<double, 4>, 4> rows{{{u.x / half, u.y / half, u.z / half, -dot(center, u) / half},
                                                     {v.x / half, v.y / half, v.z / half, -dot(center, v) / half},
                                                     {0.0, 0.0, 0.0, 0.0},
                                                     {0.0, 0.0, 0.0, 1.0}}};
    std::array<float, 16> by_columns{};
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) by_columns[c * 4 + r] = static_cast<float>(rows[r][c]);
    }
    // The program keeps them for all the frames it is drawn over.
    const MapUniforms& s = uniforms_;
    program_.set(s.view_proj, to_matrix(by_columns));
    program_.set(s.eye_world, eye);
    program_.set(s.sea_radius, static_cast<float>(air.sea_radius));
    program_.set(s.center, center);
    program_.set(s.sun_dir, air.sun);
    program_.set(s.ceiling, kCeilingM);
    program_.set(s.back_reach, kBackM);
    SetShaderValueV(program_.shader, s.sky_look, theme.clouds.data(), SHADER_UNIFORM_VEC4,
                    static_cast<int>(kSkyLooks));
    // All lets the sun through, and nothing stands in it, until the faces
    // say otherwise.
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(frame_);
    rlViewport(0, 0, kSide, kSide);
    rlClearColor(255, 0, 0, 255);
    rlClearScreenBuffers();
    rlDisableFramebuffer();
}

void CloudShadow::go_on(std::size_t triangles) {
    Drawing& drawing = *drawing_;
    const MapUniforms& s = uniforms_;
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(frame_);
    rlViewport(0, 0, kSide, kSide);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    // First what they let through, multiplied (red); then the lowest and
    // highest of them, the most of each (green and blue).
    const std::size_t count = drawing.meshes.size();
    std::size_t left = triangles;
    for (std::size_t pass = drawing.next / count; pass < 2 && left > 0 && !drawing.all_in();
         ++pass) {
        if (pass == 0) {
            rlSetBlendFactors(RL_ZERO, RL_SRC_COLOR, RL_FUNC_ADD);
            rlColorMask(true, false, false, false);
        } else {
            rlSetBlendFactors(RL_ONE, RL_ONE, RL_MAX);
            rlColorMask(false, true, true, false);
        }
        rlSetBlendMode(RL_BLEND_CUSTOM);
        program_.use();  // raylib leaves none in use as it changes how colours blend
        program_.set(s.pass, static_cast<int>(pass));
        for (; drawing.next < (pass + 1) * count && left > 0; ++drawing.next) {
            const auto& [gpu, its_fade] = drawing.meshes[drawing.next - pass * count];
            const double share = its_fade == SkyMeshes::Fade::In    ? drawing.look.fade
                                 : its_fade == SkyMeshes::Fade::Out ? 1.0 - drawing.look.fade
                                                                    : 1.0;
            program_.set_in_use(s.depth_share, static_cast<float>(share));
            program_.set_in_use(s.offset, gpu->origin - drawing.eye);
            rlEnableVertexArray(gpu->array);
            draw_triangles(static_cast<std::size_t>(gpu->opaque), gpu->translucent);
            left -= std::min(left, static_cast<std::size_t>(gpu->translucent) / 3);
        }
        rlDisableVertexArray();
    }
    rlColorMask(true, true, true, true);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlDisableFramebuffer();
}

void CloudShadow::soften() const {
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlEnableFramebuffer(soft_frame_);
    rlViewport(0, 0, kSide, kSide);
    soften_program_.set(soften_uniforms_.sharp, kShadowSlot);
    soften_program_.set(soften_uniforms_.ceiling, static_cast<float>(kCeilingM));
    soften_program_.set(soften_uniforms_.texel_m, static_cast<float>(1.0 / (drawing_->look.u.length() * kSide)));
    bind_texture(kShadowSlot, map_, false);
    soften_program_.use();
    over_map_.draw();
    rlEnableColorBlend();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlDisableFramebuffer();
}

CloudShadow::Uniforms CloudShadow::Uniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.map = at("cloudShadow"), .center = at("shadowCenter"), .u = at("shadowU"), .v = at("shadowV"),
            .ceiling = at("shadowCeiling"), .on = at("shadowOn")};
}

void CloudShadow::set(const Program& program, const Uniforms& at, const Vec3& eye) const {
    program.set(at.on, drawn_ ? 1.0f : 0.0f);
    program.set(at.center, look_.origin - eye);
    program.set(at.u, look_.u);
    program.set(at.v, look_.v);
    program.set(at.ceiling, static_cast<float>(kCeilingM));
    program.set(at.map, kShadowSlot);
    bind_texture(kShadowSlot, drawn_ ? soft_ : 0u, false);
}

}  // namespace sphorex::viewer
