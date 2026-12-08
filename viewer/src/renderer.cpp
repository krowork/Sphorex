#include "renderer.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cstring>

namespace sphorex::viewer {

namespace {

// Minimal GLSL 330 program: per-vertex colour, two-sided Lambert lighting
// from a headlight at the camera, and a tiny depth bias that pushes faces
// back so the edge lines drawn on top of them do not z-fight.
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
out vec4 finalColor;
void main() {
    vec3 n = normalize(fragNormal);
    vec3 l = normalize(viewPos - fragPosition);
    float diffuse = abs(dot(n, l));
    float light = 0.28 + 0.72 * diffuse;
    finalColor = vec4(fragColor.rgb * light, fragColor.a);
}
)";

/// Vertices per GPU mesh. Meshes are non-indexed (no 16-bit index limit);
/// chunking only keeps individual buffer uploads moderate.
constexpr std::size_t kVerticesPerChunk = 3 * 200'000;

}  // namespace

SceneRenderer::SceneRenderer() {
    shader_ = LoadShaderFromMemory(kVertexShader, kFragmentShader);
    view_pos_loc_ = GetShaderLocation(shader_, "viewPos");
    material_ = LoadMaterialDefault();
    material_.shader = shader_;
}

SceneRenderer::~SceneRenderer() {
    release_meshes();
    UnloadShader(shader_);
    // The material only borrows the shader and the default texture: free its
    // map array but do not call UnloadMaterial (it would unload the shader again).
    MemFree(material_.maps);
}

void SceneRenderer::release_meshes() {
    for (Mesh& mesh : meshes_) UnloadMesh(mesh);
    meshes_.clear();
}

void SceneRenderer::upload(const Scene& scene) {
    release_meshes();
    const std::size_t total = scene.positions.size() / 3;
    for (std::size_t first = 0; first < total; first += kVerticesPerChunk) {
        const std::size_t count = std::min(kVerticesPerChunk, total - first);
        Mesh mesh{};
        mesh.vertexCount = static_cast<int>(count);
        mesh.triangleCount = static_cast<int>(count / 3);
        mesh.vertices = static_cast<float*>(MemAlloc(static_cast<unsigned int>(count * 3 * sizeof(float))));
        mesh.normals = static_cast<float*>(MemAlloc(static_cast<unsigned int>(count * 3 * sizeof(float))));
        mesh.colors = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned int>(count * 4)));
        std::memcpy(mesh.vertices, scene.positions.data() + first * 3, count * 3 * sizeof(float));
        std::memcpy(mesh.normals, scene.normals.data() + first * 3, count * 3 * sizeof(float));
        std::memcpy(mesh.colors, scene.colors.data() + first * 4, count * 4);
        UploadMesh(&mesh, false);
        meshes_.push_back(mesh);
    }
}

void SceneRenderer::draw_faces(const Camera3D& camera) {
    const float view_pos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader_, view_pos_loc_, view_pos, SHADER_UNIFORM_VEC3);
    rlDisableBackfaceCulling();  // cut-away views show the inside of cells
    for (const Mesh& mesh : meshes_) DrawMesh(mesh, material_, MatrixIdentity());
    rlEnableBackfaceCulling();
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
