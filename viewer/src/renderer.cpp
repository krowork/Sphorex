#include "renderer.hpp"

#include "atmosphere.hpp"
#include "gl_calls.hpp"
#include "shaders.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace sphorex::viewer {

namespace {

/// Where the shader of the faces looks for the shadows: the colours are in the first.
constexpr int kShadowSlot = 1;
constexpr int kCloudShadowSlot = 2;
constexpr int kStarSlot = 3;

/// What draw_cloud_faces() draws at once, as the shader knows it.
enum CloudPart { kCloudWalls = 0, kCloudTops = 1, kCloudBottoms = 2 };

/// The streaks of the rain and the snow on its walls: a tile of their
/// texture is this many cells high (of the lowest one), and half as wide.
constexpr double kStreakTileShells = 2.0;
/// Frames per second of their animation (those of the GIFs).
constexpr double kStreakFps = 25.0;
/// Those of tiles that look lower than this (rad) are not drawn.
constexpr double kStreakLeastSize = 0.004;
constexpr int kRainSlot = 4;
constexpr int kSnowSlot = 5;

/// Clouds seen denser than their colours hide what is behind their faces from
/// this opacity on.
constexpr float kHidingOpacity = 0.6f;

/// The triangles of a wall, then those of a top and then those of a bottom,
/// with k segments per edge. Vertices of a wall: 2s + (0 inner, 1 outer), s
/// along it. Of a cap: (k + 1)i + j, towards the corners b and c.
std::vector<std::uint16_t> cloud_indices(int k) {
    std::vector<std::uint16_t> indices;
    auto triangle = [&](int a, int b, int c) {
        for (const int v : {a, b, c}) indices.push_back(static_cast<std::uint16_t>(v));
    };
    for (int s = 0; s < k; ++s) {
        triangle(2 * s, 2 * s + 2, 2 * s + 3);
        triangle(2 * s, 2 * s + 3, 2 * s + 1);
    }
    for (const bool top : {true, false}) {
        auto cap = [&](int a, int b, int c) { top ? triangle(a, b, c) : triangle(a, c, b); };
        for (int i = 0; i < k; ++i) {
            for (int j = 0; i + j < k; ++j) {
                const int v = (k + 1) * i + j, next = v + k + 1;
                cap(v, next, v + 1);
                if (i + j + 1 < k) cap(next, next + 1, v + 1);
            }
        }
    }
    return indices;
}

/// Vertex of the cells' triangles, as shaders/faces.vert takes it.
struct FaceVertex {
    float x, y, z;
    std::uint32_t normal;  ///< 10 bits per coordinate (GL_INT_2_10_10_10_REV)
    float cell;            ///< index of its cell (a float, as raylib's attributes)
};
static_assert(sizeof(FaceVertex) == 20);
constexpr int kPackedNormal = 0x8D9F;  // GL_INT_2_10_10_10_REV, which rlgl does not name

std::uint32_t pack_normal(const float* n) {
    std::uint32_t packed = 0;
    for (int k = 0; k < 3; ++k) {
        const auto x = static_cast<std::int32_t>(std::lround(std::clamp(n[k], -1.0f, 1.0f) * 511.0f));
        packed |= (static_cast<std::uint32_t>(x) & 0x3FFu) << (10 * k);
    }
    return packed;
}

/// The triangles are culled in this many blocks, of at least so many each.
constexpr std::size_t kFaceBlocks = 1536;
constexpr std::size_t kMinBlockTriangles = 64;

Matrix world_to_clip() { return MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()); }

/// From a matrix by columns, as raylib names its elements.
Matrix to_matrix(const std::array<float, 16>& m) {
    return {m[0], m[4], m[8], m[12], m[1], m[5], m[9], m[13], m[2], m[6], m[10], m[14], m[3], m[7], m[11], m[15]};
}

/// Makes a texture the one that the shaders' only sampler reads.
void use_texture(unsigned int texture) {
    rlActiveTextureSlot(0);  // where a sampler that is not set looks
    rlEnableTexture(texture);
}

/// Calls draw(first, count) for the ranges of the blocks in sight, joining
/// those that follow each other.
template <class Blocks, class GetRange, class Draw>
void draw_in_sight(const Blocks& blocks, const std::vector<bool>& in_sight, GetRange&& range, Draw&& draw) {
    int first = 0, count = 0;
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (!in_sight[i]) continue;
        const auto [block_first, block_count] = range(blocks[i]);
        if (count > 0 && block_first != first + count) {
            draw(first, count);
            count = 0;
        }
        if (count == 0) first = block_first;
        count += block_count;
    }
    if (count > 0) draw(first, count);
}

template <class Blocks>
std::vector<bool> blocks_in_sight(const Blocks& blocks, const View& view) {
    std::vector<bool> in_sight(blocks.size());
    for (std::size_t i = 0; i < blocks.size(); ++i) in_sight[i] = view.sees(blocks[i].patch);
    return in_sight;
}

template <class Blocks>
std::vector<bool> blocks_casting(const Blocks& blocks, const ShadowBox& box) {
    std::vector<bool> casting(blocks.size());
    for (std::size_t i = 0; i < blocks.size(); ++i) casting[i] = box.casts(blocks[i].patch);
    return casting;
}

/// Cells per row of the texture of their colours, and columns per row of the
/// texture of their corners: within the size every GPU allows.
constexpr int kCellsPerRow = 2048;
constexpr int kColumnsPerRow = 1024;
static_assert(kMaxVisibleCells < (1u << 24));  // an index is exact as a float

int rows(std::size_t count, int per_row) {
    const auto width = static_cast<std::size_t>(per_row);
    return std::max(1, static_cast<int>((count + width - 1) / width));
}

/// Sets the first texels of an RGBA8 texture kCellsPerRow wide.
void update_texels(unsigned int texture, const std::vector<Rgba>& colors) {
    const int full = static_cast<int>(colors.size() / kCellsPerRow);
    const int rest = static_cast<int>(colors.size() % kCellsPerRow);
    constexpr int format = RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    if (full > 0) rlUpdateTexture(texture, 0, 0, kCellsPerRow, full, format, colors.data());
    if (rest > 0) {
        const Rgba* last_row = &colors[colors.size() - static_cast<std::size_t>(rest)];
        rlUpdateTexture(texture, 0, full, rest, 1, format, last_row);
    }
}

}  // namespace

void SceneRenderer::LitShader::load(const char* vertex_code, const char* fragment_code) {
    shader = LoadShaderFromMemory(vertex_code, fragment_code);
    view_pos_loc = GetShaderLocation(shader, "viewPos");
    sun_dir_loc = GetShaderLocation(shader, "sunDir");
    light_mode_loc = GetShaderLocation(shader, "lightMode");
    flux_scale_loc = GetShaderLocation(shader, "fluxScale");
    air_loc = GetShaderLocation(shader, "air");
    sky_zenith_loc = GetShaderLocation(shader, "skyZenith");
    sky_horizon_loc = GetShaderLocation(shader, "skyHorizon");
    sky_glow_loc = GetShaderLocation(shader, "skyGlow");
    horizon_dip_loc = GetShaderLocation(shader, "horizonDip");
    skylight_loc = GetShaderLocation(shader, "skylightStrength");
    air_shell_loc = GetShaderLocation(shader, "airShell");
    moon_ball_loc = GetShaderLocation(shader, "moonBall");
    star_angle_loc = GetShaderLocation(shader, "starAngle");
}

namespace {

/// The colours of the sky over an eye at `eye` (scene frame), as the shaders draw it.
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

}  // namespace

void SceneRenderer::LitShader::set(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const {
    const float view_pos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader, view_pos_loc, view_pos, SHADER_UNIFORM_VEC3);
    const int mode = static_cast<int>(lighting.mode);
    SetShaderValue(shader, light_mode_loc, &mode, SHADER_UNIFORM_INT);
    const float sun[3] = {static_cast<float>(lighting.star_direction.x), static_cast<float>(lighting.star_direction.y),
                          static_cast<float>(lighting.star_direction.z)};
    SetShaderValue(shader, sun_dir_loc, sun, SHADER_UNIFORM_VEC3);
    const float flux_scale = static_cast<float>(lighting.flux_scale);
    SetShaderValue(shader, flux_scale_loc, &flux_scale, SHADER_UNIFORM_FLOAT);
    const Lighting::MoonLook& moon = lighting.moon;
    const bool moon_shown = lighting.mode == Lighting::Mode::Star && moon.radius > 0.0;
    const float ball[4] = {static_cast<float>(moon.centre.x), static_cast<float>(moon.centre.y),
                           static_cast<float>(moon.centre.z), moon_shown ? static_cast<float>(moon.radius) : 0.0f};
    SetShaderValue(shader, moon_ball_loc, ball, SHADER_UNIFORM_VEC4);
    const float star_angle = static_cast<float>(lighting.star_angle);
    SetShaderValue(shader, star_angle_loc, &star_angle, SHADER_UNIFORM_FLOAT);

    const float air = static_cast<float>(lighting.air);
    SetShaderValue(shader, air_loc, &air, SHADER_UNIFORM_FLOAT);
    if (lighting.air <= 0.0) return;
    auto set_vec3 = [&](int location, const Vec3& v) {
        const float values[3] = {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
        SetShaderValue(shader, location, values, SHADER_UNIFORM_VEC3);
    };
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    const float horizon_dip = static_cast<float>(atmosphere.horizon_dip(eye.length()));
    SetShaderValue(shader, horizon_dip_loc, &horizon_dip, SHADER_UNIFORM_FLOAT);
    const float skylight = static_cast<float>(lighting.air_look.skylight);
    SetShaderValue(shader, skylight_loc, &skylight, SHADER_UNIFORM_FLOAT);
    const SkyColors sky = sky_over(eye, lighting, atmosphere);
    set_vec3(sky_zenith_loc, sky.zenith);
    set_vec3(sky_horizon_loc, sky.horizon);
    set_vec3(sky_glow_loc, sky.glow);
    set_vec3(air_shell_loc, {atmosphere.floor, atmosphere.thickness, atmosphere.extinction});
}

void SceneRenderer::Buffer::release() {
    if (array != 0) rlUnloadVertexArray(array);
    if (buffer != 0) rlUnloadVertexBuffer(buffer);
    array = buffer = 0;
}

SceneRenderer::SceneRenderer() {
    // The shaders are in viewer/shaders, embedded at build time (shaders.hpp).
    // Those without a #version line of their own go after light.glsl, which
    // they use, and after the #defines they need.
    const std::string lit = std::string("#version 330\n") + shaders::light_glsl;
    const std::string boxes = "#define SHADOW_BOXES " + std::to_string(kShadowBoxes) + "\n";
    face_shader_.load(shaders::faces_vert, (lit + boxes + shaders::faces_frag).c_str());
    shadows_loc_ = GetShaderLocation(face_shader_.shader, "shadows");
    shadow_clips_loc_ = GetShaderLocation(face_shader_.shader, "shadowClips");
    shadow_texels_loc_ = GetShaderLocation(face_shader_.shader, "shadowTexels");
    // Even without shadows: samplers of two kinds cannot look at the same slot.
    SetShaderValue(face_shader_.shader, GetShaderLocation(face_shader_.shader, "shadowMap"), &kShadowSlot,
                   SHADER_UNIFORM_INT);
    SetShaderValue(face_shader_.shader, GetShaderLocation(face_shader_.shader, "cloudMap"), &kCloudShadowSlot,
                   SHADER_UNIFORM_INT);
    shadow_shader_ = LoadShaderFromMemory(shaders::edges_vert, shaders::shadow_frag);
    std::string cloud_code = lit + shaders::clouds_vert;
    const std::string max_boundaries = "MAX_BOUNDARIES";
    cloud_code.replace(cloud_code.find(max_boundaries), max_boundaries.size(), std::to_string(kMaxShells + 1));
    auto define = [](const char* name, double value) {
        return std::string("#define ") + name + " " + std::to_string(value) + "\n";
    };
    const std::string streak_defines = define("STREAK_TILE_SHELLS", kStreakTileShells) +
                                       define("STREAK_FPS", kStreakFps) +
                                       define("STREAK_LEAST_SIZE", kStreakLeastSize);
    cloud_code.insert(cloud_code.find('\n') + 1, streak_defines);
    std::string cloud_fragment = lit + shaders::clouds_frag;
    cloud_fragment.insert(cloud_fragment.find('\n') + 1, streak_defines);
    cloud_shader_.load(cloud_code.c_str(), cloud_fragment.c_str());
    segments_loc_ = GetShaderLocation(cloud_shader_.shader, "segments");
    part_loc_ = GetShaderLocation(cloud_shader_.shader, "part");
    radii_loc_ = GetShaderLocation(cloud_shader_.shader, "radii");
    fade_loc_ = GetShaderLocation(cloud_shader_.shader, "fade");
    density_loc_ = GetShaderLocation(cloud_shader_.shader, "density");
    least_opacity_loc_ = GetShaderLocation(cloud_shader_.shader, "leastOpacity");
    color_share_loc_ = GetShaderLocation(cloud_shader_.shader, "colorShare");
    streak_share_loc_ = GetShaderLocation(cloud_shader_.shader, "streakShare");
    streak_time_loc_ = GetShaderLocation(cloud_shader_.shader, "streakTime");
    rain_frames_loc_ = GetShaderLocation(cloud_shader_.shader, "rainFrames");
    snow_frames_loc_ = GetShaderLocation(cloud_shader_.shader, "snowFrames");
    SetShaderValue(cloud_shader_.shader, GetShaderLocation(cloud_shader_.shader, "rainMap"), &kRainSlot, SHADER_UNIFORM_INT);
    SetShaderValue(cloud_shader_.shader, GetShaderLocation(cloud_shader_.shader, "snowMap"), &kSnowSlot, SHADER_UNIFORM_INT);
    edge_shader_.load(shaders::edges_vert, (lit + shaders::edges_frag).c_str());
    edge_color_loc_ = GetShaderLocation(edge_shader_.shader, "edgeColor");
    sky_shader_.load(shaders::sky_vert, (lit + shaders::sky_frag).c_str());
    ahead_loc_ = GetShaderLocation(sky_shader_.shader, "ahead");
    right_loc_ = GetShaderLocation(sky_shader_.shader, "right");
    above_loc_ = GetShaderLocation(sky_shader_.shader, "above");
    stars_loc_ = GetShaderLocation(sky_shader_.shader, "stars");
    star_axes_loc_ = GetShaderLocation(sky_shader_.shader, "starAxes");
    SetShaderValue(sky_shader_.shader, GetShaderLocation(sky_shader_.shader, "starMap"), &kStarSlot, SHADER_UNIFORM_INT);
    moon_shader_.load(shaders::sky_vert, (lit + shaders::moon_frag).c_str());
    moon_ahead_loc_ = GetShaderLocation(moon_shader_.shader, "ahead");
    moon_right_loc_ = GetShaderLocation(moon_shader_.shader, "right");
    moon_above_loc_ = GetShaderLocation(moon_shader_.shader, "above");
    moon_mvp_loc_ = GetShaderLocation(moon_shader_.shader, "mvp");
    moon_axes_loc_ = GetShaderLocation(moon_shader_.shader, "moonAxes");
    moon_albedo_loc_ = GetShaderLocation(moon_shader_.shader, "moonAlbedo");
    planet_radius_loc_ = GetShaderLocation(moon_shader_.shader, "planetRadius");
    sky_array_ = rlLoadVertexArray();
}

SceneRenderer::~SceneRenderer() {
    for (Buffer* buffer : {&faces_, &edges_, &clouds_.caps, &clouds_.walls, &rain_.caps, &rain_.walls,
                            &high_.caps, &high_.walls}) buffer->release();
    if (cloud_indices_ != 0) rlUnloadVertexBuffer(cloud_indices_);
    rlUnloadTexture(color_texture_);
    rlUnloadTexture(corner_texture_);
    shadow_map_.release();
    UnloadShader(shadow_shader_);
    for (Texture2D* t : {&stars_, &rain_streaks_.texture, &snow_streaks_.texture}) {
        if (t->id != 0) UnloadTexture(*t);
    }
    rlUnloadVertexArray(sky_array_);
    UnloadShader(sky_shader_.shader);
    UnloadShader(moon_shader_.shader);
    UnloadShader(edge_shader_.shader);
    UnloadShader(cloud_shader_.shader);
    UnloadShader(face_shader_.shader);
}

void SceneRenderer::upload(const Scene& scene) {
    upload_faces(scene);
    rlUnloadTexture(color_texture_);
    color_count_ = scene.colors.size();
    color_texture_ = rlLoadTexture(nullptr, kCellsPerRow, rows(color_count_, kCellsPerRow),
                                   RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    update_colors(scene);
    upload_columns(scene);
}

void SceneRenderer::upload_faces(const Scene& scene) {
    faces_.release();
    face_blocks_.clear();
    highest_ = 0.0;
    opaque_radius_ = opaque_radius(scene);
    if (scene.positions.empty()) return;

    std::vector<FaceVertex> vertices;
    vertices.reserve(scene.triangle_count() * 3);
    for (std::size_t c = 0; c < scene.cells.size(); ++c) {
        const SceneCell& cell = scene.cells[c];
        const std::size_t first = 3 * cell.first_triangle;
        for (std::size_t v = first; v < first + 3 * cell.triangle_count; ++v) {
            const float* p = &scene.positions[3 * v];
            vertices.push_back({p[0], p[1], p[2], pack_normal(&scene.normals[3 * v]), static_cast<float>(c)});
        }
    }
    const std::size_t step = 3 * std::max(kMinBlockTriangles, scene.triangle_count() / kFaceBlocks + 1);
    for (std::size_t first = 0; first < vertices.size(); first += step) {
        const std::size_t count = std::min(step, vertices.size() - first);
        const Patch patch = point_patch(std::span(scene.positions).subspan(3 * first, 3 * count));
        face_blocks_.push_back({patch, {static_cast<int>(first), static_cast<int>(count)}});
        highest_ = std::max(highest_, patch.highest);
    }

    faces_.array = rlLoadVertexArray();
    rlEnableVertexArray(faces_.array);
    constexpr int stride = sizeof(FaceVertex);
    faces_.buffer = rlLoadVertexBuffer(vertices.data(), static_cast<int>(vertices.size()) * stride, false);
    rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, offsetof(FaceVertex, x));
    rlSetVertexAttribute(1, 4, kPackedNormal, true, stride, offsetof(FaceVertex, normal));
    rlSetVertexAttribute(2, 1, RL_FLOAT, false, stride, offsetof(FaceVertex, cell));
    for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
    rlDisableVertexArray();
}

void SceneRenderer::update_colors(const Scene& scene) {
    if (scene.colors.size() != color_count_) return;  // not the uploaded cells
    update_texels(color_texture_, scene.colors);
}

void SceneRenderer::upload_columns(const Scene& scene) {
    rlUnloadTexture(corner_texture_);
    corner_texture_ = 0;
    radii_.clear();
    cones_.clear();
    if (!scene.planet) return;
    const auto& columns = scene.planet->columns();
    const int height = rows(columns.size(), kColumnsPerRow);
    std::vector<float> texels;  // rgba; GPUs pad rgb
    texels.reserve(static_cast<std::size_t>(height) * kColumnsPerRow * 12);
    for (const terrain::Column& column : columns) {
        const SphericalTri& t = column.surface.tri;
        for (const Vec3& corner : {t.a.normalized(), t.b.normalized(), t.c.normalized()}) {
            for (const double x : {corner.x, corner.y, corner.z, 0.0}) texels.push_back(static_cast<float>(x));
        }
    }
    texels.resize(static_cast<std::size_t>(height) * kColumnsPerRow * 12);
    corner_texture_ = rlLoadTexture(texels.data(), 3 * kColumnsPerRow, height,
                                    RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
    const RadialLayers& layers = scene.planet->grid().layers();
    for (std::uint32_t s = 0; s <= layers.num_shells(); ++s) radii_.push_back(static_cast<float>(layers.boundary(s)));

    const std::size_t block_columns = cloud_block_columns(columns.size());
    std::vector<float> corners;
    for (std::size_t first = 0; first < columns.size(); first += block_columns) {
        corners.clear();
        for (std::size_t c = first; c < first + block_columns; ++c) {
            for (std::size_t i = 0; i < 12; ++i) {
                if (i % 4 != 3) corners.push_back(texels[12 * c + i]);
            }
        }
        const Patch patch = point_patch(corners);
        cones_.push_back({patch.direction, patch.angle});
    }
}

void SceneRenderer::upload_clouds(const CloudLayer& layer) {
    if (const int segments = std::max(1, layer.tessellation); segments != cloud_segments_) {
        cloud_segments_ = segments;
        if (cloud_indices_ != 0) rlUnloadVertexBuffer(cloud_indices_);
        const std::vector<std::uint16_t> indices = cloud_indices(segments);
        cloud_indices_ = rlLoadVertexBufferElement(
            indices.data(), static_cast<int>(indices.size() * sizeof(std::uint16_t)), false);
    }
    upload_cloud_faces(layer, clouds_);
    upload_cloud_faces(layer.rain, rain_);
    upload_cloud_faces(layer.high, high_);
}

void SceneRenderer::upload_cloud_faces(const CloudFaces& faces, CloudBuffers& buffers) const {
    auto upload = [&](const std::vector<CloudFace>& from, Buffer& to) {
        to.release();
        if (from.empty()) return;
        to.array = rlLoadVertexArray();
        rlEnableVertexArray(to.array);
        rlEnableVertexBufferElement(cloud_indices_);  // the vertex array keeps it
        to.buffer = rlLoadVertexBuffer(from.data(), static_cast<int>(from.size() * sizeof(CloudFace)), false);
        for (unsigned int location = 0; location < 4; ++location) {
            rlEnableVertexAttribute(location);
            rlSetVertexAttributeDivisor(location, 1);
        }
        rlDisableVertexArray();
    };
    upload(faces.caps, buffers.caps);
    upload(faces.walls, buffers.walls);
    buffers.blocks.clear();
    CloudFaces::Block before;
    for (std::size_t b = 0; b < faces.blocks.size() && b < cones_.size(); ++b) {
        const CloudFaces::Block& block = faces.blocks[b];
        auto range = [](std::uint32_t first, std::uint32_t end) {
            return Range{static_cast<int>(first), static_cast<int>(end - first)};
        };
        if (block.first < block.end) {
            const auto& [direction, angle] = cones_[b];
            buffers.blocks.push_back({cone_patch(direction, angle, radii_[block.first], radii_[block.end]),
                                      range(before.caps_end, block.caps_end),
                                      range(before.walls_end, block.walls_end), block.end - block.first});
        }
        before = block;
    }
}

void SceneRenderer::upload_edges(const SceneEdges& edges) {
    edges_.release();
    edge_blocks_.clear();
    exposed_edge_blocks_ = 0;
    if (edges.points.empty()) return;
    std::vector<float> positions;
    positions.reserve(edges.points.size() * 3);
    for (const Vec3& p : edges.points) {
        for (const double x : {p.x, p.y, p.z}) positions.push_back(static_cast<float>(x));
    }
    auto add_blocks = [&](std::size_t first, std::size_t end) {
        constexpr std::size_t kPoints = 2 * 256;
        for (; first < end; first += kPoints) {
            const std::size_t count = std::min(kPoints, end - first);
            edge_blocks_.push_back({point_patch(std::span(positions).subspan(3 * first, 3 * count)),
                                    {static_cast<int>(first), static_cast<int>(count)}});
        }
    };
    add_blocks(0, edges.exposed);
    exposed_edge_blocks_ = edge_blocks_.size();
    add_blocks(edges.exposed, edges.points.size());

    edges_.array = rlLoadVertexArray();
    rlEnableVertexArray(edges_.array);
    edges_.buffer = rlLoadVertexBuffer(positions.data(), static_cast<int>(positions.size() * sizeof(float)), false);
    const auto location = static_cast<unsigned int>(edge_shader_.shader.locs[SHADER_LOC_VERTEX_POSITION]);
    rlSetVertexAttribute(location, 3, RL_FLOAT, false, 0, 0);
    rlEnableVertexAttribute(location);
    rlDisableVertexArray();
}

void SceneRenderer::draw_edges(const Camera3D& camera, Color color, bool faces, const Lighting& lighting) {
    if (edges_.array == 0) return;
    rlDrawRenderBatchActive();  // what is batched goes under them
    const Vector4 rgba = ColorNormalize(color);
    edge_shader_.set(camera, lighting, atmosphere(lighting));
    SetShaderValue(edge_shader_.shader, edge_color_loc_, &rgba, SHADER_UNIFORM_VEC4);
    rlEnableShader(edge_shader_.shader.id);
    rlSetUniformMatrix(edge_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
    rlEnableVertexArray(edges_.array);
    rlDisableColorBlend();  // blending on several samples per pixel costs far more than the lines
    View seen = view(camera);
    if (!faces) seen.opaque_radius = 0.0;  // nothing hides the far side
    const auto blocks = std::span(edge_blocks_).first(faces ? exposed_edge_blocks_ : edge_blocks_.size());
    draw_in_sight(blocks, blocks_in_sight(blocks, seen), [](const Block& b) { return b.vertices; }, draw_line_array);
    rlEnableColorBlend();
    rlDisableVertexArray();
    rlDisableShader();
}

View SceneRenderer::view(const Camera3D& camera) const {
    const float16 clip = MatrixToFloatV(world_to_clip());
    // From within the cells the near ones do not hide the others.
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    return View(eye, clip.v, outside(camera) ? opaque_radius_ : 0.0);
}

bool SceneRenderer::outside(const Camera3D& camera) const {
    // The nearest are clipped, which would open the cells right before the camera.
    return Vector3Length(camera.position) > highest_ + 2.0 * rlGetCullDistanceNear();
}

void SceneRenderer::ShadowMap::load() {
    if (tried) return;
    tried = true;
    depths = rlLoadTextureDepth(kShadowBoxes * kTexels, kTexels, false);
    const unsigned int cloud_depths = rlLoadTextureDepth(kShadowBoxes * kCloudTexels, kCloudTexels, false);
    clouds = rlLoadTexture(nullptr, kShadowBoxes * kCloudTexels, kCloudTexels, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    if (depths != 0) compare_depths(depths);
    rlTextureParameters(clouds, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(clouds, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);

    framebuffer = rlLoadFramebuffer();
    rlEnableFramebuffer(framebuffer);
    draw_only_depths();
    rlFramebufferAttach(framebuffer, depths, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    usable = depths != 0 && rlFramebufferComplete(framebuffer);

    cloud_framebuffer = rlLoadFramebuffer();
    rlFramebufferAttach(cloud_framebuffer, clouds, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(cloud_framebuffer, cloud_depths, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    usable = usable && clouds != 0 && cloud_depths != 0 && rlFramebufferComplete(cloud_framebuffer);
    rlDisableFramebuffer();
}

void SceneRenderer::ShadowMap::release() {
    // With their depths.
    if (framebuffer != 0) rlUnloadFramebuffer(framebuffer);
    if (cloud_framebuffer != 0) rlUnloadFramebuffer(cloud_framebuffer);
    rlUnloadTexture(clouds);
}

void SceneRenderer::cast_shadows(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds,
                                 double fade) {
    shadow_map_.load();
    if (!shadow_map_.usable || faces_.array == 0) return;
    constexpr int kTexels = ShadowMap::kTexels;
    shadow_boxes_ = shadow_boxes(eye, eye_height, star_direction, opaque_radius_, highest_, kTexels);
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(shadow_map_.framebuffer);
    rlEnableDepthTest();
    rlClearScreenBuffers();
    rlEnableShader(shadow_shader_.id);
    rlEnableVertexArray(faces_.array);
    for (int i = 0; i < kShadowBoxes; ++i) {
        const ShadowBox& box = shadow_boxes_[static_cast<std::size_t>(i)];
        rlViewport(i * kTexels, 0, kTexels, kTexels);
        rlSetUniformMatrix(shadow_shader_.locs[SHADER_LOC_MATRIX_MVP], to_matrix(box.clip));
        draw_in_sight(face_blocks_, blocks_casting(face_blocks_, box), [](const Block& b) { return b.vertices; },
                      [](int first, int count) { rlDrawVertexArray(first, count); });
    }
    rlDisableVertexArray();
    rlDisableShader();

    rlEnableFramebuffer(shadow_map_.cloud_framebuffer);
    rlClearColor(255, 255, 255, 255);  // all goes through
    rlClearScreenBuffers();
    if (clouds && corner_texture_ != 0 && (!clouds_.blocks.empty() || !high_.blocks.empty())) {
        cast_cloud_shadows(fade);
    }
    rlDisableDepthTest();
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
}

void SceneRenderer::cast_cloud_shadows(double fade) const {
    // Against the depths of the faces: the clouds behind them cast nothing on them.
    constexpr int kTexels = ShadowMap::kTexels, kCloudTexels = ShadowMap::kCloudTexels;
    constexpr int kDepthBit = 0x100;  // GL_DEPTH_BUFFER_BIT, which rlgl does not name
    rlBindFramebuffer(RL_READ_FRAMEBUFFER, shadow_map_.framebuffer);
    rlBlitFramebuffer(0, 0, kShadowBoxes * kTexels, kTexels, 0, 0, kShadowBoxes * kCloudTexels, kCloudTexels, kDepthBit);
    rlEnableFramebuffer(shadow_map_.cloud_framebuffer);
    rlDisableDepthMask();
    // Each takes its share of what those before it let through.
    rlSetBlendFactors(RL_ZERO, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    for (int i = 0; i < kShadowBoxes; ++i) {
        const ShadowBox& box = shadow_boxes_[static_cast<std::size_t>(i)];
        rlViewport(i * kCloudTexels, 0, kCloudTexels, kCloudTexels);
        begin_cloud_faces(to_matrix(box.clip), fade, 0.0);
        // Wherever it is day the star is over the clouds.
        const Vec3 far_away = box.star * (2.0 * static_cast<double>(radii_.back()));
        for (const CloudBuffers* layer : {&high_, &clouds_}) {
            draw_cloud_faces(*layer, blocks_casting(layer->blocks, box), far_away, false);
        }
        end_cloud_faces();
    }
    EndBlendMode();
    rlEnableDepthMask();
}

void SceneRenderer::set_shadows(double strength) const {
    const float shadows = shadow_map_.usable ? static_cast<float>(strength) : 0.0f;
    rlSetUniform(shadows_loc_, &shadows, RL_SHADER_UNIFORM_FLOAT, 1);
    if (shadows <= 0.0f) return;
    std::array<Matrix, kShadowBoxes> clips;
    std::array<float, kShadowBoxes> texels{};
    for (std::size_t i = 0; i < clips.size(); ++i) {
        clips[i] = to_matrix(shadow_boxes_[i].clip);
        texels[i] = static_cast<float>(shadow_boxes_[i].texel);
    }
    rlSetUniformMatrices(shadow_clips_loc_, clips.data(), kShadowBoxes);
    rlSetUniform(shadow_texels_loc_, texels.data(), RL_SHADER_UNIFORM_FLOAT, kShadowBoxes);
    rlActiveTextureSlot(kShadowSlot);
    rlEnableTexture(shadow_map_.depths);
    rlActiveTextureSlot(kCloudShadowSlot);
    rlEnableTexture(shadow_map_.clouds);
}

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

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting) {
    if (faces_.array == 0) return;
    face_shader_.set(camera, lighting, atmosphere(lighting));
    rlEnableShader(face_shader_.shader.id);
    rlSetUniformMatrix(face_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
    set_shadows(lighting.shadows);
    use_texture(color_texture_);
    rlEnableVertexArray(faces_.array);
    // What is drawn is closed, cut away or not: its back faces only show from within.
    if (!outside(camera)) rlDisableBackfaceCulling();
    rlDisableColorBlend();  // they are opaque
    draw_in_sight(face_blocks_, blocks_in_sight(face_blocks_, view(camera)), [](const Block& b) { return b.vertices; },
                  [](int first, int count) { rlDrawVertexArray(first, count); });
    rlEnableColorBlend();
    rlEnableBackfaceCulling();
    rlDisableVertexArray();
    rlDisableTexture();
    rlDisableShader();
}

void SceneRenderer::begin_cloud_faces(const Matrix& clip, double fade, double streak_seconds) const {
    rlEnableShader(cloud_shader_.shader.id);
    rlSetUniformMatrix(cloud_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], clip);
    rlSetUniform(segments_loc_, &cloud_segments_, RL_SHADER_UNIFORM_INT, 1);
    const auto faded = static_cast<float>(fade);
    rlSetUniform(fade_loc_, &faded, RL_SHADER_UNIFORM_FLOAT, 1);
    constexpr float kAsColored = 1.0f;
    rlSetUniform(density_loc_, &kAsColored, RL_SHADER_UNIFORM_FLOAT, 1);
    // The faces' colours and no streaks, unless draw_clouds() says otherwise.
    constexpr float kAll = 1.0f, kNone = 0.0f;
    rlSetUniform(color_share_loc_, &kAll, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(streak_share_loc_, &kNone, RL_SHADER_UNIFORM_FLOAT, 1);
    // Whole loops of the animations go away, to keep the time precise.
    const auto loop = static_cast<double>(std::max(1, rain_streaks_.frames * snow_streaks_.frames)) / kStreakFps;
    const auto time = static_cast<float>(std::fmod(streak_seconds, loop));
    rlSetUniform(streak_time_loc_, &time, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(rain_frames_loc_, &rain_streaks_.frames, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(snow_frames_loc_, &snow_streaks_.frames, RL_SHADER_UNIFORM_INT, 1);
    for (const auto& [slot, streaks] : {std::pair{kRainSlot, &rain_streaks_}, std::pair{kSnowSlot, &snow_streaks_}}) {
        if (streaks->texture.id == 0) continue;
        rlActiveTextureSlot(slot);
        rlEnableTexture(streaks->texture.id);
    }
    rlSetUniform(radii_loc_, radii_.data(), RL_SHADER_UNIFORM_FLOAT, static_cast<int>(radii_.size()));
    use_texture(corner_texture_);
}

void SceneRenderer::end_cloud_faces() const {
    for (const int slot : {kRainSlot, kSnowSlot}) {
        rlActiveTextureSlot(slot);
        rlDisableTexture();
    }
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();
}

void SceneRenderer::draw_cloud_faces(const CloudBuffers& buffers, std::vector<bool> in_sight, const Vec3& eye,
                                     bool both_sides) const {
    const int wall_indices = 6 * cloud_segments_, cap_indices = 3 * cloud_segments_ * cloud_segments_;
    auto draw = [&](const Buffer& buffer, int part, int first_index, int indices, auto&& range) {
        if (buffer.array == 0) return;
        rlSetUniform(part_loc_, &part, RL_SHADER_UNIFORM_INT, 1);
        rlEnableVertexArray(buffer.array);
        rlEnableVertexBuffer(buffer.buffer);
        draw_in_sight(buffers.blocks, in_sight, range, [&](int first, int count) {
            // OpenGL 3.3 always draws from the first instance: move the attributes instead.
            constexpr int stride = sizeof(CloudFace);
            const int start = first * stride;
            constexpr int color = offsetof(CloudFace, color), side = offsetof(CloudFace, side);
            constexpr int before = offsetof(CloudFace, before);
            rlSetVertexAttribute(0, 1, RL_FLOAT, false, stride, start);  // column
            rlSetVertexAttribute(1, 4, RL_UNSIGNED_BYTE, true, stride, start + color);
            rlSetVertexAttribute(2, 4, RL_UNSIGNED_BYTE, false, stride, start + side);
            rlSetVertexAttribute(3, 4, RL_UNSIGNED_BYTE, true, stride, start + before);
            rlDrawVertexArrayElementsInstanced(first_index, indices, nullptr, count);
        });
    };
    auto caps = [](const CloudBuffers::Block& b) { return b.caps; };
    // Over all the shells, the camera sees no cloud from below.
    if (eye.length() < static_cast<double>(radii_.back())) {
        draw(buffers.caps, kCloudBottoms, wall_indices + cap_indices, cap_indices, caps);
    }
    draw(buffers.caps, kCloudTops, wall_indices, cap_indices, caps);
    if (both_sides) rlDisableBackfaceCulling();  // their streaks; the shader leaves out the backs of the faces
    draw(buffers.walls, kCloudWalls, 0, wall_indices, [](const CloudBuffers::Block& b) { return b.walls; });
    if (both_sides) rlEnableBackfaceCulling();
    rlDisableVertexBuffer();
    rlDisableVertexArray();
}

void SceneRenderer::draw_clouds(const Camera3D& camera, const Lighting& lighting, bool clouds, bool rain,
                                double fade, double streak_seconds, double density, double surface) {
    const bool high = clouds && !high_.blocks.empty();
    clouds = clouds && !clouds_.blocks.empty();
    rain = rain && !rain_.blocks.empty();
    if (corner_texture_ == 0 || (!clouds && !rain && !high)) return;
    rlDrawRenderBatchActive();  // what is batched must be in the depth buffer first
    cloud_shader_.set(camera, lighting, atmosphere(lighting));
    // The voxels are closed, so only their front faces (one layer of cloud
    // per cell); translucent: tested against the depth but not written into it.
    rlEnableBackfaceCulling();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    begin_cloud_faces(world_to_clip(), fade, streak_seconds);
    const View seen = view(camera);
    auto draw_density = [&](double times) {
        const auto value = static_cast<float>(times);
        rlSetUniform(density_loc_, &value, RL_SHADER_UNIFORM_FLOAT, 1);
    };
    // From orbit the rain is a colour; on the surface, only its streaks.
    auto shares = [&](double color, double streaks) {
        const auto c = static_cast<float>(color), s = static_cast<float>(streaks);
        rlSetUniform(color_share_loc_, &c, RL_SHADER_UNIFORM_FLOAT, 1);
        rlSetUniform(streak_share_loc_, &s, RL_SHADER_UNIFORM_FLOAT, 1);
    };
    auto draw_rain = [&] {
        if (!rain) return;
        shares(1.0 - surface, surface);
        draw_density(1.0);
        draw_cloud_faces(rain_, blocks_in_sight(rain_.blocks, seen), seen.eye, true);
    };
    // The rain falls under the clouds, so from outside they are over it, and
    // from below it is before them.
    const bool from_outside = seen.eye.length() >= static_cast<double>(radii_.back());
    // The high clouds are over the others, thin: never thicker than one face each.
    auto draw_high = [&] {
        if (!high) return;
        shares(1.0, 0.0);
        draw_density(1.0);
        draw_cloud_faces(high_, blocks_in_sight(high_.blocks, seen), seen.eye, false);
    };
    if (from_outside) draw_rain();
    if (!from_outside) draw_high();
    if (clouds) {
        shares(1.0, 0.0);
        draw_density(density);
        const std::vector<bool> in_sight = blocks_in_sight(clouds_.blocks, seen);
        if (density > 1.0) {
            // The faces are in no order: the far ones would show over the near
            // ones. First, the depths of those that hide what is behind.
            auto leave_out = [&](float under) {
                rlSetUniform(least_opacity_loc_, &under, RL_SHADER_UNIFORM_FLOAT, 1);
            };
            leave_out(kHidingOpacity);
            rlColorMask(false, false, false, false);
            rlEnableDepthMask();
            draw_cloud_faces(clouds_, in_sight, seen.eye, false);
            rlDisableDepthMask();
            rlColorMask(true, true, true, true);
            leave_out(0.0f);
        }
        draw_cloud_faces(clouds_, in_sight, seen.eye, false);
    }
    if (from_outside) draw_high();
    if (!from_outside) draw_rain();
    end_cloud_faces();
    EndBlendMode();
    rlEnableDepthMask();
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
