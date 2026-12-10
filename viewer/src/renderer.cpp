#include "renderer.hpp"

#include "gl_lines.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cstring>

namespace sphorex::viewer {

namespace {

// Minimal GLSL 330 program: per-vertex colour, Lambert lighting and a tiny
// depth bias that pushes faces back so the edge lines drawn on top of them do
// not z-fight. Three lights:
//  * headlight (lightMode 0): two-sided, from the camera, for inspecting cells;
//  * star (lightMode 1): a distant light along sunDir. Day and night follow the
//    position on the sphere (a soft terminator stands in for the star's disc),
//    and within the day side each face is shaded by its own normal;
//  * daily mean (lightMode 2): the star's irradiance averaged over one turn of
//    the planet, which depends only on the latitude and on the star's
//    declination (sunDir.z) and distance (fluxScale). Faces are shaded a little
//    by their tilt from the vertical so the relief stays readable.
constexpr const char* kVertexShader = R"(#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
out vec3 fragPosition;
out vec3 fragNormal;
out vec4 fragColor;
void main() {
    fragPosition = vertexPosition;
    fragNormal = vertexNormal;
    fragColor = vertexColor;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
)";

constexpr const char* kFragmentShader = R"(#version 330
in vec3 fragPosition;
in vec3 fragNormal;
in vec4 fragColor;
uniform vec3 viewPos;
uniform vec3 sunDir;
uniform int lightMode;
uniform float fluxScale;
out vec4 finalColor;
const float PI = 3.14159265358979;
const vec3 NIGHT = vec3(0.13, 0.14, 0.20);
const vec3 STARLIGHT = vec3(1.0, 0.97, 0.90);
void main() {
    vec3 n = normalize(fragNormal);
    if (lightMode == 2) {
        vec3 up = normalize(fragPosition);
        float sin_phi = up.z;
        float cos_phi = sqrt(max(0.0, 1.0 - sin_phi * sin_phi));
        float sin_d = clamp(normalize(sunDir).z, -1.0, 1.0);
        float cos_d = sqrt(max(0.0, 1.0 - sin_d * sin_d));
        // Half-length of the day h0, with cos h0 = -tan(phi) tan(delta).
        float x = -sin_phi * sin_d;
        float y = cos_phi * cos_d;
        float h0 = x <= -y ? PI : (x >= y ? 0.0 : acos(clamp(x / y, -1.0, 1.0)));
        // Relative to the equator at an equinox at the mean distance (= 1).
        float q = max(0.0, fluxScale * (h0 * sin_phi * sin_d + y * sin(h0)));
        float relief = 0.8 + 0.2 * max(dot(n, up), 0.0);
        vec3 light = NIGHT + STARLIGHT * (0.9 * q) * relief;  // linear: seasons stay visible
        finalColor = vec4(fragColor.rgb * light, fragColor.a);
        return;
    }
    if (lightMode == 1) {
        vec3 l = normalize(sunDir);
        float day = smoothstep(-0.04, 0.04, dot(normalize(fragPosition), l));
        float diffuse = max(dot(n, l), 0.0);
        vec3 light = NIGHT + STARLIGHT * (0.12 + 0.88 * diffuse) * day;
        finalColor = vec4(fragColor.rgb * light, fragColor.a);
        return;
    }
    vec3 l = normalize(viewPos - fragPosition);
    float diffuse = abs(dot(n, l));
    float light = 0.28 + 0.72 * diffuse;
    finalColor = vec4(fragColor.rgb * light, fragColor.a);
}
)";

constexpr const char* kEdgeVertexShader = R"(#version 330
in vec3 vertexPosition;
uniform mat4 mvp;
void main() { gl_Position = mvp * vec4(vertexPosition, 1.0); }
)";

constexpr const char* kEdgeFragmentShader = R"(#version 330
uniform vec4 edgeColor;
out vec4 finalColor;
void main() { finalColor = edgeColor; }
)";

/// Vertices per GPU mesh. Meshes are non-indexed (no 16-bit index limit);
/// chunking only keeps individual buffer uploads moderate.
constexpr std::size_t kVerticesPerChunk = 3 * 200'000;

void release(std::vector<Mesh>& meshes) {
    for (Mesh& mesh : meshes) UnloadMesh(mesh);
    meshes.clear();
}

/// Uploads a triangle soup (xyz, xyz, rgba per vertex) in chunks.
std::vector<Mesh> upload_soup(const std::vector<float>& positions, const std::vector<float>& normals,
                              const std::vector<std::uint8_t>& colors) {
    std::vector<Mesh> meshes;
    const std::size_t total = positions.size() / 3;
    for (std::size_t first = 0; first < total; first += kVerticesPerChunk) {
        const std::size_t count = std::min(kVerticesPerChunk, total - first);
        Mesh mesh{};
        mesh.vertexCount = static_cast<int>(count);
        mesh.triangleCount = static_cast<int>(count / 3);
        mesh.vertices = static_cast<float*>(MemAlloc(static_cast<unsigned int>(count * 3 * sizeof(float))));
        mesh.normals = static_cast<float*>(MemAlloc(static_cast<unsigned int>(count * 3 * sizeof(float))));
        mesh.colors = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned int>(count * 4)));
        std::memcpy(mesh.vertices, positions.data() + first * 3, count * 3 * sizeof(float));
        std::memcpy(mesh.normals, normals.data() + first * 3, count * 3 * sizeof(float));
        std::memcpy(mesh.colors, colors.data() + first * 4, count * 4);
        UploadMesh(&mesh, false);
        meshes.push_back(mesh);
    }
    return meshes;
}

/// Replaces the vertex colours of meshes made by upload_soup().
void update_soup_colors(std::vector<Mesh>& meshes, const std::vector<std::uint8_t>& colors) {
    const std::size_t total = colors.size() / 4;
    std::size_t first = 0;
    for (Mesh& mesh : meshes) {
        const auto count = static_cast<std::size_t>(mesh.vertexCount);
        if (first + count > total) break;  // not the uploaded geometry
        std::memcpy(mesh.colors, colors.data() + first * 4, count * 4);
        // Buffer 3 holds the colours (see UploadMesh).
        UpdateMeshBuffer(mesh, 3, mesh.colors, static_cast<int>(count * 4), 0);
        first += count;
    }
}

}  // namespace

SceneRenderer::SceneRenderer() {
    shader_ = LoadShaderFromMemory(kVertexShader, kFragmentShader);
    view_pos_loc_ = GetShaderLocation(shader_, "viewPos");
    sun_dir_loc_ = GetShaderLocation(shader_, "sunDir");
    light_mode_loc_ = GetShaderLocation(shader_, "lightMode");
    flux_scale_loc_ = GetShaderLocation(shader_, "fluxScale");
    material_ = LoadMaterialDefault();
    material_.shader = shader_;
    edge_shader_ = LoadShaderFromMemory(kEdgeVertexShader, kEdgeFragmentShader);
    edge_color_loc_ = GetShaderLocation(edge_shader_, "edgeColor");
}

SceneRenderer::~SceneRenderer() {
    release(meshes_);
    release(cloud_meshes_);
    release(rain_meshes_);
    release_edges();
    UnloadShader(edge_shader_);
    UnloadShader(shader_);
    // The material only borrows the shader and the default texture: free its
    // map array but do not call UnloadMaterial (it would unload the shader again).
    MemFree(material_.maps);
}

void SceneRenderer::upload(const Scene& scene) {
    release(meshes_);
    meshes_ = upload_soup(scene.positions, scene.normals, scene.colors);
}

void SceneRenderer::update_colors(const Scene& scene) { update_soup_colors(meshes_, scene.colors); }

void SceneRenderer::upload_clouds(const CloudLayer& layer) {
    release(cloud_meshes_);
    cloud_meshes_ = upload_soup(layer.positions, layer.normals, layer.colors);
    release(rain_meshes_);
    rain_meshes_ = upload_soup(layer.rain.positions, layer.rain.normals, layer.rain.colors);
}

void SceneRenderer::release_edges() {
    if (edge_array_ != 0) rlUnloadVertexArray(edge_array_);
    if (edge_buffer_ != 0) rlUnloadVertexBuffer(edge_buffer_);
    edge_array_ = edge_buffer_ = 0;
    edge_vertices_ = 0;
}

void SceneRenderer::upload_edges(const std::vector<Vec3>& points) {
    release_edges();
    if (points.empty()) return;
    std::vector<float> positions;
    positions.reserve(points.size() * 3);
    for (const Vec3& p : points) {
        for (const double x : {p.x, p.y, p.z}) positions.push_back(static_cast<float>(x));
    }
    edge_array_ = rlLoadVertexArray();
    rlEnableVertexArray(edge_array_);
    edge_buffer_ = rlLoadVertexBuffer(positions.data(), static_cast<int>(positions.size() * sizeof(float)), false);
    const auto location = static_cast<unsigned int>(edge_shader_.locs[SHADER_LOC_VERTEX_POSITION]);
    rlSetVertexAttribute(location, 3, RL_FLOAT, false, 0, 0);
    rlEnableVertexAttribute(location);
    rlDisableVertexArray();
    edge_vertices_ = static_cast<int>(points.size());
}

void SceneRenderer::draw_edges(Color color) {
    if (edge_vertices_ == 0) return;
    rlDrawRenderBatchActive();  // what is batched goes under them
    const Vector4 rgba = ColorNormalize(color);
    SetShaderValue(edge_shader_, edge_color_loc_, &rgba, SHADER_UNIFORM_VEC4);
    rlEnableShader(edge_shader_.id);
    rlSetUniformMatrix(edge_shader_.locs[SHADER_LOC_MATRIX_MVP],
                       MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()));
    rlEnableVertexArray(edge_array_);
    draw_line_array(edge_vertices_);
    rlDisableVertexArray();
    rlDisableShader();
}

void SceneRenderer::set_lighting(const Camera3D& camera, const Lighting& lighting) {
    const float view_pos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader_, view_pos_loc_, view_pos, SHADER_UNIFORM_VEC3);
    const int mode = static_cast<int>(lighting.mode);
    SetShaderValue(shader_, light_mode_loc_, &mode, SHADER_UNIFORM_INT);
    const float sun[3] = {static_cast<float>(lighting.star_direction.x), static_cast<float>(lighting.star_direction.y),
                          static_cast<float>(lighting.star_direction.z)};
    SetShaderValue(shader_, sun_dir_loc_, sun, SHADER_UNIFORM_VEC3);
    const float flux_scale = static_cast<float>(lighting.flux_scale);
    SetShaderValue(shader_, flux_scale_loc_, &flux_scale, SHADER_UNIFORM_FLOAT);
}

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting) {
    set_lighting(camera, lighting);
    rlDisableBackfaceCulling();  // cut-away views show the inside of cells
    for (const Mesh& mesh : meshes_) DrawMesh(mesh, material_, MatrixIdentity());
    rlEnableBackfaceCulling();
}

void SceneRenderer::draw_clouds(const Camera3D& camera, const Lighting& lighting, bool clouds, bool rain) {
    clouds = clouds && !cloud_meshes_.empty();
    rain = rain && !rain_meshes_.empty();
    if (!clouds && !rain) return;
    rlDrawRenderBatchActive();  // what is batched must be in the depth buffer first
    set_lighting(camera, lighting);
    // The voxels are closed, so only their front faces (one layer of cloud
    // per cell); translucent: tested against the depth but not written into it.
    rlEnableBackfaceCulling();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    // The rain falls under the clouds, so from outside they are over it.
    if (rain) {
        for (const Mesh& mesh : rain_meshes_) DrawMesh(mesh, material_, MatrixIdentity());
    }
    if (clouds) {
        for (const Mesh& mesh : cloud_meshes_) DrawMesh(mesh, material_, MatrixIdentity());
    }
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
