// The renderer: its programs and buffers, the cells' faces and the edges.
#include "renderer.hpp"

#include "gl_calls.hpp"
#include "renderer_internal.hpp"
#include "shaders.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

}  // namespace sphorex::viewer::rendering

namespace sphorex::viewer {

using namespace rendering;

namespace {

using FaceVertex = SceneRenderer::Prepared::FaceVertex;
static_assert(sizeof(FaceVertex) == 24);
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
    capacity = 0;
}

SceneRenderer::SceneRenderer() {
    // The shaders are in viewer/shaders, embedded at build time (shaders.hpp).
    // Those without a #version line of their own go after light.glsl, which
    // they use, and after the #defines they need.
    const std::string lit = std::string("#version 330\n") + shaders::light_glsl;
    const std::string boxes = "#define SHADOW_BOXES " + std::to_string(kShadowBoxes) + "\n";
    auto define = [](const char* name, double value) {
        return std::string("#define ") + name + " " + std::to_string(value) + "\n";
    };
    const std::string water_defines = define("WATER_GLINT", kWaterGlint) +
                                      define("WATER_GLINT_POWER", kWaterGlintPower) +
                                      define("WATER_SHEEN", kWaterSheen) +
                                      define("WATER_SHEEN_POWER", kWaterSheenPower) +
                                      define("WATER_MOST_OPACITY", kWaterMostOpacity) +
                                      define("WATER_SHELL_OPACITY", kWaterShellOpacity);
    face_shader_.load(shaders::faces_vert, (lit + boxes + water_defines + shaders::faces_frag).c_str());
    water_pass_loc_ = GetShaderLocation(face_shader_.shader, "waterPass");
    underwater_loc_ = GetShaderLocation(face_shader_.shader, "underwater");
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
    const std::string streak_defines = define("STREAK_TILE_SHELLS", kStreakTileShells) +
                                       define("STREAK_FPS", kStreakFps) +
                                       define("STREAK_LEAST_SIZE", kStreakLeastSize);
    const std::string look_defines = define("CLOUD_WALL_SHARE", kCloudWallShare) +
                                     define("CLOUD_WALL_TOP_SHARE", kCloudWallTopShare) +
                                     define("CLOUD_RADIAL_LIGHT", kCloudRadialLight) +
                                     define("CLOUD_SUN_SHEEN", kCloudSunSheen) +
                                     define("CLOUD_SILVER_LINING", kCloudSilverLining) +
                                     define("CLOUD_FORWARD_G", kCloudForwardG) +
                                     define("CLOUD_HIDING_RAMP", kCloudHidingRamp);
    cloud_code.insert(cloud_code.find('\n') + 1, streak_defines + look_defines);
    std::string cloud_fragment = lit + shaders::clouds_frag;
    cloud_fragment.insert(cloud_fragment.find('\n') + 1, streak_defines);
    cloud_shader_.load(cloud_code.c_str(), cloud_fragment.c_str());
    segments_loc_ = GetShaderLocation(cloud_shader_.shader, "segments");
    part_loc_ = GetShaderLocation(cloud_shader_.shader, "part");
    radii_loc_ = GetShaderLocation(cloud_shader_.shader, "radii");
    fade_loc_ = GetShaderLocation(cloud_shader_.shader, "fade");
    cap_radius_loc_ = GetShaderLocation(cloud_shader_.shader, "capRadius");
    density_loc_ = GetShaderLocation(cloud_shader_.shader, "density");
    least_opacity_loc_ = GetShaderLocation(cloud_shader_.shader, "leastOpacity");
    color_share_loc_ = GetShaderLocation(cloud_shader_.shader, "colorShare");
    sheen_loc_ = GetShaderLocation(cloud_shader_.shader, "sheen");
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
    finish_clouds();  // its threads write into the buffers
    for (Buffer* buffer : {&faces_, &edges_, &clouds_.caps, &clouds_.walls, &rain_.caps, &rain_.walls,
                            &high_.caps, &high_.walls}) buffer->release();
    for (auto& spares : cloud_copy_.spares) {
        for (Buffer& spare : spares) spare.release();
    }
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

SceneRenderer::Prepared SceneRenderer::prepare(const Scene& scene) {
    Prepared out;
    out.opaque_radius = opaque_radius(scene);
    if (!scene.positions.empty()) {
        std::vector<FaceVertex>& vertices = out.vertices;
        vertices.reserve(scene.triangle_count() * 3);
        for (std::size_t c = 0; c < scene.cells.size(); ++c) {
            const SceneCell& cell = scene.cells[c];
            const std::size_t first = 3 * cell.first_triangle;
            for (std::size_t v = first; v < first + 3 * cell.triangle_count; ++v) {
                const float* p = &scene.positions[3 * v];
                vertices.push_back({p[0], p[1], p[2], pack_normal(&scene.normals[3 * v]), static_cast<float>(c),
                                    static_cast<float>(cell.water_shells)});
            }
        }
        // No block has both opaque faces and water.
        const std::size_t water = scene.first_water_cell < scene.cells.size()
                                      ? 3 * scene.cells[scene.first_water_cell].first_triangle
                                      : vertices.size();
        const std::size_t step = 3 * std::max(kMinBlockTriangles, scene.triangle_count() / kFaceBlocks + 1);
        auto add_blocks = [&](std::size_t first, std::size_t end) {
            for (; first < end; first += step) {
                const std::size_t count = std::min(step, end - first);
                const Patch patch = point_patch(std::span(scene.positions).subspan(3 * first, 3 * count));
                out.face_blocks.push_back({patch, {static_cast<int>(first), static_cast<int>(count)}});
                out.highest = std::max(out.highest, patch.highest);
            }
        };
        add_blocks(0, water);
        out.opaque_face_blocks = out.face_blocks.size();
        add_blocks(water, vertices.size());
    }
    if (scene.planet) {
        const auto& columns = scene.planet->columns();
        out.corner_rows = rows(columns.size(), kColumnsPerRow);
        std::vector<float>& texels = out.corner_texels;  // rgba; GPUs pad rgb
        texels.reserve(static_cast<std::size_t>(out.corner_rows) * kColumnsPerRow * 12);
        for (const terrain::Column& column : columns) {
            const SphericalTri& t = column.surface.tri;
            for (const Vec3& corner : {t.a.normalized(), t.b.normalized(), t.c.normalized()}) {
                for (const double x : {corner.x, corner.y, corner.z, 0.0}) texels.push_back(static_cast<float>(x));
            }
        }
        texels.resize(static_cast<std::size_t>(out.corner_rows) * kColumnsPerRow * 12);
        const RadialLayers& layers = scene.planet->grid().layers();
        for (std::uint32_t s = 0; s <= layers.num_shells(); ++s) out.radii.push_back(static_cast<float>(layers.boundary(s)));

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
            out.cones.push_back({patch.direction, patch.angle});
        }
    }
    return out;
}

void SceneRenderer::upload(const Scene& scene) { upload(scene, prepare(scene)); }

void SceneRenderer::upload(const Scene& scene, Prepared prepared) {
    upload_faces(prepared);
    rlUnloadTexture(color_texture_);
    color_count_ = scene.colors.size();
    color_texture_ = rlLoadTexture(nullptr, kCellsPerRow, rows(color_count_, kCellsPerRow),
                                   RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    update_colors(scene);
    upload_columns(prepared);
}

void SceneRenderer::upload_faces(Prepared& prepared) {
    faces_.release();
    face_blocks_ = std::move(prepared.face_blocks);
    opaque_face_blocks_ = prepared.opaque_face_blocks;
    ++faces_revision_;
    highest_ = prepared.highest;
    opaque_radius_ = prepared.opaque_radius;
    const std::vector<FaceVertex>& vertices = prepared.vertices;
    if (vertices.empty()) return;

    faces_.array = rlLoadVertexArray();
    rlEnableVertexArray(faces_.array);
    constexpr int stride = sizeof(FaceVertex);
    faces_.buffer = rlLoadVertexBuffer(vertices.data(), static_cast<int>(vertices.size()) * stride, false);
    rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, offsetof(FaceVertex, x));
    rlSetVertexAttribute(1, 4, kPackedNormal, true, stride, offsetof(FaceVertex, normal));
    rlSetVertexAttribute(2, 2, RL_FLOAT, false, stride, offsetof(FaceVertex, cell));
    for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
    rlDisableVertexArray();
}

void SceneRenderer::update_colors(const Scene& scene) {
    if (scene.colors.size() != color_count_) return;  // not the uploaded cells
    update_texels(color_texture_, scene.colors);
}

void SceneRenderer::upload_columns(Prepared& prepared) {
    rlUnloadTexture(corner_texture_);
    corner_texture_ = 0;
    radii_ = std::move(prepared.radii);
    cones_ = std::move(prepared.cones);
    if (prepared.corner_texels.empty()) return;
    corner_texture_ = rlLoadTexture(prepared.corner_texels.data(), 3 * kColumnsPerRow, prepared.corner_rows,
                                    RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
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
    // Also from among the cells, as on the surface: the ball lies under every
    // face, so the ground hides what is behind it from any eye above it (and
    // View::sees() hides nothing from an eye within it).
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    return View(eye, clip.v, opaque_radius_);
}

bool SceneRenderer::outside(const Camera3D& camera) const {
    // The nearest are clipped, which would open the cells right before the camera.
    return Vector3Length(camera.position) > highest_ + 2.0 * rlGetCullDistanceNear();
}

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting, bool colors) {
    if (faces_.array == 0) return;
    face_shader_.set(camera, lighting, atmosphere(lighting));
    rlEnableShader(face_shader_.shader.id);
    rlSetUniformMatrix(face_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
    set_shadows(lighting.shadows);
    const float underwater[4] = {static_cast<float>(kUnderwaterColor[0]), static_cast<float>(kUnderwaterColor[1]),
                                 static_cast<float>(kUnderwaterColor[2]), static_cast<float>(lighting.underwater)};
    SetShaderValue(face_shader_.shader, underwater_loc_, underwater, SHADER_UNIFORM_VEC4);
    const int opaque = 0;
    SetShaderValue(face_shader_.shader, water_pass_loc_, &opaque, SHADER_UNIFORM_INT);
    use_texture(color_texture_);
    rlEnableVertexArray(faces_.array);
    // What is drawn is closed, cut away or not: its back faces only show from within.
    if (!outside(camera)) rlDisableBackfaceCulling();
    rlDisableColorBlend();  // they are opaque
    const std::vector<bool> in_sight = blocks_in_sight(face_blocks_, view(camera));
    auto range = [](const Block& b) { return b.vertices; };
    auto draw = [](int first, int count) { rlDrawVertexArray(first, count); };
    const auto opaque_blocks = std::span(face_blocks_).first(opaque_face_blocks_);
    draw_in_sight(opaque_blocks, in_sight, range, draw);
    // The water: its nearest faces into the depths first, then only those
    // over the rest, so that each pixel sees through one of them.
    const auto water_blocks = std::span(face_blocks_).subspan(opaque_face_blocks_);
    const std::vector<bool> water_in_sight(in_sight.begin() + static_cast<std::ptrdiff_t>(opaque_face_blocks_),
                                           in_sight.end());
    if (std::find(water_in_sight.begin(), water_in_sight.end(), true) != water_in_sight.end()) {
        if (colors) rlColorMask(false, false, false, false);
        draw_in_sight(water_blocks, water_in_sight, range, draw);
        if (colors) {
            // The faces are drawn at once, not batched: nothing to send before
            // (which would unbind the program and its arrays).
            rlColorMask(true, true, true, true);
            const int water = 1;
            SetShaderValue(face_shader_.shader, water_pass_loc_, &water, SHADER_UNIFORM_INT);
            rlEnableColorBlend();  // in the alpha mode, as all but the clouds leave it
            rlDisableDepthMask();
            draw_in_sight(water_blocks, water_in_sight, range, draw);
            rlEnableDepthMask();
        }
    }
    rlEnableColorBlend();
    rlEnableBackfaceCulling();
    rlDisableVertexArray();
    rlDisableTexture();
    rlDisableShader();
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
