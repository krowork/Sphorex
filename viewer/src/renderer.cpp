#include "renderer.hpp"

#include "gl_lines.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>

namespace sphorex::viewer {

namespace {

// Minimal GLSL 330 program: one colour per cell, Lambert lighting and a tiny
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
// The colours are texels of a texture, one per cell, so that recolouring the
// planet sends one colour per cell; each vertex has its cell's index, in the
// bytes of raylib's vertex colour.
constexpr const char* kVertexShader = R"(#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform sampler2D texture0;
out vec3 fragPosition;
out vec3 fragNormal;
out vec4 fragColor;
void main() {
    fragPosition = vertexPosition;
    fragNormal = vertexNormal;
    ivec3 index = ivec3(vertexColor.rgb * 255.0 + 0.5);
    int cell = index.r + 256 * index.g + 65536 * index.b;
    int width = textureSize(texture0, 0).x;
    fragColor = texelFetch(texture0, ivec2(cell % width, cell / width), 0);
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
)";

// The clouds and the rain: each instance is a CloudFace, whose geometry comes
// from the corners of its column's triangle (three texels per column) and the
// radii of the shells. Tessellated as the planet's cells (sphorex/mesh_builder)
// to follow its curve, and wound counter-clockwise seen from outside the cell.
constexpr const char* kCloudVertexShader = R"(#version 330
layout(location = 0) in float faceColumn;
layout(location = 1) in vec4 faceColor;
layout(location = 2) in vec4 faceShells;  // side, first, end
uniform mat4 mvp;
uniform sampler2D corners;
uniform float radii[MAX_BOUNDARIES];
uniform int segments;  // per edge
uniform int walls;     // else caps
out vec3 fragPosition;
out vec3 fragNormal;
out vec4 fragColor;

vec3 corner(int i) {
    int column = int(faceColumn);
    int columns = textureSize(corners, 0).x / 3;
    return texelFetch(corners, ivec2(3 * (column % columns) + i, column / columns), 0).xyz;
}

// Vertex of a wall: a quad (two triangles) per segment.
void wall(int side, float inner, float outer) {
    const int ALONG[6] = int[6](0, 1, 1, 0, 1, 0);
    const int UP[6] = int[6](0, 0, 1, 0, 1, 1);
    vec3 p = corner((side + 1) % 3), q = corner((side + 2) % 3);
    int s = gl_VertexID / 6 + ALONG[gl_VertexID % 6];
    vec3 dir = normalize(float(segments - s) * p + float(s) * q);
    fragPosition = dir * (UP[gl_VertexID % 6] == 1 ? outer : inner);
    fragNormal = normalize(cross(q, p));
}

// Vertex of a cap: row i of the lattice has segments - i triangles that
// point the same way as the column's, and one less that point the other way.
void cap(bool top, float radius) {
    int t = gl_VertexID / 3, i = 0;
    while (t >= 2 * (segments - i) - 1) {
        t -= 2 * (segments - i) - 1;
        ++i;
    }
    int v = gl_VertexID % 3;
    if (!top && v > 0) v = 3 - v;
    ivec2 at = ivec2(i, t / 2);
    if (t % 2 == 0) at += ivec2(v == 1, v == 2);
    else at += v == 0 ? ivec2(1, 0) : (v == 1 ? ivec2(1, 1) : ivec2(0, 1));
    vec3 dir = normalize(float(segments - at.x - at.y) * corner(0) + float(at.x) * corner(1) +
                         float(at.y) * corner(2));
    fragPosition = dir * radius;
    fragNormal = top ? dir : -dir;
}

void main() {
    ivec3 face = ivec3(faceShells.xyz);
    if (walls == 1) wall(face.x, radii[face.y], radii[face.z]);
    else cap(face.x == 1, radii[face.x == 1 ? face.z : face.y]);
    fragColor = faceColor;
    gl_Position = mvp * vec4(fragPosition, 1.0);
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

/// Cells per row of the texture of their colours, and columns per row of the
/// texture of their corners: within the size every GPU allows.
constexpr int kCellsPerRow = 2048;
constexpr int kColumnsPerRow = 1024;
static_assert(kMaxVisibleCells < (1u << 24));  // an index fits in three bytes

int rows(std::size_t count, int per_row) {
    const auto width = static_cast<std::size_t>(per_row);
    return std::max(1, static_cast<int>((count + width - 1) / width));
}

/// Uploads the scene's triangle soup in chunks, each vertex with its cell's index.
std::vector<Mesh> upload_soup(const Scene& scene) {
    std::vector<Mesh> meshes;
    const std::size_t total = scene.positions.size() / 3;
    std::size_t cell = 0;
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
        for (std::size_t v = 0; v < count; ++v) {
            const std::size_t triangle = (first + v) / 3;
            while (triangle >= scene.cells[cell].first_triangle + scene.cells[cell].triangle_count) ++cell;
            for (std::size_t byte = 0; byte < 3; ++byte) {
                mesh.colors[4 * v + byte] = static_cast<unsigned char>((cell >> (8 * byte)) & 0xFFu);
            }
            mesh.colors[4 * v + 3] = 255;
        }
        UploadMesh(&mesh, false);
        meshes.push_back(mesh);
    }
    return meshes;
}

/// Sets the first texels of an RGBA8 texture kCellsPerRow wide.
void update_texels(unsigned int texture, const std::vector<Rgba>& colors) {
    const int full = static_cast<int>(colors.size() / kCellsPerRow);
    const int rest = static_cast<int>(colors.size() % kCellsPerRow);
    constexpr int format = RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    if (full > 0) rlUpdateTexture(texture, 0, 0, kCellsPerRow, full, format, colors.data());
    if (rest > 0) rlUpdateTexture(texture, 0, full, rest, 1, format, &colors[colors.size() - static_cast<std::size_t>(rest)]);
}

}  // namespace

void SceneRenderer::LitShader::load(const char* vertex_code) {
    shader = LoadShaderFromMemory(vertex_code, kFragmentShader);
    view_pos_loc = GetShaderLocation(shader, "viewPos");
    sun_dir_loc = GetShaderLocation(shader, "sunDir");
    light_mode_loc = GetShaderLocation(shader, "lightMode");
    flux_scale_loc = GetShaderLocation(shader, "fluxScale");
}

void SceneRenderer::LitShader::set(const Camera3D& camera, const Lighting& lighting) const {
    const float view_pos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader, view_pos_loc, view_pos, SHADER_UNIFORM_VEC3);
    const int mode = static_cast<int>(lighting.mode);
    SetShaderValue(shader, light_mode_loc, &mode, SHADER_UNIFORM_INT);
    const float sun[3] = {static_cast<float>(lighting.star_direction.x), static_cast<float>(lighting.star_direction.y),
                          static_cast<float>(lighting.star_direction.z)};
    SetShaderValue(shader, sun_dir_loc, sun, SHADER_UNIFORM_VEC3);
    const float flux_scale = static_cast<float>(lighting.flux_scale);
    SetShaderValue(shader, flux_scale_loc, &flux_scale, SHADER_UNIFORM_FLOAT);
}

void SceneRenderer::FaceBuffer::upload(const std::vector<CloudFace>& faces) {
    release();
    if (faces.empty()) return;
    array = rlLoadVertexArray();
    rlEnableVertexArray(array);
    buffer = rlLoadVertexBuffer(faces.data(), static_cast<int>(faces.size() * sizeof(CloudFace)), false);
    constexpr int stride = sizeof(CloudFace);
    rlSetVertexAttribute(0, 1, RL_FLOAT, false, stride, offsetof(CloudFace, column));
    rlSetVertexAttribute(1, 4, RL_UNSIGNED_BYTE, true, stride, offsetof(CloudFace, color));
    rlSetVertexAttribute(2, 4, RL_UNSIGNED_BYTE, false, stride, offsetof(CloudFace, side));
    for (unsigned int location = 0; location < 3; ++location) {
        rlEnableVertexAttribute(location);
        rlSetVertexAttributeDivisor(location, 1);
    }
    rlDisableVertexArray();
    count = static_cast<int>(faces.size());
}

void SceneRenderer::FaceBuffer::release() {
    if (array != 0) rlUnloadVertexArray(array);
    if (buffer != 0) rlUnloadVertexBuffer(buffer);
    array = buffer = 0;
    count = 0;
}

SceneRenderer::SceneRenderer() {
    face_shader_.load(kVertexShader);
    material_ = LoadMaterialDefault();
    material_.shader = face_shader_.shader;
    material_.maps[MATERIAL_MAP_DIFFUSE].texture = Texture2D{};
    std::string cloud_code = kCloudVertexShader;
    const std::string max_boundaries = "MAX_BOUNDARIES";
    cloud_code.replace(cloud_code.find(max_boundaries), max_boundaries.size(), std::to_string(kMaxShells + 1));
    cloud_shader_.load(cloud_code.c_str());
    segments_loc_ = GetShaderLocation(cloud_shader_.shader, "segments");
    walls_loc_ = GetShaderLocation(cloud_shader_.shader, "walls");
    radii_loc_ = GetShaderLocation(cloud_shader_.shader, "radii");
    edge_shader_ = LoadShaderFromMemory(kEdgeVertexShader, kEdgeFragmentShader);
    edge_color_loc_ = GetShaderLocation(edge_shader_, "edgeColor");
}

SceneRenderer::~SceneRenderer() {
    release(meshes_);
    for (FaceBuffers* faces : {&clouds_, &rain_}) {
        faces->caps.release();
        faces->walls.release();
    }
    release_edges();
    rlUnloadTexture(material_.maps[MATERIAL_MAP_DIFFUSE].texture.id);
    rlUnloadTexture(corner_texture_);
    UnloadShader(edge_shader_);
    UnloadShader(cloud_shader_.shader);
    UnloadShader(face_shader_.shader);
    // Free the material's map array but do not call UnloadMaterial (it would
    // unload the shader and the texture again).
    MemFree(material_.maps);
}

void SceneRenderer::upload(const Scene& scene) {
    release(meshes_);
    meshes_ = upload_soup(scene);
    Texture2D& texture = material_.maps[MATERIAL_MAP_DIFFUSE].texture;
    rlUnloadTexture(texture.id);
    color_count_ = scene.colors.size();
    texture.width = kCellsPerRow;
    texture.height = rows(color_count_, kCellsPerRow);
    texture.mipmaps = 1;
    texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    texture.id = rlLoadTexture(nullptr, texture.width, texture.height, texture.format, 1);
    update_colors(scene);
    upload_columns(scene);
}

void SceneRenderer::update_colors(const Scene& scene) {
    if (scene.colors.size() != color_count_) return;  // not the uploaded cells
    update_texels(material_.maps[MATERIAL_MAP_DIFFUSE].texture.id, scene.colors);
}

void SceneRenderer::upload_columns(const Scene& scene) {
    rlUnloadTexture(corner_texture_);
    corner_texture_ = 0;
    radii_.clear();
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
}

void SceneRenderer::upload_clouds(const CloudLayer& layer) {
    cloud_segments_ = std::max(1, layer.tessellation);
    clouds_.caps.upload(layer.caps);
    clouds_.walls.upload(layer.walls);
    rain_.caps.upload(layer.rain.caps);
    rain_.walls.upload(layer.rain.walls);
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

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting) {
    face_shader_.set(camera, lighting);
    rlDisableBackfaceCulling();  // cut-away views show the inside of cells
    for (const Mesh& mesh : meshes_) DrawMesh(mesh, material_, MatrixIdentity());
    rlEnableBackfaceCulling();
}

void SceneRenderer::draw_cloud_faces(const FaceBuffers& faces) {
    auto draw = [&](const FaceBuffer& buffer, int walls, int vertices) {
        if (buffer.count == 0) return;
        rlSetUniform(walls_loc_, &walls, RL_SHADER_UNIFORM_INT, 1);
        rlEnableVertexArray(buffer.array);
        rlDrawVertexArrayInstanced(0, vertices, buffer.count);
    };
    draw(faces.caps, 0, 3 * cloud_segments_ * cloud_segments_);
    draw(faces.walls, 1, 6 * cloud_segments_);
    rlDisableVertexArray();
}

void SceneRenderer::draw_clouds(const Camera3D& camera, const Lighting& lighting, bool clouds, bool rain) {
    clouds = clouds && clouds_.caps.count > 0;
    rain = rain && rain_.caps.count > 0;
    if (corner_texture_ == 0 || (!clouds && !rain)) return;
    rlDrawRenderBatchActive();  // what is batched must be in the depth buffer first
    cloud_shader_.set(camera, lighting);
    // The voxels are closed, so only their front faces (one layer of cloud
    // per cell); translucent: tested against the depth but not written into it.
    rlEnableBackfaceCulling();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    rlEnableShader(cloud_shader_.shader.id);
    rlSetUniformMatrix(cloud_shader_.shader.locs[SHADER_LOC_MATRIX_MVP],
                       MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()));
    rlSetUniform(segments_loc_, &cloud_segments_, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(radii_loc_, radii_.data(), RL_SHADER_UNIFORM_FLOAT, static_cast<int>(radii_.size()));
    rlActiveTextureSlot(0);  // where a sampler that is not set looks
    rlEnableTexture(corner_texture_);
    // The rain falls under the clouds, so from outside they are over it.
    if (rain) draw_cloud_faces(rain_);
    if (clouds) draw_cloud_faces(clouds_);
    rlDisableTexture();
    rlDisableShader();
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
