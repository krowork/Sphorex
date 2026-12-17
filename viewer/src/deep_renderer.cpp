// The renderer of the deep planet: see deep_renderer.hpp and shaders/deep.*.
#include "deep_renderer.hpp"

#include "atmosphere.hpp"
#include "gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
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
constexpr double kWaterSigma = 0.06;  // 1/m: the bottom is gone some 50 m down
constexpr Vector3 kWaterColor{0.03f, 0.17f, 0.24f};
/// The sky's blue thins out with height over this scale (m).
constexpr double kSkyScaleM = 25'000.0;
/// The air's extinction at the sea's level, mean of the colours: what is
/// this far (m) along the sea is seen through e times less of its light.
constexpr double kAirSigma = 1.0 / 30'000.0;
/// The air (its haze) is e times thinner this much higher (m).
constexpr double kAirScaleM = 3'000.0;
/// The colours the shader has (materialColors), of terrain::DeepMaterial by
/// its number.
constexpr int kShaderColors = 16;
static_assert(terrain::kDeepMaterialCount <= kShaderColors);
constexpr std::array<Vector3, kShaderColors> kMaterialColors{{
    {0.00f, 0.00f, 0.00f},  // air
    kWaterColor,            // water
    {0.45f, 0.43f, 0.40f},  // rock
    {0.40f, 0.30f, 0.20f},  // soil
    {0.80f, 0.74f, 0.53f},  // sand
    {0.30f, 0.52f, 0.18f},  // grass
    {0.62f, 0.58f, 0.30f},  // dry grass
    {0.17f, 0.37f, 0.12f},  // forest floor
    {0.10f, 0.33f, 0.10f},  // jungle floor
    {0.17f, 0.30f, 0.20f},  // taiga floor
    {0.46f, 0.47f, 0.34f},  // tundra
    {0.93f, 0.94f, 0.97f},  // snow
    {0.72f, 0.84f, 0.93f},  // ice
    {0.38f, 0.36f, 0.30f},  // silt
    {0.50f, 0.50f, 0.50f},  // (unused)
    {0.50f, 0.50f, 0.50f},  // (unused)
}};
/// The eye's place is given to the shader's grain modulo this (m), which
/// floats hold exactly.
constexpr double kGrainWrapM = 4096.0;
/// How bright the far stars (assets/starmap.jpg) are drawn.
constexpr double kStarBrightness = 1.0;
constexpr int kSkySide = CloudGrid::kSide;
/// The map of the clouds' shadows: texels a side, and how wide it is (m),
/// around the eye across the sun's rays.
constexpr int kShadowSide = 512;
constexpr double kShadowWidthM = 80'000.0;
/// No weather over this height (m).
constexpr double kShadowCeilingM = 20'000.0;
/// The rays of the map start at the sea's level, or this far back (m).
constexpr double kShadowBackM = 60'000.0;
/// With the sun under this height (a sine) the map is not drawn: its rays
/// would go too far through the air, and the sun gives little light.
constexpr double kShadowLowestSun = 0.03;
/// The map is drawn again when the sun has turned this much (rad) since,
/// or the eye has gone this far (m) from its centre, or the sky's cells
/// have changed: else it stays where it was drawn.
constexpr double kShadowTurnRad = 0.002;
constexpr double kShadowMoveM = 10'000.0;
/// The texture slot of the map, for deep.frag.
constexpr int kShadowSlot = 4;
/// The map of the terrain's shadows: texels a side of each box, half the
/// width of each (m) around the eye across the sun's rays, and how far
/// along them each reaches each way (m): the near box sharp, the far one
/// for the long shadows of the hills.
constexpr int kTerrainSide = 2048;
constexpr std::array<double, 2> kTerrainHalfM{1'500.0, 30'000.0};
constexpr std::array<double, 2> kTerrainDepthM{40'000.0, 150'000.0};
/// A box is drawn again when the sun has turned this much (rad) since, the
/// eye has gone this far (m) from where it was, or other chunks are drawn
/// (the far box, after this long at least, s); else it stays as it is.
constexpr double kTerrainTurnRad = 0.002;
constexpr std::array<double, 2> kTerrainMoveM{200.0, 4'000.0};
constexpr std::array<double, 2> kTerrainChunksS{0.0, 1.0};
constexpr int kTerrainSlot = 5;
/// The shafts of light are looked for this far through the air at most (m),
/// and the shadowed air dims this much more than the air's extinction alone
/// makes it (deep_rays.frag).
constexpr double kRaysReachM = 20'000.0;
constexpr double kRaysStrength = 3.0;
constexpr int kSkyLevels = DeepClouds::kLevels;

/// From the eye's place (it does not move: the world does) to clip space.
Matrix view_projection(const DeepCamera& camera, double aspect) {
    const DeepCamera::Frame f = camera.frame();
    const double t = 1.0 / std::tan(0.5 * camera.fovy);
    const std::array<std::array<double, 4>, 4> view{{{f.right.x, f.right.y, f.right.z, 0.0},
                                                      {f.up.x, f.up.y, f.up.z, 0.0},
                                                      {-f.ahead.x, -f.ahead.y, -f.ahead.z, 0.0},
                                                      {0.0, 0.0, 0.0, 1.0}}};
    const std::array<std::array<double, 4>, 4> projection{{{t / aspect, 0.0, 0.0, 0.0},
                                                            {0.0, t, 0.0, 0.0},
                                                            {0.0, 0.0, (kFar + kNear) / (kNear - kFar),
                                                             2.0 * kFar * kNear / (kNear - kFar)},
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
/// from high up.
SkyColors sky_over(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light) {
    const double height = camera.eye.length() - world.terrain().sea_radius();
    const double air = std::exp(-std::max(0.0, height) / kSkyScaleM);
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

DeepRenderer::DeepRenderer()
    : residency_({.uploads_per_frame = kUploadsPerFrame, .kept_bytes = kKeptBytes},
                 [this](const ChunkKey& key, const ChunkMesh& mesh) { return upload(key, mesh); },
                 [this](const ChunkKey& key) {
                     const auto it = meshes_.find(key);
                     release(it->second);
                     meshes_.erase(it);
                 }) {
    // The fragments' programs start with the air's code (deep_air.glsl).
    const std::string air = std::string("#version 330\n") + shaders::deep_air_glsl;
    // and those that light by the sun with its shadows' (deep_shadows.glsl).
    const std::string lit = air + shaders::deep_shadows_glsl;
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
    u.screen = at("screenSize");
    u.opaque_depth = at("opaqueDepth");
    u.eye_grain = at("eyeGrain");
    u.material_colors = at("materialColors");
    u.haze = at("haze");
    lit_uniforms_ = LitUniforms::of(program_);
    rays_program_.load(shaders::deep_sky_vert, (lit + shaders::deep_rays_frag).c_str());
    rays_air_uniforms_ = AirUniforms::of(rays_program_);
    rays_lit_uniforms_ = LitUniforms::of(rays_program_);
    const auto rays_at = [this](const char* name) { return rays_program_.location(name); };
    rays_uniforms_ = {.opaque_depth = rays_at("opaqueDepth"), .cam_right = rays_at("camRight"),
                      .cam_up = rays_at("camUp"), .cam_ahead = rays_at("camAhead"), .tan_half = rays_at("tanHalf"),
                      .aspect = rays_at("aspect"), .log_far = rays_at("logFar"), .risen = rays_at("risen"), .clear_sky = rays_at("clearSky"),
                      .reach = rays_at("reach"), .strength = rays_at("strength")};
    depth_program_.load(shaders::deep_vert, shaders::deep_depth_frag);
    depth_view_proj_ = depth_program_.location("viewProj");
    depth_offset_ = depth_program_.location("offset");
    terrain_map_ = rlLoadTextureDepth(2 * kTerrainSide, kTerrainSide, false);
    if (terrain_map_ != 0) {
        compare_depths(terrain_map_);
        terrain_frame_ = rlLoadFramebuffer();
        rlEnableFramebuffer(terrain_frame_);
        draw_only_depths();
        rlFramebufferAttach(terrain_frame_, terrain_map_, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
        if (!rlFramebufferComplete(terrain_frame_)) {
            TraceLog(LOG_WARNING, "Sphorex: the deep planet's map of the terrain's shadows is not complete");
            rlUnloadFramebuffer(terrain_frame_);
            terrain_frame_ = 0;
        }
        rlDisableFramebuffer();
    }

    sky_program_.load(shaders::deep_sky_vert, (air + shaders::deep_sky_frag).c_str());
    sky_air_uniforms_ = AirUniforms::of(sky_program_);
    const auto sky_at = [this](const char* name) { return sky_program_.location(name); };
    SkyUniforms& v = sky_uniforms_;
    sky_grid_uniforms_ = GridUniforms::of(sky_program_);
    v.opaque_depth = sky_at("opaqueDepth");
    v.cam_right = sky_at("camRight");
    v.cam_up = sky_at("camUp");
    v.cam_ahead = sky_at("camAhead");
    v.tan_half = sky_at("tanHalf");
    v.aspect = sky_at("aspect");
    v.log_far = sky_at("logFar");
    v.sky = sky_at("skyColor");
    shadow_program_.load(shaders::deep_sky_vert, shaders::deep_cloud_shadow_frag);
    shadow_grid_uniforms_ = GridUniforms::of(shadow_program_);
    const auto shadow_at = [this](const char* name) { return shadow_program_.location(name); };
    shadow_uniforms_ = {.center = shadow_at("mapCenter"), .u = shadow_at("mapU"), .v = shadow_at("mapV"),
                        .sun_dir = shadow_at("sunDir"), .eye_up = shadow_at("eyeUp"),
                        .eye_height = shadow_at("eyeHeight"), .sea_radius = shadow_at("seaRadius"),
                        .ceiling = shadow_at("ceiling"), .back_reach = shadow_at("backReach")};
    shadow_map_ = rlLoadTexture(nullptr, kShadowSide, kShadowSide, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    rlTextureParameters(shadow_map_, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(shadow_map_, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(shadow_map_, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
    rlTextureParameters(shadow_map_, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
    shadow_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(shadow_frame_, shadow_map_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(shadow_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's map of the clouds' shadows is not complete");
    }
    rlDisableFramebuffer();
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
    sky_cells_ = load_byte_texture(4, kSkySide, kSkySide, kSkySide * kSkyLevels);
    sky_columns_ = load_byte_texture(2, kSkySide, kSkySide * kSkyLevels, 0);
    sky_array_ = rlLoadVertexArray();
}

DeepRenderer::~DeepRenderer() {
    for (const auto& [key, mesh] : meshes_) release(mesh);
    unload_texture(sky_cells_);
    unload_texture(sky_columns_);
    if (sky_array_ != 0) rlUnloadVertexArray(sky_array_);
    sky_program_.unload();
    shadow_program_.unload();
    rays_program_.unload();
    depth_program_.unload();
    if (terrain_frame_ != 0) rlUnloadFramebuffer(terrain_frame_);  // with its depths
    else if (terrain_map_ != 0) rlUnloadTexture(terrain_map_);
    if (shadow_frame_ != 0) rlUnloadFramebuffer(shadow_frame_);
    if (shadow_map_ != 0) rlUnloadTexture(shadow_map_);
    back_program_.unload();
    if (stars_ != 0) rlUnloadTexture(stars_);
    release(GpuMesh{falling_array_, falling_buffer_, 0, 0, 0, {}, 0.0});
    resize(0, 0);
    program_.unload();
}

void DeepRenderer::release(const GpuMesh& mesh) {
    if (mesh.array == 0) return;
    rlUnloadVertexArray(mesh.array);
    rlUnloadVertexBuffer(mesh.vertices);
    rlUnloadVertexBuffer(mesh.indices);
}

DeepRenderer::GpuMesh DeepRenderer::to_gpu(const ChunkMesh& mesh, std::size_t* bytes) {
    GpuMesh gpu;
    *bytes = 0;
    gpu.origin = mesh.origin;
    gpu.opaque = static_cast<int>(mesh.opaque.size());
    gpu.translucent = static_cast<int>(mesh.translucent.size());
    if (!mesh.empty()) {
        std::vector<std::uint32_t> indices(mesh.opaque);
        indices.insert(indices.end(), mesh.translucent.begin(), mesh.translucent.end());
        constexpr int stride = sizeof(ChunkVertex);
        gpu.array = rlLoadVertexArray();
        rlEnableVertexArray(gpu.array);
        gpu.vertices = rlLoadVertexBuffer(mesh.vertices.data(), static_cast<int>(mesh.vertices.size()) * stride, false);
        rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, 0);
        rlSetVertexAttribute(1, 3, kByte, true, stride, 12);
        rlSetVertexAttribute(2, 1, RL_UNSIGNED_BYTE, false, stride, 15);
        for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
        gpu.indices = rlLoadVertexBufferElement(indices.data(), static_cast<int>(indices.size() * sizeof(std::uint32_t)),
                                                false);
        rlDisableVertexArray();
        *bytes = mesh.vertices.size() * sizeof(ChunkVertex) + indices.size() * sizeof(std::uint32_t);
        double reach = 0.0;
        for (const ChunkVertex& v : mesh.vertices) {
            reach = std::max(reach, Vec3{v.position[0], v.position[1], v.position[2]}.length_squared());
        }
        gpu.reach = std::sqrt(reach);
    }
    return gpu;
}

std::size_t DeepRenderer::upload(const ChunkKey& key, const ChunkMesh& mesh) {
    std::size_t bytes = 0;
    const GpuMesh gpu = to_gpu(mesh, &bytes);
    ++uploads_;
    const auto found = meshes_.find(key);
    if (found != meshes_.end()) {
        release(found->second);
        found->second = gpu;
    } else {
        meshes_.emplace(key, gpu);
    }
    return bytes;
}

void DeepRenderer::set_sky(const std::array<std::shared_ptr<const CloudGrid>, DeepClouds::kLevels>& grids) {
    sky_next_ = grids;
}

std::size_t DeepRenderer::sky_waiting() const noexcept {
    std::size_t n = 0;
    for (std::size_t k = 0; k < sky_next_.size(); ++k) n += sky_next_[k] && sky_next_[k] != sky_sent_[k] ? 1u : 0u;
    return n;
}

std::size_t DeepRenderer::sky_cells() const noexcept {
    std::size_t n = 0;
    for (const auto& grid : sky_sent_) n += grid ? grid->held : 0u;
    return n;
}

void DeepRenderer::sync_sky() {
    if (sky_cells_ == 0 || sky_columns_ == 0) return;
    for (std::size_t k = 0; k < sky_next_.size(); ++k) {
        const auto& grid = sky_next_[k];
        if (!grid || grid == sky_sent_[k]) continue;
        const int level = static_cast<int>(k);
        write_byte_texture(sky_cells_, 4, true, 0, 0, kSkySide * level, kSkySide, kSkySide, kSkySide,
                           grid->cells.data());
        write_byte_texture(sky_columns_, 2, false, 0, kSkySide * level, 0, kSkySide, kSkySide, 0,
                           grid->columns.data());
        sky_sent_[k] = grid;
        return;  // one a frame
    }
}

void DeepRenderer::sync(DeepWorld& world) {
    terrain::ChunkStore& store = world.store();
    residency_.sync(store.take_ready(), world.picked(), world.backdrop(), world.drawn(),
                    [&](const ChunkKey& key) { return store.find_mesh(key); });
}

void DeepRenderer::resize(int width, int height) {
    if (scene_ != 0) {
        rlUnloadFramebuffer(scene_);
        rlUnloadFramebuffer(water_);
        rlUnloadTexture(color_);
        rlUnloadTexture(depth_);
        scene_ = water_ = color_ = depth_ = 0;
    }
    width_ = width;
    height_ = height;
    if (width <= 0 || height <= 0) return;
    color_ = rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    depth_ = rlLoadTextureDepth(width, height, false);
    scene_ = rlLoadFramebuffer();
    rlFramebufferAttach(scene_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(scene_, depth_, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    water_ = rlLoadFramebuffer();
    rlFramebufferAttach(water_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(scene_) || !rlFramebufferComplete(water_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffers are not complete");
    }
    rlDisableFramebuffer();
}

void DeepRenderer::draw_pass(const DeepWorld& world, const DeepCamera& camera, bool water) {
    const Uniforms& u = uniforms_;
    for (const ChunkKey& key : world.drawn()) {
        const auto found = meshes_.find(key);
        if (found == meshes_.end() || found->second.array == 0) continue;
        const GpuMesh& mesh = found->second;
        const int count = water ? mesh.translucent : mesh.opaque;
        if (count == 0) continue;
        program_.set(u.offset, mesh.origin - camera.eye);
        rlEnableVertexArray(mesh.array);
        draw_triangles(water ? static_cast<std::size_t>(mesh.opaque) : 0, count);
        triangles_drawn_ += static_cast<std::size_t>(count / 3);
    }
    rlDisableVertexArray();
}

void DeepRenderer::draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater) {
    const int width = GetRenderWidth();
    const int height = GetRenderHeight();
    if (width != width_ || height != height_) resize(width, height);
    if (scene_ == 0) return;
    rlDrawRenderBatchActive();
    triangles_drawn_ = 0;

    sync_sky();
    const SkyColors colors = sky_over(world, camera, light);
    const Vec3 sky = colors.horizon;  // what the far fades into most
    const double sea = world.terrain().sea_radius();
    air_ = {.sun = light.sun, .up = camera.eye.normalized(), .horizon = horizon_height(world, camera),
            .colors = colors, .eye_height = camera.eye.length() - sea, .sea_radius = sea};
    draw_cloud_shadow(camera);
    draw_terrain_shadow(world, camera);
    const auto dim = static_cast<float>(0.3 + 0.6 * daylight(camera, light));
    const Vector4 under{kWaterColor.x * dim, kWaterColor.y * dim, kWaterColor.z * dim,
                        underwater ? static_cast<float>(kWaterSigma) : 0.0f};
    clear(underwater ? Vec3{under.x, under.y, under.z} : light.haze_sigma > 0.0 ? light.haze_color : sky);
    set_frame(world, camera, light, sky, under);
    draw_ground(world, camera);
    if (!underwater && light.haze_sigma <= 0.0) draw_background(camera, light);
    draw_water(world, camera);
    draw_sky(camera, sky);
    if (!underwater && light.haze_sigma <= 0.0) draw_rays(camera, light);
    draw_falling(light);
    present();
}

void DeepRenderer::clear(const Vec3& color) const {
    rlEnableFramebuffer(scene_);
    rlViewport(0, 0, width_, height_);
    const auto byte = [](double v) { return static_cast<unsigned char>(std::clamp(v, 0.0, 1.0) * 255.0 + 0.5); };
    rlClearColor(byte(color.x), byte(color.y), byte(color.z), 255);
    rlEnableDepthMask();
    rlClearScreenBuffers();
}

void DeepRenderer::set_frame(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light,
                             const Vec3& sky, const Vector4& under) const {
    const Uniforms& u = uniforms_;
    const auto wrap = [](double v) { return v - kGrainWrapM * std::floor(v / kGrainWrapM); };
    program_.use();
    program_.set(u.view_proj, view_projection(camera, static_cast<double>(width_) / height_));
    program_.set(u.eye_world, camera.eye);
    program_.set(u.eye_grain, Vec3{wrap(camera.eye.x), wrap(camera.eye.y), wrap(camera.eye.z)});
    program_.set(u.sea_radius, static_cast<float>(world.terrain().sea_radius()));
    set_air(program_, air_uniforms_);
    set_shadows(program_, lit_uniforms_, camera, light);
    program_.set(u.haze, Vector4{static_cast<float>(light.haze_color.x), static_cast<float>(light.haze_color.y),
                                 static_cast<float>(light.haze_color.z), static_cast<float>(light.haze_sigma)});
    program_.set(u.sky, sky);
    program_.set(u.log_far, static_cast<float>(std::log2(1.0 + kFar)));
    program_.set(u.underwater, under);
    program_.set(u.water_color, kWaterColor);
    program_.set(u.material_colors, std::span<const Vector3>(kMaterialColors));
    program_.set(u.water_sigma, static_cast<float>(kWaterSigma));
    program_.set(u.screen, Vector2{static_cast<float>(width_), static_cast<float>(height_)});
}

void DeepRenderer::draw_ground(const DeepWorld& world, const DeepCamera& camera) {
    program_.set(uniforms_.mode, 0);
    rlEnableDepthTest();
    rlEnableBackfaceCulling();
    rlDisableColorBlend();
    draw_pass(world, camera, false);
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

DeepRenderer::GridUniforms DeepRenderer::GridUniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.levels = at("levels"), .corner = at("corner"), .cell_size = at("cellSize"), .east = at("east"),
            .north = at("north"), .up_axis = at("upAxis"), .sigma = at("sigma"), .cells = at("cells"),
            .columns = at("columns")};
}

int DeepRenderer::set_grids(const Program& program, const GridUniforms& at, const DeepCamera& camera) const {
    int levels = 0;
    while (levels < kSkyLevels && sky_sent_[static_cast<std::size_t>(levels)]) ++levels;
    if (levels == 0) return 0;
    std::array<Vec3, kSkyLevels> corner{}, east{}, north{}, up{};
    std::array<float, kSkyLevels> cell{};
    for (std::size_t k = 0; k < static_cast<std::size_t>(levels); ++k) {
        const CloudGrid& g = *sky_sent_[k];
        corner[k] = g.corner - camera.eye;
        east[k] = g.east;
        north[k] = g.north;
        up[k] = g.up;
        cell[k] = static_cast<float>(g.cell_m);
    }
    const auto count = static_cast<std::size_t>(levels);
    program.use();
    program.set(at.levels, levels);
    program.set(at.corner, std::span<const Vec3>(corner.data(), count));
    program.set(at.east, std::span<const Vec3>(east.data(), count));
    program.set(at.north, std::span<const Vec3>(north.data(), count));
    program.set(at.up_axis, std::span<const Vec3>(up.data(), count));
    SetShaderValueV(program.shader, at.cell_size, cell.data(), SHADER_UNIFORM_FLOAT, levels);
    SetShaderValueV(program.shader, at.sigma, kSkySigma.data(), SHADER_UNIFORM_FLOAT, kSkyKinds);
    program.set(at.cells, 2);
    program.set(at.columns, 3);
    return levels;
}

void DeepRenderer::draw_sky(const DeepCamera& camera, const Vec3& sky) {
    if (sky_array_ == 0 || set_grids(sky_program_, sky_grid_uniforms_, camera) == 0) return;
    const SkyUniforms& v = sky_uniforms_;
    const DeepCamera::Frame f = camera.frame();
    sky_program_.set(v.cam_right, f.right);
    sky_program_.set(v.cam_up, f.up);
    sky_program_.set(v.cam_ahead, f.ahead);
    sky_program_.set(v.tan_half, std::tan(0.5 * camera.fovy));
    sky_program_.set(v.aspect, static_cast<double>(width_) / height_);
    sky_program_.set(v.log_far, std::log2(1.0 + kFar));
    set_air(sky_program_, sky_air_uniforms_);
    sky_program_.set(v.sky, sky);
    sky_program_.set(v.opaque_depth, 1);

    // Over all that is drawn, by the framebuffer without the depths it
    // reads: what it lets through of it is what is not of its own colour.
    rlEnableFramebuffer(water_);  // its colours, not the depths it reads
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY);
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    bind_texture(2, sky_cells_, true);
    bind_texture(3, sky_columns_, false);
    sky_program_.use();  // raylib leaves none in use as it changes how colours blend
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    bind_texture(2, 0, true);
    bind_texture(3, 0, false);
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    program_.use();
}

void DeepRenderer::draw_cloud_shadow(const DeepCamera& camera) {
    if (shadow_frame_ == 0 || sky_array_ == 0 || dot(air_.sun, air_.up) < kShadowLowestSun || !sky_sent_[0]) {
        shadow_drawn_ = false;
        return;
    }
    const bool fresh = shadow_drawn_ && shadow_grids_ == sky_sent_ &&
                       std::acos(std::clamp(dot(shadow_sun_, air_.sun), -1.0, 1.0)) < kShadowTurnRad &&
                       (camera.eye - shadow_origin_).length() < kShadowMoveM;
    if (fresh) return;
    if (set_grids(shadow_program_, shadow_grid_uniforms_, camera) == 0) {
        shadow_drawn_ = false;
        return;
    }
    // Its axes across the sun's rays; its centre on the eye's, moved by
    // less than a texel to fixed texels, so that the shadows do not jump
    // sideways when it is drawn again.
    const Vec3 any = std::abs(air_.sun.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 u = cross(any, air_.sun).normalized();
    const Vec3 v = cross(air_.sun, u);
    const double texel = kShadowWidthM / kShadowSide;
    const auto snap = [&](double x) { return texel * std::floor(x / texel) - x; };
    const Vec3 center = u * snap(dot(camera.eye, u)) + v * snap(dot(camera.eye, v));
    shadow_origin_ = camera.eye + center;
    shadow_sun_ = air_.sun;
    shadow_grids_ = sky_sent_;
    shadow_u_ = u / kShadowWidthM;
    shadow_v_ = v / kShadowWidthM;
    const ShadowUniforms& s = shadow_uniforms_;
    shadow_program_.set(s.center, center);
    shadow_program_.set(s.u, u * (0.5 * kShadowWidthM));
    shadow_program_.set(s.v, v * (0.5 * kShadowWidthM));
    shadow_program_.set(s.sun_dir, air_.sun);
    shadow_program_.set(s.eye_up, air_.up);
    shadow_program_.set(s.eye_height, air_.eye_height);
    shadow_program_.set(s.sea_radius, air_.sea_radius);
    shadow_program_.set(s.ceiling, kShadowCeilingM);
    shadow_program_.set(s.back_reach, kShadowBackM);

    rlEnableFramebuffer(shadow_frame_);
    rlViewport(0, 0, kShadowSide, kShadowSide);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    bind_texture(2, sky_cells_, true);
    bind_texture(3, sky_columns_, false);
    shadow_program_.use();
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    bind_texture(2, 0, true);
    bind_texture(3, 0, false);
    rlEnableColorBlend();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlDisableFramebuffer();
    shadow_drawn_ = true;
}

void DeepRenderer::draw_terrain_shadow(const DeepWorld& world, const DeepCamera& camera) {
    if (terrain_frame_ == 0 || dot(air_.sun, air_.up) < -0.02) {
        for (TerrainBox& box : terrain_boxes_) box.drawn = false;
        return;
    }
    const double now = GetTime();
    const std::vector<ChunkKey>& chunks = world.drawn();
    // Its axes across the sun's rays, and along them towards it.
    const Vec3 w = air_.sun;
    const Vec3 any = std::abs(w.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 u = cross(any, w).normalized();
    const Vec3 v = cross(w, u);
    bool any_drawn = false;
    for (std::size_t k = 0; k < terrain_boxes_.size(); ++k) {
        TerrainBox& box = terrain_boxes_[k];
        const bool other_chunks = box.uploads != uploads_ || box.chunks != chunks;
        const bool fresh = box.drawn && std::acos(std::clamp(dot(box.sun, w), -1.0, 1.0)) < kTerrainTurnRad &&
                           (camera.eye - box.eye).length() < kTerrainMoveM[k] &&
                           (!other_chunks || now - box.time < kTerrainChunksS[k]);
        if (fresh) continue;
        const double half = kTerrainHalfM[k], depth = kTerrainDepthM[k];
        // Its centre on the eye's, moved by less than a texel to fixed
        // texels, so that the shadows do not jump sideways when it is drawn again.
        const double texel = 2.0 * half / kTerrainSide;
        const auto snap = [&](double x) { return texel * std::floor(x / texel) - x; };
        const Vec3 c = u * snap(dot(camera.eye, u)) + v * snap(dot(camera.eye, v));
        // From the eye to clip space: across by u and v, and the nearer the
        // sun the less deep.
        const std::array<std::array<double, 4>, 4> rows{{{u.x / half, u.y / half, u.z / half, -dot(c, u) / half},
                                                         {v.x / half, v.y / half, v.z / half, -dot(c, v) / half},
                                                         {-w.x / depth, -w.y / depth, -w.z / depth, dot(c, w) / depth},
                                                         {0.0, 0.0, 0.0, 1.0}}};
        std::array<float, 16> by_columns{};
        for (std::size_t r = 0; r < 4; ++r) {
            for (std::size_t col = 0; col < 4; ++col) by_columns[col * 4 + r] = static_cast<float>(rows[r][col]);
        }
        box = {.drawn = true, .eye = camera.eye, .sun = w, .chunks = chunks, .uploads = uploads_, .time = now,
               .clip = to_matrix(by_columns), .texel = texel};

        if (!any_drawn) {
            rlDrawRenderBatchActive();
            rlEnableFramebuffer(terrain_frame_);
            rlEnableDepthTest();
            rlEnableDepthMask();
            rlDisableBackfaceCulling();
            rlEnableScissorTest();  // the clears leave the other box as it is
            depth_program_.use();
            any_drawn = true;
        }
        const int x = static_cast<int>(k) * kTerrainSide;
        rlViewport(x, 0, kTerrainSide, kTerrainSide);
        rlScissor(x, 0, kTerrainSide, kTerrainSide);
        rlClearScreenBuffers();
        depth_program_.set(depth_view_proj_, box.clip);
        // The chunks of the box: across the sun's rays within it.
        const double reach = half * std::sqrt(2.0);
        for (const ChunkKey& key : chunks) {
            const auto found = meshes_.find(key);
            if (found == meshes_.end() || found->second.array == 0 || found->second.opaque == 0) continue;
            const GpuMesh& mesh = found->second;
            const Vec3 at = mesh.origin - camera.eye - c;
            const Vec3 across = at - w * dot(at, w);
            if (across.length() > reach + mesh.reach) continue;
            depth_program_.set(depth_offset_, mesh.origin - camera.eye);
            rlEnableVertexArray(mesh.array);
            draw_triangles(0, mesh.opaque);
        }
        rlDisableVertexArray();
    }
    if (any_drawn) {
        rlDisableScissorTest();
        rlEnableBackfaceCulling();
        rlDisableFramebuffer();
    }
}

DeepRenderer::LitUniforms DeepRenderer::LitUniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.sunlight = at("sunLight"), .cloud_shadow = at("cloudShadow"), .center = at("shadowCenter"),
            .u = at("shadowU"), .v = at("shadowV"), .ceiling = at("shadowCeiling"), .on = at("shadowOn"),
            .terrain_shadow = at("terrainShadow"), .terrain_clip = at("terrainClip"),
            .terrain_shift = at("terrainShift"), .terrain_texel = at("terrainTexel"), .terrain_on = at("terrainOn")};
}

void DeepRenderer::set_shadows(const Program& program, const LitUniforms& at, const DeepCamera& camera,
                               const DeepLight& light) const {
    program.set(at.sunlight, static_cast<float>(std::clamp(light.sunlight, 0.0, 1.0)));
    program.set(at.on, shadow_drawn_ ? 1.0f : 0.0f);
    program.set(at.center, shadow_origin_ - camera.eye);
    program.set(at.u, shadow_u_);
    program.set(at.v, shadow_v_);
    program.set(at.ceiling, static_cast<float>(kShadowCeilingM));
    program.set(at.cloud_shadow, kShadowSlot);
    bind_texture(kShadowSlot, shadow_drawn_ ? shadow_map_ : 0, false);
    const bool terrain = terrain_boxes_[0].drawn && terrain_boxes_[1].drawn;
    std::array<Matrix, 2> clips{};
    std::array<Vec3, 2> shifts{};
    std::array<float, 2> texels{};
    for (std::size_t k = 0; k < 2; ++k) {
        const TerrainBox& box = terrain_boxes_[k];
        clips[k] = box.clip;
        shifts[k] = camera.eye - box.eye;  // from the eye then to the eye now
        texels[k] = static_cast<float>(box.texel);
    }
    program.set(at.terrain_on, terrain ? 1.0f : 0.0f);
    program.use();
    if (at.terrain_clip >= 0) rlSetUniformMatrices(at.terrain_clip, clips.data(), 2);
    program.set(at.terrain_shift, std::span<const Vec3>(shifts));
    SetShaderValueV(program.shader, at.terrain_texel, texels.data(), SHADER_UNIFORM_FLOAT, 2);
    program.set(at.terrain_shadow, kTerrainSlot);
    bind_texture(kTerrainSlot, terrain ? terrain_map_ : 0, false);
}

void DeepRenderer::draw_rays(const DeepCamera& camera, const DeepLight& light) {
    const double rise = dot(air_.sun, air_.up);
    const double risen = std::clamp((rise + 0.01) / 0.03, 0.0, 1.0);
    const double sun = risen * risen * (3.0 - 2.0 * risen);
    if (sky_array_ == 0 || sun <= 0.0) return;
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

    // Over what is drawn, in the framebuffer without the depths it reads:
    // its light added, what is there dimmed by its alpha.
    rlEnableFramebuffer(water_);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY);
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    rays_program_.use();  // raylib leaves none in use as it changes how colours blend
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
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
    program.set(at.sigma, kAirSigma);
    program.set(at.scale, kAirScaleM);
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
        release(GpuMesh{falling_array_, falling_buffer_, 0, 0, 0, {}, 0.0});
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

void DeepRenderer::present() const {
    bind_texture(kShadowSlot, 0, false);
    bind_texture(kTerrainSlot, 0, false);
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
