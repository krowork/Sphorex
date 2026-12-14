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

void Program::load(const char* vertex_code, const char* fragment_code) {
    shader = LoadShaderFromMemory(vertex_code, fragment_code);
}

void Program::use() const { rlEnableShader(shader.id); }

void Program::set(int location, int value) const { SetShaderValue(shader, location, &value, SHADER_UNIFORM_INT); }

void Program::set(int location, float value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_FLOAT);
}

void Program::set(int location, const Vec3& value) const {
    const float v[3] = {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
    SetShaderValue(shader, location, v, SHADER_UNIFORM_VEC3);
}

void Program::set(int location, const Vector3& value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_VEC3);
}

void Program::set(int location, const Vector4& value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_VEC4);
}

void Program::set(int location, std::span<const Vec3> values) const {
    std::vector<float> v;
    v.reserve(3 * values.size());
    for (const Vec3& x : values) {
        for (const double c : {x.x, x.y, x.z}) v.push_back(static_cast<float>(c));
    }
    SetShaderValueV(shader, location, v.data(), SHADER_UNIFORM_VEC3, static_cast<int>(values.size()));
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

namespace {

using FaceVertex = SceneRenderer::Prepared::FaceVertex;
static_assert(sizeof(FaceVertex) == 24);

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

}  // namespace

SceneRenderer::SceneRenderer() = default;

SceneRenderer::~SceneRenderer() = default;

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
    faces_.draw(camera, lighting, atmosphere(lighting), view(camera), outside(camera), colors, shadows_);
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
                 surface);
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
