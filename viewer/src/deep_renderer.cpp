// The renderer of the deep planet: see deep_renderer.hpp and shaders/deep.*.
#include "deep_renderer.hpp"

#include "atmosphere.hpp"
#include "deep_renderer_shared.hpp"
#include "material_colors.hpp"
#include "material_textures.hpp"
#include "gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr int kByte = 0x1400;  // GL_BYTE, which rlgl does not name
constexpr double kNear = 0.05;
constexpr double kFar = 1e8;
/// Meshes sent to the GPU each frame at most: some megabytes (a view of
/// some 2500 chunks in a quarter of a second at 60 frames a second).
constexpr std::size_t kUploadsPerFrame = 160;
/// Bytes of meshes kept on the GPU past those in use.
constexpr std::size_t kKeptBytes = std::size_t{384} << 20;
/// Meshes of the sky sent to the GPU each frame at most.
constexpr std::size_t kSkyUploadsPerFrame = 48;
/// The eye's place is given to the shader's grain modulo this (m), which
/// floats hold exactly.
constexpr double kGrainWrapM = 4096.0;
/// The textures are laid by the up of a place this near (rad: some 20 km on
/// the Earth).
constexpr double kSteadyRad = 0.003;
/// How bright the far stars (assets/starmap.jpg) are drawn.
constexpr double kStarBrightness = 1.0;
/// The shafts of light are looked for this far through the air at most (m),
/// and the shadowed air dims this much more than the air's extinction alone
/// makes it (deep_rays.frag).
constexpr double kRaysReachM = 20'000.0;
constexpr double kRaysStrength = 3.0;

/// From the eye's place (it does not move: the world does) to clip space.
/// Only what is nearer than kNear is clipped by its depth: deep.frag writes
/// its own (gl_FragDepth). The depth in clip space is −kNear, whatever the
/// distance d (w), so z/w = −kNear/d: a far plane at kFar, as the usual
/// projection has, leaves z and w equal in floats once d is over a thousand
/// kilometres or so, and the faces seen from orbit fell beyond it here and
/// there, a frame at a time.
Matrix view_projection(const DeepCamera& camera, double aspect) {
    const DeepCamera::Frame f = camera.frame();
    const double t = 1.0 / std::tan(0.5 * camera.fovy);
    const std::array<std::array<double, 4>, 4> view{{{f.right.x, f.right.y, f.right.z, 0.0},
                                                      {f.up.x, f.up.y, f.up.z, 0.0},
                                                      {-f.ahead.x, -f.ahead.y, -f.ahead.z, 0.0},
                                                      {0.0, 0.0, 0.0, 1.0}}};
    const std::array<std::array<double, 4>, 4> projection{{{t / aspect, 0.0, 0.0, 0.0},
                                                            {0.0, t, 0.0, 0.0},
                                                            {0.0, 0.0, 0.0, -kNear},
                                                            {0.0, 0.0, -1.0, 0.0}}};
    std::array<float, 16> by_columns{};
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) {
            double sum = 0.0;
            for (std::size_t k = 0; k < 4; ++k) sum += projection[r][k] * view[k][c];
            by_columns[c * 4 + r] = static_cast<float>(sum);
        }
    }
    return to_matrix(by_columns);
}

/// How much it is day over an eye: 0 at night, 1 by day, between at dawn and
/// dusk (deep_daylight()).
double daylight(const DeepCamera& camera, const DeepLight& light) {
    return deep_daylight(dot(camera.eye.normalized(), light.sun));
}

/// The colours of the sky over an eye (deep_sky_colors()): blue by day,
/// red towards the sun as it sets, grey under clouds, dark by night, black
/// from high up, its blue thinning out over `sky_scale_m`.
SkyColors sky_over(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, double sky_scale_m) {
    const double height = camera.eye.length() - world.terrain().sea_radius();
    const double air = std::exp(-std::max(0.0, height) / sky_scale_m);
    const SkyColors sky = deep_sky_colors(dot(camera.eye.normalized(), light.sun), light.overcast);
    return {sky.zenith * air, sky.horizon * air, sky.glow * air};
}

/// The sine of the horizon's height of the sea's ball seen from the eye:
/// under the level by the angle whose cosine is sea / radius.
double horizon_height(const DeepWorld& world, const DeepCamera& camera) {
    const double sea = world.terrain().sea_radius();
    const double radius = camera.eye.length();
    const double over_sea = radius - sea;
    return over_sea > 0.0 ? -std::sqrt(over_sea * (radius + sea)) / radius : 0.0;
}

}  // namespace

DeepRenderer::DeepRenderer(const DeepView& view)
    : view_(view),
      residency_({.uploads_per_frame = kUploadsPerFrame, .kept_bytes = kKeptBytes, .slack_bytes = kKeptBytes / 16},
                 [this](const ChunkKey& key, const ChunkMesh& mesh) { return upload(key, mesh); },
                 [this](const ChunkKey& key) {
                     const auto it = meshes_.find(key);
                     release(it->second);
                     meshes_.erase(it);
                 }) {
    // The fragments' programs start with the air's code (deep_air.glsl),
    // and those that light by the sun with its shadows' (deep_shadows.glsl).
    const std::string air = std::string("#version 330\n") + shaders::deep_air_glsl;
    const std::string lit = air + shaders::deep_shadows_glsl;
    load_program(lit);
    load_rays(lit);
    load_terrain_shadows();
    load_cloud_shadows();
    load_background(air);
    load_blur();
    sky_array_ = rlLoadVertexArray();
}

/// The program that draws the chunks and the clouds, and its uniforms.
void DeepRenderer::load_program(const std::string& lit) {
    program_.load(shaders::deep_vert, (lit + shaders::deep_frag).c_str());
    air_uniforms_ = AirUniforms::of(program_);
    const auto at = [this](const char* name) { return program_.location(name); };
    Uniforms& u = uniforms_;
    u.view_proj = at("viewProj");
    u.offset = at("offset");
    u.eye_world = at("eyeWorld");
    u.sea_radius = at("seaRadius");
    u.mode = at("mode");
    u.sky = at("skyColor");
    u.log_far = at("logFar");
    u.underwater = at("underwater");
    u.water_color = at("waterColor");
    u.water_sigma = at("waterSigma");
    u.fresh_sigma = at("freshSigma");
    u.screen = at("screenSize");
    u.opaque_depth = at("opaqueDepth");
    u.eye_grain = at("eyeGrain");
    u.material_colors = at("materialColors");
    u.sky_look = at("skyLook");
    u.haze = at("haze");
    u.ground_cell = at("groundCell");
    u.ground_over = at("groundOver");
    u.cell_m = at("cellM");
    u.depth_share = at("depthShare");
    u.textured = at("textured");
    u.eye_foot = at("eyeFoot");
    u.eye_tall = at("eyeTall");
    u.steady_up = at("steadyUp");
    u.foot_scale = at("footScale");
    // Always a slot of its own, textures or not: two samplers of different
    // types may not look at the same one.
    program_.set_sampler("materialTextures", deep_render::kMaterialSlot);
    // Asked for at the start, they are there from the first frame.
    if (view_.textures) load_textures(make_material_textures());
    lit_uniforms_ = LitUniforms::of(program_);
}

void DeepRenderer::set_view(const DeepView& view) {
    view_ = view;
    if (view_.textures && material_textures_ == 0 && !making_textures_) {
        making_textures_ = std::make_unique<Background<std::vector<std::uint8_t>>>(
            [](ProgressSpan) { return make_material_textures(); });
    }
}

void DeepRenderer::load_textures(const std::vector<std::uint8_t>& texels) {
    material_textures_ =
        load_texture_array(kTextureSize, static_cast<int>(terrain::kDeepMaterialCount), texels.data());
}

void DeepRenderer::take_textures() {
    if (!making_textures_ || !making_textures_->done()) return;
    const auto made = std::move(making_textures_);
    load_textures(made->take());
}

/// The program of the shafts of light through the air (deep_rays.frag).
void DeepRenderer::load_rays(const std::string& lit) {
    rays_program_.load(shaders::deep_sky_vert, (lit + shaders::deep_rays_frag).c_str());
    rays_air_uniforms_ = AirUniforms::of(rays_program_);
    rays_lit_uniforms_ = LitUniforms::of(rays_program_);
    const auto rays_at = [this](const char* name) { return rays_program_.location(name); };
    rays_uniforms_ = {.opaque_depth = rays_at("opaqueDepth"), .cam_right = rays_at("camRight"),
                      .cam_up = rays_at("camUp"), .cam_ahead = rays_at("camAhead"), .tan_half = rays_at("tanHalf"),
                      .aspect = rays_at("aspect"), .log_far = rays_at("logFar"), .risen = rays_at("risen"), .clear_sky = rays_at("clearSky"),
                      .reach = rays_at("reach"), .strength = rays_at("strength")};
    rays_up_program_.load(shaders::deep_sky_vert, shaders::deep_rays_up_frag);
    rays_up_rays_ = rays_up_program_.location("rays");
    rays_up_depth_ = rays_up_program_.location("opaqueDepth");
}


/// The program of the background: the sky, the far stars, the sun and the
/// moon.
void DeepRenderer::load_background(const std::string& air) {
    back_program_.load(shaders::deep_sky_vert, (air + shaders::deep_background_frag).c_str());
    back_air_uniforms_ = AirUniforms::of(back_program_);
    const auto back_at = [this](const char* name) { return back_program_.location(name); };
    BackUniforms& w = back_uniforms_;
    w.opaque_depth = back_at("opaqueDepth");
    w.cam_right = back_at("camRight");
    w.cam_up = back_at("camUp");
    w.cam_ahead = back_at("camAhead");
    w.tan_half = back_at("tanHalf");
    w.aspect = back_at("aspect");
    w.pixel = back_at("pixel");
    w.sun_angle = back_at("sunAngle");
    w.star_map = back_at("starMap");
    w.stars = back_at("stars");
    w.star_axes = back_at("starAxes");
    w.moon_dir = back_at("moonDir");
    w.moon_at = back_at("moonAt");
    w.moon_axes = back_at("moonAxes");
    w.moon_albedo = back_at("moonAlbedo");
}

/// The program of the blur of what is far.
void DeepRenderer::load_blur() {
    blur_program_.load(shaders::deep_sky_vert, shaders::deep_blur_frag);
    const auto at = [this](const char* name) { return blur_program_.location(name); };
    blur_uniforms_ = {.picture = at("picture"), .seen = at("seen"), .direction = at("direction"),
                      .log_far = at("logFar"), .blur_m = at("blurM"), .most_px = at("mostPx"), .zoom = at("zoom"),
                      .reach = at("reach"), .sigmas = at("sigmas"), .making = at("making")};
}

DeepRenderer::~DeepRenderer() {
    for (const auto& [key, mesh] : meshes_) release(mesh);
    for (const auto& [key, sky] : sky_meshes_) release(sky.gpu);
    if (sky_array_ != 0) rlUnloadVertexArray(sky_array_);
    shadow_program_.unload();
    blur_program_.unload();
    rays_up_program_.unload();
    rays_program_.unload();
    depth_program_.unload();
    if (terrain_frame_ != 0) rlUnloadFramebuffer(terrain_frame_);  // with its depths
    else if (terrain_map_ != 0) rlUnloadTexture(terrain_map_);
    if (terrain_aside_frame_ != 0) rlUnloadFramebuffer(terrain_aside_frame_);
    else if (terrain_aside_ != 0) rlUnloadTexture(terrain_aside_);
    if (shadow_frame_ != 0) rlUnloadFramebuffer(shadow_frame_);
    if (shadow_map_ != 0) rlUnloadTexture(shadow_map_);
    back_program_.unload();
    if (stars_ != 0) rlUnloadTexture(stars_);
    unload_texture(material_textures_);
    release_falling();
    resize(0, 0);
    program_.unload();
}

void DeepRenderer::release_falling() {
    GpuMesh falling;
    falling.array = falling_array_;
    falling.vertices = falling_buffer_;
    release(falling);
}

void DeepRenderer::release(const GpuMesh& mesh) {
    if (mesh.in_arena) {
        arena_.free(mesh.place);
        return;
    }
    if (mesh.array == 0) return;
    rlUnloadVertexArray(mesh.array);
    rlUnloadVertexBuffer(mesh.vertices);
    rlUnloadVertexBuffer(mesh.indices);
}

DeepRenderer::GpuMesh DeepRenderer::to_gpu(const ChunkMesh& mesh, std::size_t* bytes) {
    GpuMesh gpu;
    *bytes = 0;
    gpu.origin = mesh.origin;
    gpu.ground_over = mesh.ground_over_m;
    gpu.opaque = static_cast<int>(mesh.opaque.size());
    gpu.translucent = static_cast<int>(mesh.translucent.size());
    gpu.opaque_caps = mesh.opaque_caps;
    gpu.opaque_walls = mesh.opaque_walls;
    gpu.translucent_caps = mesh.translucent_caps;
    if (!mesh.empty()) {
        constexpr int stride = sizeof(ChunkVertex);
        gpu.array = rlLoadVertexArray();
        rlEnableVertexArray(gpu.array);
        gpu.vertices = rlLoadVertexBuffer(mesh.vertices.data(), static_cast<int>(mesh.vertices.size()) * stride, false);
        rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, 0);
        rlSetVertexAttribute(1, 3, kByte, true, stride, 12);
        rlSetVertexAttribute(2, 1, RL_UNSIGNED_BYTE, false, stride, 15);
        for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
        // The opaque faces' indices, then the translucent ones', in one
        // buffer, sent as they are: not joined first.
        const std::size_t opaque_bytes = mesh.opaque.size() * sizeof(std::uint32_t);
        const std::size_t translucent_bytes = mesh.translucent.size() * sizeof(std::uint32_t);
        gpu.indices = rlLoadVertexBufferElement(nullptr, static_cast<int>(opaque_bytes + translucent_bytes), false);
        if (opaque_bytes > 0) {
            rlUpdateVertexBufferElements(gpu.indices, mesh.opaque.data(), static_cast<int>(opaque_bytes), 0);
        }
        if (translucent_bytes > 0) {
            rlUpdateVertexBufferElements(gpu.indices, mesh.translucent.data(), static_cast<int>(translucent_bytes),
                                         static_cast<int>(opaque_bytes));
        }
        rlDisableVertexArray();
        *bytes = mesh.vertices.size() * sizeof(ChunkVertex) + opaque_bytes + translucent_bytes;
        // Measured where it was meshed (build_chunk_mesh()).
        gpu.reach = mesh.reach_m;
        gpu.lowest = mesh.lowest_m;
        gpu.highest = mesh.highest_m;
    }
    return gpu;
}

void DeepRenderer::Facing::add(std::size_t first, int count) noexcept {
    if (count <= 0) return;
    if (size > 0) {
        Range& last = ranges[static_cast<std::size_t>(size - 1)];
        if (last.first + static_cast<std::size_t>(last.count) == first) {
            last.count += count;
            return;
        }
    }
    {
        ranges[static_cast<std::size_t>(size++)] = {first, count};
    }
}

int DeepRenderer::Facing::count() const noexcept {
    int n = 0;
    for (int i = 0; i < size; ++i) n += ranges[static_cast<std::size_t>(i)].count;
    return n;
}

DeepRenderer::Facing DeepRenderer::facing(const GpuMesh& mesh, bool translucent, const Vec3& eye) {
    const std::size_t first = translucent ? static_cast<std::size_t>(mesh.opaque) : 0;
    const int count = translucent ? mesh.translucent : mesh.opaque;
    const ChunkMesh::Caps& caps = translucent ? mesh.translucent_caps : mesh.opaque_caps;
    const auto over = static_cast<int>(caps.over), under = static_cast<int>(caps.under);
    if (count == 0) return {};
    // A face of normal n at a point a faces the eye if (eye − a)·n > 0. A
    // cap over a cell leans from the up at a, â, by an angle of sine s at
    // most, so that (eye − a)·n ≤ (|eye| − |a|)·cos + |eye − a|·s: none
    // faces an eye under them all by more than that. One under a cell leans
    // so from −â, and eye·â ≥ |eye| cos(the angle from the eye to the mesh
    // seen from the planet's centre, at most).
    const double far = (mesh.origin - eye).length() + mesh.reach;
    const double eye_radius = eye.length();
    const double cosine = std::sqrt(std::max(0.0, 1.0 - caps.tilt * caps.tilt));
    const bool none_over = over > 0 && (mesh.lowest - eye_radius) * cosine > far * caps.tilt;
    bool none_under = false;
    if (under > 0 && !none_over) {
        const double origin = mesh.origin.length();
        const double apart = std::atan2(cross(eye, mesh.origin).length(), dot(eye, mesh.origin)) +
                             (origin > mesh.reach ? std::asin(mesh.reach / origin) : std::numbers::pi);
        const double least_up = eye_radius * std::cos(std::min(apart, std::numbers::pi));
        none_under = (least_up - mesh.highest) * cosine > far * caps.tilt;
    }
    // Over, under, the walls (ChunkMesh's order).
    Facing out;
    if (!none_over) out.add(first, over);
    if (!none_under) out.add(first + static_cast<std::size_t>(over), under);
    std::size_t at = first + static_cast<std::size_t>(over + under);
    if (translucent) {
        out.add(at, count - over - under);
        return out;
    }
    const unsigned away = walls_facing_away(mesh.opaque_walls, mesh.origin, mesh.reach, eye);
    for (std::size_t k = 0; k < mesh.opaque_walls.size(); ++k) {
        const std::size_t n = mesh.opaque_walls[k].count;
        if ((away >> k & 1u) == 0) out.add(at, static_cast<int>(n));
        at += n;
    }
    return out;
}

std::size_t DeepRenderer::upload(const ChunkKey& key, const ChunkMesh& mesh) {
    // As to_gpu(), into the arena.
    GpuMesh gpu;
    gpu.origin = mesh.origin;
    gpu.ground_over = mesh.ground_over_m;
    gpu.opaque = static_cast<int>(mesh.opaque.size());
    gpu.translucent = static_cast<int>(mesh.translucent.size());
    gpu.opaque_caps = mesh.opaque_caps;
    gpu.opaque_walls = mesh.opaque_walls;
    gpu.translucent_caps = mesh.translucent_caps;
    std::size_t bytes = 0;
    if (!mesh.empty()) {
        gpu.place = arena_.put(mesh);
        gpu.in_arena = true;
        gpu.array = arena_.array();
        bytes = gpu.place.vertices * sizeof(ChunkVertex) + gpu.place.indices * sizeof(std::uint32_t);
        gpu.reach = mesh.reach_m;
        gpu.lowest = mesh.lowest_m;
        gpu.highest = mesh.highest_m;
    }
    gpu.serial = ++uploads_;
    const auto found = meshes_.find(key);
    if (found != meshes_.end()) {
        release(found->second);
        found->second = gpu;
    } else {
        meshes_.emplace(key, gpu);
    }
    return bytes;
}

void DeepRenderer::set_sky(std::vector<std::shared_ptr<const ChunkMesh>> meshes) {
    sky_next_ = std::move(meshes);
    sky_pending_ = true;
    const double now = GetTime();
    if (sky_came_ >= 0.0) sky_interval_ = now - sky_came_;
    sky_came_ = now;
}

std::size_t DeepRenderer::sky_waiting() const noexcept {
    if (!sky_pending_) return 0;
    std::size_t n = 0;
    for (const auto& mesh : sky_next_) n += sky_meshes_.contains(mesh.get()) ? 0u : 1u;
    return n;
}

double DeepRenderer::sky_fade() const {
    if (sky_fade_seconds_ <= 0.0) return 1.0;
    return std::clamp((GetTime() - sky_fade_from_) / sky_fade_seconds_, 0.0, 1.0);
}

void DeepRenderer::release_unused_sky() {
    std::unordered_set<const ChunkMesh*> kept;
    for (const auto& mesh : sky_drawn_) kept.insert(mesh.get());
    for (const auto& mesh : sky_going_) kept.insert(mesh.get());
    for (auto it = sky_meshes_.begin(); it != sky_meshes_.end();) {
        if (kept.contains(it->first)) {
            ++it;
        } else {
            release(it->second.gpu);
            it = sky_meshes_.erase(it);
        }
    }
}

void DeepRenderer::sync_sky() {
    if ((!sky_going_.empty() || !sky_coming_.empty()) && sky_fade() >= 1.0) {
        sky_going_.clear();
        sky_coming_.clear();
        release_unused_sky();
    }
    if (!sky_pending_) return;
    std::size_t sent = 0;
    for (const auto& mesh : sky_next_) {
        if (sky_meshes_.contains(mesh.get())) continue;
        if (sent == kSkyUploadsPerFrame) return;  // the rest in the next frames
        std::size_t bytes = 0;
        sky_meshes_.emplace(mesh.get(), SkyMesh{mesh, to_gpu(*mesh, &bytes)});
        ++sent;
    }
    // All are there, and the last sky has faded in: this one is drawn from
    // now on, fading in (but the first, at once).
    if (!sky_going_.empty() || !sky_coming_.empty()) return;
    const bool first = sky_number_ == 0;
    std::unordered_set<const ChunkMesh*> next;
    for (const auto& mesh : sky_next_) next.insert(mesh.get());
    std::unordered_set<const ChunkMesh*> last;
    for (const auto& mesh : sky_drawn_) {
        last.insert(mesh.get());
        if (!first && !next.contains(mesh.get())) sky_going_.push_back(mesh);
    }
    if (!first) {
        for (const auto& mesh : sky_next_) {
            if (!last.contains(mesh.get())) sky_coming_.insert(mesh.get());
        }
    }
    sky_fade_from_ = GetTime();
    sky_fade_seconds_ = std::clamp(sky_interval_, kSkyFadeLeast, kSkyFadeMost);
    sky_drawn_ = std::move(sky_next_);
    sky_next_.clear();
    sky_pending_ = false;
    ++sky_number_;
    release_unused_sky();
}

void DeepRenderer::sync(DeepWorld& world) {
    arena_.end_frame();  // the last frame's commands are all given
    terrain::ChunkStore& store = world.store();
    // What casts shadows from out of the view, after what stands in it.
    std::vector<ChunkKey> beside(world.backdrop());
    beside.insert(beside.end(), world.casters().begin(), world.casters().end());
    residency_.sync(store.take_ready(), world.picked(), beside, world.drawn(),
                    [&](std::span<const ChunkKey> keys) { return store.find_meshes(keys); });
}

void DeepRenderer::resize(int width, int height) {
    if (scene_ != 0) {
        rlUnloadFramebuffer(scene_);
        rlUnloadFramebuffer(water_);
        rlUnloadFramebuffer(seen_frame_);
        rlUnloadTexture(color_);
        rlUnloadTexture(depth_);
        rlUnloadTexture(seen_);
        scene_ = water_ = seen_frame_ = color_ = depth_ = seen_ = 0;
    }
    if (blur_frame_ != 0) {
        rlUnloadFramebuffer(blur_frame_);
        rlUnloadTexture(blur_color_);
        rlUnloadFramebuffer(sigma_frame_);
        rlUnloadTexture(sigma_);
        blur_frame_ = blur_color_ = sigma_frame_ = sigma_ = 0;
    }
    if (rays_frame_ != 0) {
        rlUnloadFramebuffer(rays_frame_);
        rlUnloadTexture(rays_color_);
        rays_frame_ = rays_color_ = 0;
    }
    width_ = width;
    height_ = height;
    if (width <= 0 || height <= 0) return;
    color_ = rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    depth_ = rlLoadTextureDepth(width, height, false);
    scene_ = rlLoadFramebuffer();
    rlFramebufferAttach(scene_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(scene_, depth_, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    // The distances, beside the colours: deep.frag writes both.
    seen_ = rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R16, 1);
    rlFramebufferAttach(scene_, seen_, RL_ATTACHMENT_COLOR_CHANNEL1, RL_ATTACHMENT_TEXTURE2D, 0);
    rlEnableFramebuffer(scene_);
    rlActiveDrawBuffers(2);
    seen_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(seen_frame_, seen_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    water_ = rlLoadFramebuffer();
    rlFramebufferAttach(water_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(scene_) || !rlFramebufferComplete(water_) || !rlFramebufferComplete(seen_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffers are not complete");
    }
    blur_color_ = rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    blur_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(blur_frame_, blur_color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    sigma_ = rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R16, 1);
    sigma_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(sigma_frame_, sigma_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(blur_frame_) || !rlFramebufferComplete(sigma_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffers of the blur are not complete");
        rlUnloadFramebuffer(blur_frame_);
        rlUnloadTexture(blur_color_);
        rlUnloadFramebuffer(sigma_frame_);
        rlUnloadTexture(sigma_);
        blur_frame_ = blur_color_ = sigma_frame_ = sigma_ = 0;
    }
    // Each pixel of the shafts' for two by two of the window's.
    rays_color_ = rlLoadTexture(nullptr, (width + 1) / 2, (height + 1) / 2, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
    rays_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(rays_frame_, rays_color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(rays_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffer of the shafts of light is not complete");
        rlUnloadFramebuffer(rays_frame_);
        rlUnloadTexture(rays_color_);
        rays_frame_ = rays_color_ = 0;
    }
    rlDisableFramebuffer();
}

std::size_t DeepRenderer::draw(const GpuMesh& mesh, const Facing& faces) {
    static_assert(std::tuple_size_v<decltype(Facing::ranges)> <= kMostRanges);
    std::array<std::size_t, kMostRanges> firsts{};
    std::array<int, kMostRanges> counts{};
    const auto n = static_cast<std::size_t>(faces.size);
    std::size_t triangles = 0;
    for (std::size_t i = 0; i < n; ++i) {
        firsts[i] = mesh.place.index + faces.ranges[i].first;
        counts[i] = faces.ranges[i].count;
        triangles += static_cast<std::size_t>(counts[i] / 3);
    }
    // In one call: the driver's work is mostly for each.
    if (n == 1) {
        draw_triangles(firsts[0], counts[0], mesh.base_vertex());
    } else if (n > 1) {
        draw_triangle_ranges(std::span(firsts).first(n), std::span(counts).first(n), mesh.base_vertex());
    }
    triangles_drawn_ += triangles;
    return triangles;
}

bool DeepRenderer::in_view(const Vec3& centre, double radius) const {
    return std::all_of(view_sides_.begin(), view_sides_.end(),
                       [&](const Vec3& side) { return dot(centre, side) >= -radius; });
}

void DeepRenderer::pick_in_view(const DeepWorld& world, const DeepCamera& camera) {
    // Inside the view, a point's sideways part over its part ahead is within
    // the tangent of half the window's angle that way.
    const DeepCamera::Frame f = camera.frame();
    const double high = std::tan(0.5 * camera.fovy);
    const double wide = high * static_cast<double>(width_) / height_;
    view_sides_ = {(f.ahead * wide - f.right).normalized(), (f.ahead * wide + f.right).normalized(),
                   (f.ahead * high - f.up).normalized(), (f.ahead * high + f.up).normalized()};
    // Those picked in the margin around the window, for turning, are on the
    // GPU but not drawn.
    in_view_.clear();
    for (const ChunkKey& key : world.drawn()) {
        const auto found = meshes_.find(key);
        if (found == meshes_.end() || found->second.array == 0) continue;
        const GpuMesh& mesh = found->second;
        if (in_view(mesh.origin - camera.eye, mesh.reach)) in_view_.push_back({key.level, &mesh});
    }
}

void DeepRenderer::draw_pass(const DeepWorld& world, const DeepCamera& camera, bool water) {
    const Uniforms& u = uniforms_;
    program_.use();
    // In a list, each chunk's offset and cells are its own (MeshArena::Chunk),
    // and the uniforms 0.
    const bool list = arena_.lists();
    if (list) {
        program_.set_in_use(u.offset, Vec3{});
        program_.set_in_use(u.ground_over, 0.0f);
        program_.set_in_use(u.cell_m, 0.0f);
    }
    int level = -1;  // that of the cells set last
    float cell_m = 0.0f;
    for (const InView& chunk : in_view_) {
        const GpuMesh& mesh = *chunk.mesh;
        // The water from both sides; of the ground, the faces that may face the eye.
        Facing faces;
        if (water) {
            faces.add(static_cast<std::size_t>(mesh.opaque), mesh.translucent);
        } else {
            faces = facing(mesh, false, camera.eye);
        }
        if (faces.count() == 0) continue;
        // The nearest first: the levels change seldom from one to the next.
        const bool new_level = !water && chunk.level != level;
        if (new_level) {
            level = chunk.level;
            cell_m = static_cast<float>(std::ldexp(world.ball().shell_thickness(), level));
        }
        if (list) {
            add_to_list(mesh, faces, camera, water ? 0.0f : cell_m);
            continue;
        }
        program_.set_in_use(u.offset, mesh.origin - camera.eye);
        if (!water) {
            program_.set_in_use(u.ground_over, static_cast<float>(mesh.ground_over));
            if (new_level) program_.set_in_use(u.cell_m, cell_m);
        }
        rlEnableVertexArray(mesh.array);
        draw(mesh, faces);
    }
    if (list) {
        rlEnableVertexArray(arena_.array());
        arena_.draw_list();
    }
    rlDisableVertexArray();
    program_.set(u.cell_m, 0.0f);  // for what is drawn next
}

void DeepRenderer::add_to_list(const GpuMesh& mesh, const Facing& faces, const DeepCamera& camera, float cell_m) {
    const Vec3 offset = mesh.origin - camera.eye;
    arena_.add_chunk({.offset = {static_cast<float>(offset.x), static_cast<float>(offset.y),
                                 static_cast<float>(offset.z)},
                      .cell_m = cell_m,
                      .ground_over = static_cast<float>(mesh.ground_over)});
    for (std::size_t i = 0; i < static_cast<std::size_t>(faces.size); ++i) {
        arena_.add_range(mesh.place, faces.ranges[i].first, faces.ranges[i].count);
        triangles_drawn_ += static_cast<std::size_t>(faces.ranges[i].count / 3);
    }
}

void DeepRenderer::draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater,
                        bool on_surface) {
    const int width = GetRenderWidth();
    const int height = GetRenderHeight();
    if (width != width_ || height != height_) resize(width, height);
    if (scene_ == 0) return;
    rlDrawRenderBatchActive();
    triangles_drawn_ = 0;

    sync_sky();
    const SkyColors colors = sky_over(world, camera, light, view_.sky_scale_m);
    const Vec3 sky = colors.horizon;  // what the far fades into most
    const double sea = world.terrain().sea_radius();
    air_ = {.sun = light.sun, .up = camera.eye.normalized(), .horizon = horizon_height(world, camera),
            .colors = colors, .eye_height = camera.eye.length() - sea, .sea_radius = sea};
    gpu_shadows_.begin();
    draw_cloud_shadow(camera);
    draw_terrain_shadow(world, camera);
    gpu_shadows_.end();
    const auto dim = static_cast<float>(0.3 + 0.6 * daylight(camera, light));
    const Vector4 under{kWaterColor.x * dim, kWaterColor.y * dim, kWaterColor.z * dim,
                        underwater ? static_cast<float>(air_.eye_height > 1.0 ? view_.fresh_sigma : view_.water_sigma) : 0.0f};
    clear(underwater ? Vec3{under.x, under.y, under.z} : light.haze_sigma > 0.0 ? light.haze_color : sky);
    if ((air_.up - steady_up_).length() > kSteadyRad) steady_up_ = air_.up;
    set_frame(world, camera, light, sky, under);
    pick_in_view(world, camera);
    gpu_ground_.begin();
    draw_ground(world, camera);
    gpu_ground_.end();
    gpu_rest_.begin();
    if (!underwater && light.haze_sigma <= 0.0) draw_background(camera, light);
    draw_water(world, camera);
    if (!underwater && light.haze_sigma <= 0.0) draw_rays(camera, light);
    draw_sky(world, camera);
    draw_falling(light);
    if (on_surface) draw_blur(camera);
    present();
    gpu_rest_.end();
}

void DeepRenderer::clear(const Vec3& color) const {
    rlEnableFramebuffer(scene_);
    rlViewport(0, 0, width_, height_);
    const auto byte = [](double v) { return static_cast<unsigned char>(std::clamp(v, 0.0, 1.0) * 255.0 + 0.5); };
    rlClearColor(byte(color.x), byte(color.y), byte(color.z), 255);
    rlEnableDepthMask();
    rlClearScreenBuffers();
    // Where nothing is drawn, the sky: the farthest.
    rlEnableFramebuffer(seen_frame_);
    rlClearColor(255, 255, 255, 255);
    rlClearScreenBuffers();
    rlEnableFramebuffer(scene_);
}

void DeepRenderer::set_frame(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light,
                             const Vec3& sky, const Vector4& under) const {
    const Uniforms& u = uniforms_;
    const auto wrap = [](double v) { return v - kGrainWrapM * std::floor(v / kGrainWrapM); };
    program_.use();
    program_.set(u.view_proj, view_projection(camera, static_cast<double>(width_) / height_));
    program_.set(u.eye_world, camera.eye);
    program_.set(u.eye_grain, Vec3{wrap(camera.eye.x), wrap(camera.eye.y), wrap(camera.eye.z)});
    const double sea = world.terrain().sea_radius();
    program_.set(u.sea_radius, static_cast<float>(sea));
    // Where the textures of the walls are fixed: in doubles, as the eye's place.
    const double from_centre = camera.eye.length();
    const Vec3 foot = camera.eye * (sea / from_centre);
    program_.set(u.eye_foot, Vec3{wrap(foot.x), wrap(foot.y), wrap(foot.z)});
    program_.set(u.eye_tall, wrap(from_centre - sea));
    program_.set(u.steady_up, steady_up_);
    program_.set(u.foot_scale, sea / from_centre);
    set_air(program_, air_uniforms_);
    set_shadows(program_, lit_uniforms_, camera, light);
    program_.set(u.haze, Vector4{static_cast<float>(light.haze_color.x), static_cast<float>(light.haze_color.y),
                                 static_cast<float>(light.haze_color.z), static_cast<float>(light.haze_sigma)});
    program_.set(u.sky, sky);
    program_.set(u.log_far, static_cast<float>(std::log2(1.0 + kFar)));
    program_.set(u.underwater, under);
    program_.set(u.water_color, kWaterColor);
    program_.set(u.material_colors, std::span<const Vector3>(kMaterialColors));
    SetShaderValueV(program_.shader, u.sky_look, deep_render::kSkyLook.data(), SHADER_UNIFORM_VEC4, deep_render::kSkyLooks);
    program_.set(u.water_sigma, static_cast<float>(view_.water_sigma));
    program_.set(u.fresh_sigma, static_cast<float>(view_.fresh_sigma));
    program_.set(u.screen, Vector2{static_cast<float>(width_), static_cast<float>(height_)});
}

void DeepRenderer::draw_ground(const DeepWorld& world, const DeepCamera& camera) {
    program_.set(uniforms_.mode, 0);
    take_textures();
    const bool textured = view_.textures && material_textures_ != 0;
    program_.set(uniforms_.textured, textured ? 1 : 0);
    bind_texture_array(deep_render::kMaterialSlot, textured ? material_textures_ : 0);
    rlEnableDepthTest();
    rlEnableBackfaceCulling();
    rlDisableColorBlend();
    draw_pass(world, camera, false);
    bind_texture_array(deep_render::kMaterialSlot, 0);
}

void DeepRenderer::draw_water(const DeepWorld& world, const DeepCamera& camera) {
    // Its own framebuffer, with the same colours, reads the depths of the
    // scene's.
    rlEnableFramebuffer(water_);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    program_.set(uniforms_.opaque_depth, 1);
    program_.set(uniforms_.mode, 1);
    draw_pass(world, camera, true);
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
}

void DeepRenderer::draw_sky(const DeepWorld& world, const DeepCamera& camera) {
    sky_triangles_ = 0;
    if (sky_drawn_.empty()) return;
    // Over the scene's depths without writing them, the farthest chunks
    // first so that the nearer blend over them; only the faces towards the
    // eye, so that each cloud is its skin.
    rlEnableFramebuffer(scene_);
    rlEnableDepthTest();
    rlDisableDepthMask();
    rlEnableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    program_.use();
    program_.set(uniforms_.mode, 2);
    // Tested against the ground as near as a cell of it: far off its cells
    // are kilometres thick, their tops over the far clouds' layer.
    program_.set(uniforms_.ground_cell, static_cast<float>(world.cell_per_metre(camera, height_)));
    // Those in the view only (pick_in_view()'s planes), widened by each
    // one's reach.
    // While a sky fades in, those of the last that it has not too.
    enum class Fade { None, In, Out };
    struct Drawn {
        double distance = 0.0;
        const GpuMesh* gpu = nullptr;
        Fade fade = Fade::None;
    };
    std::vector<Drawn> order;
    order.reserve(sky_drawn_.size() + sky_going_.size());
    const auto add = [&](const std::shared_ptr<const ChunkMesh>& mesh, Fade fade) {
        const GpuMesh& gpu = sky_meshes_.at(mesh.get()).gpu;
        if (gpu.array == 0 || gpu.translucent == 0) return;
        const Vec3 to = gpu.origin - camera.eye;
        if (!in_view(to, gpu.reach)) return;
        order.push_back({to.length(), &gpu, fade});
    };
    for (const auto& mesh : sky_drawn_) add(mesh, sky_coming_.contains(mesh.get()) ? Fade::In : Fade::None);
    for (const auto& mesh : sky_going_) add(mesh, Fade::Out);
    std::sort(order.begin(), order.end(), [](const Drawn& a, const Drawn& b) { return a.distance > b.distance; });
    const auto fade = static_cast<float>(sky_fade());
    Fade set = Fade::None;
    program_.set_in_use(uniforms_.depth_share, 1.0f);
    for (const auto& [distance, gpu, its_fade] : order) {
        const Facing faces = facing(*gpu, true, camera.eye);
        if (faces.count() == 0) continue;
        if (its_fade != set) {
            program_.set_in_use(uniforms_.depth_share, its_fade == Fade::In    ? fade
                                                       : its_fade == Fade::Out ? 1.0f - fade
                                                                               : 1.0f);
            set = its_fade;
        }
        program_.set_in_use(uniforms_.offset, gpu->origin - camera.eye);
        rlEnableVertexArray(gpu->array);
        sky_triangles_ += draw(*gpu, faces);
    }
    rlDisableVertexArray();
    rlEnableDepthMask();
}


void DeepRenderer::draw_rays(const DeepCamera& camera, const DeepLight& light) {
    const double rise = dot(air_.sun, air_.up);
    const double risen = std::clamp((rise + 0.01) / 0.03, 0.0, 1.0);
    const double sun = risen * risen * (3.0 - 2.0 * risen);
    if (sky_array_ == 0 || rays_frame_ == 0 || sun <= 0.0) return;
    const RaysUniforms& r = rays_uniforms_;
    const DeepCamera::Frame f = camera.frame();
    rays_program_.use();
    set_air(rays_program_, rays_air_uniforms_);
    set_shadows(rays_program_, rays_lit_uniforms_, camera, light);
    rays_program_.set(r.cam_right, f.right);
    rays_program_.set(r.cam_up, f.up);
    rays_program_.set(r.cam_ahead, f.ahead);
    rays_program_.set(r.tan_half, std::tan(0.5 * camera.fovy));
    rays_program_.set(r.aspect, static_cast<double>(width_) / height_);
    rays_program_.set(r.log_far, std::log2(1.0 + kFar));
    rays_program_.set(r.risen, sun);
    rays_program_.set(r.clear_sky, 1.0 - std::clamp(light.overcast, 0.0, 1.0));
    rays_program_.set(r.reach, kRaysReachM);
    rays_program_.set(r.strength, kRaysStrength);
    rays_program_.set(r.opaque_depth, 1);

    // At half the window's size, each pixel written whole...
    rlEnableFramebuffer(rays_frame_);
    rlViewport(0, 0, (width_ + 1) / 2, (height_ + 1) / 2);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    rays_program_.use();
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();

    // ...then over what is drawn, in the framebuffer without the depths
    // they read: their light added, what is there dimmed by their alpha.
    // (raylib leaves no program nor vertices in use as it changes how
    // colours blend: they are taken after.)
    rlEnableFramebuffer(water_);
    rlViewport(0, 0, width_, height_);
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY);
    rlActiveTextureSlot(3);
    rlEnableTexture(rays_color_);
    rays_up_program_.use();
    rays_up_program_.set(rays_up_rays_, 3);
    rays_up_program_.set(rays_up_depth_, 1);
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    rlActiveTextureSlot(3);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    program_.use();
}

DeepRenderer::AirUniforms DeepRenderer::AirUniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.sun_dir = at("sunDir"), .eye_up = at("eyeUp"), .horizon = at("horizon"),
            .zenith = at("zenithColor"), .horizon_color = at("horizonColor"), .glow = at("glowColor"),
            .eye_height = at("eyeHeight"), .sigma = at("airSigma"), .scale = at("airScale"), .radius = at("airRadius")};
}

void DeepRenderer::set_air(const Program& program, const AirUniforms& at) const {
    program.set(at.sun_dir, air_.sun);
    program.set(at.eye_up, air_.up);
    program.set(at.horizon, air_.horizon);
    program.set(at.zenith, air_.colors.zenith);
    program.set(at.horizon_color, air_.colors.horizon);
    program.set(at.glow, air_.colors.glow);
    program.set(at.eye_height, air_.eye_height);
    program.set(at.sigma, 1.0 / view_.air_m);  // the air's extinction at the sea's level, mean of the colours
    program.set(at.scale, view_.air_scale_m);
    program.set(at.radius, air_.sea_radius);
}

bool DeepRenderer::load_stars(const char* path) {
    if (!FileExists(path)) return false;
    Texture2D stars = LoadTexture(path);
    if (stars.id == 0) return false;
    GenTextureMipmaps(&stars);
    SetTextureFilter(stars, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(stars, TEXTURE_WRAP_REPEAT);
    if (stars_ != 0) rlUnloadTexture(stars_);
    stars_ = stars.id;
    return true;
}

void DeepRenderer::draw_background(const DeepCamera& camera, const DeepLight& light) {
    if (sky_array_ == 0) return;
    const BackUniforms& w = back_uniforms_;
    const DeepCamera::Frame f = camera.frame();
    const double tan_half = std::tan(0.5 * camera.fovy);
    back_program_.use();
    back_program_.set(w.cam_right, f.right);
    back_program_.set(w.cam_up, f.up);
    back_program_.set(w.cam_ahead, f.ahead);
    back_program_.set(w.tan_half, tan_half);
    back_program_.set(w.aspect, static_cast<double>(width_) / height_);
    back_program_.set(w.pixel, 2.0 * tan_half / height_);
    set_air(back_program_, back_air_uniforms_);
    back_program_.set(w.sun_angle, light.sun_angle);
    back_program_.set(w.stars, stars_ != 0 ? kStarBrightness : 0.0);
    back_program_.set(w.star_axes, std::span<const Vec3>(light.star_axes));
    // The moon: where it is from the eye, as a direction and the sine of its
    // angular radius, and from the planet's centre in planet radii, for the
    // planet's shadow on it (floats hold both well, unlike metres).
    const DeepLight::Moon& moon = light.moon;
    const Vec3 to_moon = moon.centre - camera.eye;
    const double moon_far = to_moon.length();
    if (moon.present && moon_far > moon.radius_m) {
        const Vec3 d = to_moon / moon_far;
        const Vec3 at = moon.centre / moon.planet_radius_m;
        back_program_.set(w.moon_dir, Vector4{static_cast<float>(d.x), static_cast<float>(d.y),
                                              static_cast<float>(d.z), static_cast<float>(moon.radius_m / moon_far)});
        back_program_.set(w.moon_at, Vector4{static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z),
                                             static_cast<float>(moon.radius_m / moon.planet_radius_m)});
        back_program_.set(w.moon_axes, std::span<const Vec3>(moon.axes));
        back_program_.set(w.moon_albedo, moon.albedo);
    } else {
        back_program_.set(w.moon_dir, Vector4{0.0f, 0.0f, 1.0f, 0.0f});
    }
    back_program_.set(w.opaque_depth, 1);
    back_program_.set(w.star_map, 2);

    // In the framebuffer without the depths it reads, in place of the
    // colour it was cleared to.
    rlEnableFramebuffer(water_);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    rlActiveTextureSlot(2);
    rlEnableTexture(stars_);
    back_program_.use();
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    rlActiveTextureSlot(2);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlEnableColorBlend();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    program_.use();
}

void DeepRenderer::draw_falling(const DeepLight& light) {
    if (light.falling.empty()) return;
    const std::size_t count = 2 * light.falling.size();
    const Vec3 up{0.0, 0.0, 1.0};  // not read: what falls is lit by the sky alone
    std::vector<ChunkVertex> vertices;
    vertices.reserve(count);
    const std::uint32_t packed = ChunkVertex::pack(up, light.falling_contents);
    const auto vertex = [&](const Vec3& p) {
        vertices.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}, packed});
    };
    for (const FallingStreak& streak : light.falling) {
        vertex(streak.head);
        vertex(streak.tail);
    }
    constexpr int stride = sizeof(ChunkVertex);
    if (count > falling_capacity_) {
        release_falling();
        falling_capacity_ = count;
        falling_array_ = rlLoadVertexArray();
        rlEnableVertexArray(falling_array_);
        falling_buffer_ = rlLoadVertexBuffer(nullptr, static_cast<int>(count) * stride, true);
        rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, 0);
        rlSetVertexAttribute(1, 3, kByte, true, stride, 12);
        rlSetVertexAttribute(2, 1, RL_UNSIGNED_BYTE, false, stride, 15);
        for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
    } else {
        rlEnableVertexArray(falling_array_);
    }
    rlUpdateVertexBuffer(falling_buffer_, vertices.data(), static_cast<int>(count) * stride, 0);
    // Over the scene's depths, without writing them.
    rlEnableFramebuffer(scene_);
    rlEnableDepthTest();
    rlDisableDepthMask();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    program_.set(uniforms_.mode, 3);
    program_.set(uniforms_.offset, Vec3{});
    draw_line_array(0, static_cast<int>(count));
    rlDisableVertexArray();
    rlEnableDepthMask();
}

void DeepRenderer::draw_blur(const DeepCamera& camera) {
    if (view_.blur_px <= 0.0 || blur_frame_ == 0 || sky_array_ == 0) return;
    // In the window's pixels, as raylib counts them, of the render's.
    const double most = view_.blur_px * width_ / std::max(1, GetScreenWidth());
    const BlurUniforms& b = blur_uniforms_;
    blur_program_.set(b.log_far, std::log2(1.0 + kFar));
    blur_program_.set(b.blur_m, view_.blur_m);
    blur_program_.set(b.most_px, most);
    blur_program_.set(b.zoom, camera.zoom());
    blur_program_.set(b.reach, std::clamp(static_cast<int>(std::ceil(2.5 * most)), 1, 16));
    blur_program_.set(b.picture, 3);
    blur_program_.set(b.seen, 1);
    blur_program_.set(b.sigmas, 2);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(seen_);
    // The deviation of each pixel...
    rlEnableFramebuffer(sigma_frame_);
    rlViewport(0, 0, width_, height_);
    blur_program_.set(b.making, 1);
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    blur_program_.set(b.making, 0);
    rlActiveTextureSlot(2);
    rlEnableTexture(sigma_);
    // ...then across into blur_color_, then up and down back into the scene's.
    const std::array<std::pair<unsigned int, unsigned int>, 2> passes{{{blur_frame_, color_}, {water_, blur_color_}}};
    for (std::size_t k = 0; k < passes.size(); ++k) {
        rlEnableFramebuffer(passes[k].first);
        rlViewport(0, 0, width_, height_);
        rlActiveTextureSlot(3);
        rlEnableTexture(passes[k].second);
        blur_program_.set(b.direction, k == 0 ? Vector2{1.0f, 0.0f} : Vector2{0.0f, 1.0f});
        rlEnableVertexArray(sky_array_);
        rlDrawVertexArray(0, 3);
        rlDisableVertexArray();
    }
    rlActiveTextureSlot(3);
    rlDisableTexture();
    rlActiveTextureSlot(2);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlEnableColorBlend();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}

void DeepRenderer::present() const {
    bind_texture(deep_render::kShadowSlot, 0, false);
    bind_texture(deep_render::kTerrainSlot, 0, false);
    rlDisableShader();
    rlDisableFramebuffer();
    rlEnableDepthMask();
    rlDisableDepthTest();
    rlEnableBackfaceCulling();
    rlViewport(0, 0, width_, height_);
    const Texture2D picture{color_, width_, height_, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    const auto w = static_cast<float>(GetScreenWidth());
    const auto h = static_cast<float>(GetScreenHeight());
    DrawTexturePro(picture, {0.0f, 0.0f, static_cast<float>(width_), -static_cast<float>(height_)},
                   {0.0f, 0.0f, w, h}, {0.0f, 0.0f}, 0.0f, WHITE);
}

}  // namespace sphorex::viewer
