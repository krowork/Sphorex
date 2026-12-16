// The renderer of the deep planet: see deep_renderer.hpp and shaders/deep.*.
#include "deep_renderer.hpp"

#include "gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>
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
constexpr std::array<float, 3> kWaterColor{0.03f, 0.17f, 0.24f};
/// The colours of terrain::DeepMaterial, by its number.
constexpr std::array<float, 48> kMaterialColors{
    0.00f, 0.00f, 0.00f,  // air
    0.03f, 0.17f, 0.24f,  // water
    0.45f, 0.43f, 0.40f,  // rock
    0.40f, 0.30f, 0.20f,  // soil
    0.80f, 0.74f, 0.53f,  // sand
    0.30f, 0.52f, 0.18f,  // grass
    0.62f, 0.58f, 0.30f,  // dry grass
    0.17f, 0.37f, 0.12f,  // forest floor
    0.10f, 0.33f, 0.10f,  // jungle floor
    0.17f, 0.30f, 0.20f,  // taiga floor
    0.46f, 0.47f, 0.34f,  // tundra
    0.93f, 0.94f, 0.97f,  // snow
    0.72f, 0.84f, 0.93f,  // ice
    0.38f, 0.36f, 0.30f,  // silt
    0.50f, 0.50f, 0.50f,  // (unused)
    0.50f, 0.50f, 0.50f,  // (unused)
};

Matrix to_matrix(const std::array<std::array<double, 4>, 4>& m) {
    // Matrix holds the first column in m0..m3.
    Matrix out{};
    float* f[16] = {&out.m0, &out.m1, &out.m2,  &out.m3,  &out.m4,  &out.m5,  &out.m6,  &out.m7,
                    &out.m8, &out.m9, &out.m10, &out.m11, &out.m12, &out.m13, &out.m14, &out.m15};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) *f[c * 4 + r] = static_cast<float>(m[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]);
    }
    return out;
}

/// From the eye's place (it does not move: the world does) to clip space.
std::array<std::array<double, 4>, 4> view_projection(const DeepCamera& camera, double aspect) {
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
    std::array<std::array<double, 4>, 4> out{};
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) {
            for (std::size_t k = 0; k < 4; ++k) out[r][c] += projection[r][k] * view[k][c];
        }
    }
    return out;
}

void set(int location, float value) { rlSetUniform(location, &value, RL_SHADER_UNIFORM_FLOAT, 1); }
void set(int location, int value) { rlSetUniform(location, &value, RL_SHADER_UNIFORM_INT, 1); }
void set(int location, const Vec3& v) {
    const std::array<float, 3> f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
    rlSetUniform(location, f.data(), RL_SHADER_UNIFORM_VEC3, 1);
}
void set(int location, const std::array<float, 3>& v) { rlSetUniform(location, v.data(), RL_SHADER_UNIFORM_VEC3, 1); }

/// The colour of the sky over an eye: blue by day, dark by night, black
/// from high up.
Vec3 sky_color(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light) {
    const double height = camera.eye.length() - world.terrain().sea_radius();
    const double day = std::clamp((dot(camera.eye.normalized(), light.sun) + 0.1) / 0.25, 0.0, 1.0);
    const double air = std::exp(-std::max(0.0, height) / 25'000.0);
    const Vec3 blue{0.52, 0.68, 0.92};
    const Vec3 night{0.02, 0.03, 0.06};
    return (blue * day + night * (1.0 - day)) * air;
}

}  // namespace

DeepRenderer::DeepRenderer() {
    shader_ = LoadShaderFromMemory(shaders::deep_vert, shaders::deep_frag);
    const auto at = [this](const char* name) { return GetShaderLocation(shader_, name); };
    view_proj_ = at("viewProj");
    offset_ = at("offset");
    eye_world_ = at("eyeWorld");
    sea_radius_ = at("seaRadius");
    mode_ = at("mode");
    sun_dir_ = at("sunDir");
    sky_ = at("skyColor");
    fog_ = at("fogDistance");
    log_far_ = at("logFar");
    underwater_ = at("underwater");
    water_color_ = at("waterColor");
    water_sigma_ = at("waterSigma");
    screen_ = at("screenSize");
    opaque_depth_ = at("opaqueDepth");
    eye_grain_ = at("eyeGrain");
    material_colors_ = at("materialColors");
}

DeepRenderer::~DeepRenderer() {
    for (const auto& [key, mesh] : meshes_) release(mesh);
    resize(0, 0);
    UnloadShader(shader_);
}

void DeepRenderer::release(const GpuMesh& mesh) {
    if (mesh.array == 0) return;
    rlUnloadVertexArray(mesh.array);
    rlUnloadVertexBuffer(mesh.vertices);
    rlUnloadVertexBuffer(mesh.indices);
}

void DeepRenderer::upload(const ChunkKey& key, const ChunkMesh& mesh) {
    GpuMesh gpu;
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
        gpu.bytes = mesh.vertices.size() * sizeof(ChunkVertex) + indices.size() * sizeof(std::uint32_t);
    }
    const auto found = meshes_.find(key);
    if (found != meshes_.end()) {
        bytes_ -= found->second.bytes;
        release(found->second);
        found->second = gpu;
    } else {
        meshes_.emplace(key, gpu);
    }
    bytes_ += gpu.bytes;
}

void DeepRenderer::sync(DeepWorld& world) {
    // take_ready() tells of each mesh once: those not on the GPU are found
    // below, by what is picked, whenever they are.
    for (const ChunkKey& key : world.store().take_ready()) {
        if (meshes_.contains(key)) changed_.insert(key);
    }
    std::size_t sent = 0;
    // Those made again first, so that digging shows at once...
    for (auto it = changed_.begin(); it != changed_.end() && sent < kUploadsPerFrame;) {
        if (const auto mesh = world.store().find_mesh(*it); mesh && meshes_.contains(*it)) {
            upload(*it, *mesh);
            ++sent;
        }
        it = changed_.erase(it);
    }
    // ...then those picked that are not on the GPU, the nearest first, then
    // the backdrop (what stands in when turning).
    ++frame_;
    waiting_ = 0;
    const auto send = [&](const std::vector<ChunkKey>& keys, bool count) {
        for (const ChunkKey& key : keys) {
            if (const auto it = meshes_.find(key); it != meshes_.end()) {
                it->second.used = frame_;
                continue;
            }
            const auto mesh = world.store().find_mesh(key);
            if (!mesh) continue;
            if (sent < kUploadsPerFrame) {
                upload(key, *mesh);
                meshes_[key].used = frame_;
                ++sent;
            } else if (count) {
                ++waiting_;
            }
        }
    };
    send(world.picked(), true);
    send(world.backdrop(), false);
    for (const ChunkKey& key : world.drawn()) {
        if (const auto it = meshes_.find(key); it != meshes_.end()) it->second.used = frame_;
    }
    // Neither picked, drawn nor of the backdrop: kept while they fit (for
    // turning back), the least recently used gone first.
    if (bytes_ <= kKeptBytes) return;
    std::vector<std::pair<std::uint64_t, ChunkKey>> old;
    for (const auto& [key, mesh] : meshes_) {
        if (mesh.used != frame_) old.emplace_back(mesh.used, key);
    }
    std::sort(old.begin(), old.end());
    for (const auto& [used, key] : old) {
        if (bytes_ <= kKeptBytes) break;
        const auto it = meshes_.find(key);
        bytes_ -= it->second.bytes;
        release(it->second);
        changed_.erase(key);
        meshes_.erase(it);
    }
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
    for (const ChunkKey& key : world.drawn()) {
        const auto found = meshes_.find(key);
        if (found == meshes_.end() || found->second.array == 0) continue;
        const GpuMesh& mesh = found->second;
        const int count = water ? mesh.translucent : mesh.opaque;
        if (count == 0) continue;
        set(offset_, mesh.origin - camera.eye);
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

    const Vec3 sky = sky_color(world, camera, light);
    const double over_sea = camera.eye.length() - world.terrain().sea_radius();
    const double day = std::clamp((dot(camera.eye.normalized(), light.sun) + 0.1) / 0.25, 0.0, 1.0);
    const std::array<float, 4> under{kWaterColor[0] * static_cast<float>(0.3 + 0.6 * day),
                                     kWaterColor[1] * static_cast<float>(0.3 + 0.6 * day),
                                     kWaterColor[2] * static_cast<float>(0.3 + 0.6 * day),
                                     underwater ? static_cast<float>(kWaterSigma) : 0.0f};
    const Vec3 clear = underwater ? Vec3{under[0], under[1], under[2]} : sky;

    rlEnableFramebuffer(scene_);
    rlViewport(0, 0, width, height);
    const auto byte = [](double v) { return static_cast<unsigned char>(std::clamp(v, 0.0, 1.0) * 255.0 + 0.5); };
    rlClearColor(byte(clear.x), byte(clear.y), byte(clear.z), 255);
    rlEnableDepthMask();
    rlClearScreenBuffers();

    rlEnableShader(shader_.id);
    rlSetUniformMatrix(view_proj_, to_matrix(view_projection(camera, static_cast<double>(width) / height)));
    set(eye_world_, camera.eye);
    const auto wrap = [](double v) { return v - 4096.0 * std::floor(v / 4096.0); };
    set(eye_grain_, Vec3{wrap(camera.eye.x), wrap(camera.eye.y), wrap(camera.eye.z)});
    set(sea_radius_, static_cast<float>(world.terrain().sea_radius()));
    set(sun_dir_, light.sun);
    set(sky_, sky);
    set(fog_, static_cast<float>(60'000.0 + 3.0 * std::max(0.0, over_sea)));
    set(log_far_, static_cast<float>(std::log2(1.0 + kFar)));
    rlSetUniform(underwater_, under.data(), RL_SHADER_UNIFORM_VEC4, 1);
    set(water_color_, kWaterColor);
    rlSetUniform(material_colors_, kMaterialColors.data(), RL_SHADER_UNIFORM_VEC3, 16);
    set(water_sigma_, static_cast<float>(kWaterSigma));
    const std::array<float, 2> screen{static_cast<float>(width), static_cast<float>(height)};
    rlSetUniform(screen_, screen.data(), RL_SHADER_UNIFORM_VEC2, 1);

    // The ground.
    set(mode_, 0);
    rlEnableDepthTest();
    rlEnableBackfaceCulling();
    rlDisableColorBlend();
    draw_pass(world, camera, false);

    // The water, over it: its own framebuffer reads the depths of the other.
    rlEnableFramebuffer(water_);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    set(opaque_depth_, 1);
    set(mode_, 1);
    draw_pass(world, camera, true);
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);

    // As raylib leaves them, then the picture into the window.
    rlDisableShader();
    rlDisableFramebuffer();
    rlEnableDepthMask();
    rlDisableDepthTest();
    rlEnableBackfaceCulling();
    rlViewport(0, 0, width, height);
    const Texture2D picture{color_, width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    const float w = static_cast<float>(GetScreenWidth());
    const float h = static_cast<float>(GetScreenHeight());
    DrawTexturePro(picture, {0.0f, 0.0f, static_cast<float>(width), -static_cast<float>(height)}, {0.0f, 0.0f, w, h},
                   {0.0f, 0.0f}, 0.0f, WHITE);
}

}  // namespace sphorex::viewer
