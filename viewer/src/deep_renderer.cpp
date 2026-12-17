// The renderer of the deep planet: see deep_renderer.hpp and shaders/deep.*.
#include "deep_renderer.hpp"

#include "gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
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
constexpr double kWaterSigma = 0.06;  // 1/m: the bottom is gone some 50 m down
constexpr Vector3 kWaterColor{0.03f, 0.17f, 0.24f};
/// The sky's blue thins out with height over this scale (m).
constexpr double kSkyScaleM = 25'000.0;
/// The fog: this far (m), and farther by this much for each metre over the sea.
constexpr double kFogM = 60'000.0;
constexpr double kFogPerHeight = 3.0;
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
/// Meshes of the sky sent to the GPU each frame at most.
constexpr std::size_t kSkyUploadsPerFrame = 48;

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
/// dusk (the sun from some 6° under the horizon to 9° over it).
double daylight(const DeepCamera& camera, const DeepLight& light) {
    return std::clamp((dot(camera.eye.normalized(), light.sun) + 0.1) / 0.25, 0.0, 1.0);
}

/// The colour of the sky over an eye: blue by day, grey under clouds, dark
/// by night, black from high up.
Vec3 sky_color(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light) {
    const double height = camera.eye.length() - world.terrain().sea_radius();
    const double day = daylight(camera, light);
    const double air = std::exp(-std::max(0.0, height) / kSkyScaleM);
    const Vec3 blue{0.52, 0.68, 0.92};
    const Vec3 grey{0.58, 0.61, 0.66};
    const Vec3 night{0.02, 0.03, 0.06};
    const double overcast = std::clamp(light.overcast, 0.0, 1.0);
    return ((blue * (1.0 - overcast) + grey * overcast) * day + night * (1.0 - day)) * air;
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
    program_.load(shaders::deep_vert, shaders::deep_frag);
    const auto at = [this](const char* name) { return program_.location(name); };
    Uniforms& u = uniforms_;
    u.view_proj = at("viewProj");
    u.offset = at("offset");
    u.eye_world = at("eyeWorld");
    u.sea_radius = at("seaRadius");
    u.mode = at("mode");
    u.sun_dir = at("sunDir");
    u.sky = at("skyColor");
    u.fog = at("fogDistance");
    u.log_far = at("logFar");
    u.underwater = at("underwater");
    u.water_color = at("waterColor");
    u.water_sigma = at("waterSigma");
    u.screen = at("screenSize");
    u.opaque_depth = at("opaqueDepth");
    u.eye_grain = at("eyeGrain");
    u.material_colors = at("materialColors");
    u.sunlight = at("sunLight");
    u.haze = at("haze");
}

DeepRenderer::~DeepRenderer() {
    for (const auto& [key, mesh] : meshes_) release(mesh);
    for (const auto& [key, sky] : sky_meshes_) release(sky.gpu);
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
}

std::size_t DeepRenderer::sky_waiting() const noexcept {
    if (!sky_pending_) return 0;
    std::size_t n = 0;
    for (const auto& mesh : sky_next_) n += sky_meshes_.contains(mesh.get()) ? 0u : 1u;
    return n;
}

void DeepRenderer::sync_sky() {
    if (!sky_pending_) return;
    std::size_t sent = 0;
    bool all = true;
    for (const auto& mesh : sky_next_) {
        if (sky_meshes_.contains(mesh.get())) continue;
        if (sent == kSkyUploadsPerFrame) {
            all = false;
            break;
        }
        std::size_t bytes = 0;
        sky_meshes_.emplace(mesh.get(), SkyMesh{mesh, to_gpu(*mesh, &bytes)});
        ++sent;
    }
    if (!all) return;
    // All are there: this sky is drawn from now on, and what only the last
    // one had goes.
    sky_drawn_ = std::move(sky_next_);
    sky_next_.clear();
    sky_pending_ = false;
    std::unordered_set<const ChunkMesh*> kept;
    for (const auto& mesh : sky_drawn_) kept.insert(mesh.get());
    for (auto it = sky_meshes_.begin(); it != sky_meshes_.end();) {
        if (kept.contains(it->first)) {
            ++it;
        } else {
            release(it->second.gpu);
            it = sky_meshes_.erase(it);
        }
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
    const Vec3 sky = sky_color(world, camera, light);
    const auto dim = static_cast<float>(0.3 + 0.6 * daylight(camera, light));
    const Vector4 under{kWaterColor.x * dim, kWaterColor.y * dim, kWaterColor.z * dim,
                        underwater ? static_cast<float>(kWaterSigma) : 0.0f};
    clear(underwater ? Vec3{under.x, under.y, under.z} : light.haze_sigma > 0.0 ? light.haze_color : sky);
    set_frame(world, camera, light, sky, under);
    draw_ground(world, camera);
    draw_water(world, camera);
    draw_sky(camera);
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
    const double over_sea = camera.eye.length() - world.terrain().sea_radius();
    const auto wrap = [](double v) { return v - kGrainWrapM * std::floor(v / kGrainWrapM); };
    program_.use();
    program_.set(u.view_proj, view_projection(camera, static_cast<double>(width_) / height_));
    program_.set(u.eye_world, camera.eye);
    program_.set(u.eye_grain, Vec3{wrap(camera.eye.x), wrap(camera.eye.y), wrap(camera.eye.z)});
    program_.set(u.sea_radius, static_cast<float>(world.terrain().sea_radius()));
    program_.set(u.sun_dir, light.sun);
    program_.set(u.sunlight, static_cast<float>(std::clamp(light.sunlight, 0.0, 1.0)));
    program_.set(u.haze, Vector4{static_cast<float>(light.haze_color.x), static_cast<float>(light.haze_color.y),
                                 static_cast<float>(light.haze_color.z), static_cast<float>(light.haze_sigma)});
    program_.set(u.sky, sky);
    program_.set(u.fog, static_cast<float>(kFogM + kFogPerHeight * std::max(0.0, over_sea)));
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

void DeepRenderer::draw_sky(const DeepCamera& camera) {
    sky_triangles_ = 0;
    if (sky_drawn_.empty()) return;
    // Over the scene's depths, the farthest chunks first so that the nearer
    // blend over them; each keeps its depths, so that within it the nearest
    // faces stand.
    rlEnableFramebuffer(scene_);
    rlEnableDepthTest();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    program_.set(uniforms_.mode, 2);
    // Those in the view only: within the cone around the eye's direction
    // that holds the window, widened by each one's reach.
    const Vec3 ahead = camera.frame().ahead;
    const double aspect = static_cast<double>(width_) / height_;
    const double half = std::atan(std::tan(0.5 * camera.fovy) * std::sqrt(1.0 + aspect * aspect));
    std::vector<std::pair<double, const GpuMesh*>> order;
    order.reserve(sky_drawn_.size());
    for (const auto& mesh : sky_drawn_) {
        const GpuMesh& gpu = sky_meshes_.at(mesh.get()).gpu;
        if (gpu.array == 0 || gpu.translucent == 0) continue;
        const Vec3 to = gpu.origin - camera.eye;
        const double distance = to.length();
        if (distance > gpu.reach) {
            const double off = std::acos(std::clamp(dot(to, ahead) / distance, -1.0, 1.0));
            if (off - std::asin(gpu.reach / distance) > half) continue;
        }
        order.emplace_back(distance, &gpu);
    }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [distance, gpu] : order) {
        program_.set(uniforms_.offset, gpu->origin - camera.eye);
        rlEnableVertexArray(gpu->array);
        draw_triangles(static_cast<std::size_t>(gpu->opaque), gpu->translucent);
        sky_triangles_ += static_cast<std::size_t>(gpu->translucent / 3);
    }
    rlDisableVertexArray();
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
