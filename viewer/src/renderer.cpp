#include "renderer.hpp"

#include "gl_calls.hpp"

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
// planet sends one colour per cell; each vertex has its cell's index.
constexpr const char* kVertexShader = R"(#version 330
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec4 vertexNormal;
layout(location = 2) in float vertexCell;
uniform mat4 mvp;
uniform sampler2D cellColors;
out vec3 fragPosition;
out vec3 fragNormal;
out vec4 fragColor;
void main() {
    fragPosition = vertexPosition;
    fragNormal = vertexNormal.xyz;
    int cell = int(vertexCell);
    int width = textureSize(cellColors, 0).x;
    fragColor = texelFetch(cellColors, ivec2(cell % width, cell / width), 0);
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
)";

// The lights, for both programs: light(position, normal) is what a face there gets.
constexpr const char* kLightCode = R"(
uniform vec3 viewPos;
uniform vec3 sunDir;
uniform int lightMode;
uniform float fluxScale;
const float PI = 3.14159265358979;
const vec3 NIGHT = vec3(0.13, 0.14, 0.20);
const vec3 STARLIGHT = vec3(1.0, 0.97, 0.90);
vec3 light(vec3 position, vec3 n) {
    if (lightMode == 2) {
        vec3 up = normalize(position);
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
        return NIGHT + STARLIGHT * (0.9 * q) * relief;  // linear: seasons stay visible
    }
    if (lightMode == 1) {
        vec3 l = normalize(sunDir);
        float day = smoothstep(-0.04, 0.04, dot(normalize(position), l));
        float diffuse = max(dot(n, l), 0.0);
        return NIGHT + STARLIGHT * (0.12 + 0.88 * diffuse) * day;
    }
    return vec3(0.28 + 0.72 * abs(dot(n, normalize(viewPos - position))));
}
)";

constexpr const char* kFragmentShader = R"(
in vec3 fragPosition;
in vec3 fragNormal;
in vec4 fragColor;
out vec4 finalColor;
void main() { finalColor = vec4(fragColor.rgb * light(fragPosition, normalize(fragNormal)), fragColor.a); }
)";

// The clouds and the rain: each instance is a CloudFace, whose geometry comes
// from the corners of its column's triangle (three texels per column) and the
// radii of the shells. Tessellated as the planet's cells (sphorex/mesh_builder)
// to follow its curve, and wound counter-clockwise seen from outside the cell
// (see cloud_indices()). Many layers of them cover each pixel, so the light is
// worked out per vertex.
constexpr const char* kCloudVertexShader = R"(
layout(location = 0) in float faceColumn;
layout(location = 1) in vec4 faceColor;
layout(location = 2) in vec4 faceShells;  // side, first, end, fall
layout(location = 3) in vec4 faceBefore;  // the colour it fades from
uniform mat4 mvp;
uniform sampler2D corners;
uniform float radii[MAX_BOUNDARIES];
uniform int segments;  // per edge
uniform int part;      // CloudPart
uniform float fade;    // from 0 = before to 1
uniform float fallen;  // cells that a fall of 1 has gone down, modulo SHEET_PERIOD
uniform int sheet;     // which of a column's sheets, from the lowest
out vec4 fragColor;

vec3 corner(int i) {
    int column = int(faceColumn);
    int columns = textureSize(corners, 0).x / 3;
    return texelFetch(corners, ivec2(3 * (column % columns) + i, column / columns), 0).xyz;
}

void main() {
    ivec3 face = ivec3(faceShells.xyz);
    vec3 position, normal;
    vec4 tint = vec4(1.0);
    if (part == 0) {  // a wall
        vec3 p = corner((face.x + 1) % 3), q = corner((face.x + 2) % 3);
        int s = gl_VertexID / 2;
        position = normalize(float(segments - s) * p + float(s) * q) * radii[gl_VertexID % 2 == 1 ? face.z : face.y];
        normal = normalize(cross(q, p));
    } else {  // the top or the bottom
        ivec2 at = ivec2(gl_VertexID / (segments + 1), gl_VertexID % (segments + 1));
        vec3 dir = normalize(float(segments - at.x - at.y) * corner(0) + float(at.x) * corner(1) +
                             float(at.y) * corner(2));
        float radius = radii[part == 1 ? face.z : face.y];
        normal = part == 1 ? dir : -dir;
        if (part == 3) {  // a sheet of the rain, SHEET_PERIOD cells over the one below
            // Each column's are at heights of their own, so that those of
            // neighbours do not line up.
            float first = float(face.y);
            float start = SHEET_PERIOD * fract(faceColumn * 0.61803399) - faceShells.w * fallen;
            float height = first + mod(start - first, SHEET_PERIOD) + SHEET_PERIOD * float(sheet);
            if (height >= float(face.z)) {  // over the column's rain: there is none
                fragColor = vec4(0.0);
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                return;
            }
            int shell = int(height);
            float thickness = radii[shell + 1] - radii[shell];
            radius = radii[shell] + thickness * (height - float(shell));
            // Those too far to be told apart go away.
            float size = thickness / distance(viewPos, dir * radius);
            tint = vec4(vec3(SHEET_SHADE),
                        SHEET_OPACITY * smoothstep(SHEET_LEAST_SIZE, 2.0 * SHEET_LEAST_SIZE, size));
        }
        position = dir * radius;
    }
    // What goes through fades by a constant factor, not the alpha: where one
    // face gives way to another, at another height, both together are then as
    // opaque as a single one that stays.
    float before = max(1.0 - faceBefore.a, 1.0e-3), now = max(1.0 - faceColor.a, 1.0e-3);
    fragColor = vec4(mix(faceBefore.rgb, faceColor.rgb, fade) * light(position, normal),
                     1.0 - pow(before, 1.0 - fade) * pow(now, fade)) * tint;
    gl_Position = mvp * vec4(position, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
)";

constexpr const char* kCloudFragmentShader = R"(#version 330
in vec4 fragColor;
out vec4 finalColor;
void main() { finalColor = fragColor; }
)";

/// What draw_cloud_faces() draws at once, as the shader knows it.
enum CloudPart { kCloudWalls = 0, kCloudTops = 1, kCloudBottoms = 2, kRainSheets = 3 };

/// The sheets that fall within the rain and the snow: darker lids of a cell,
/// one every so many cells of a column.
constexpr int kSheetPeriod = SceneRenderer::kSheetPeriod;
constexpr double kSheetShade = 0.8;     ///< their colour over that of the rain
constexpr double kSheetOpacity = 0.4;   ///< and their opacity over its
/// Those of cells that look lower than this (rad) are not drawn.
constexpr double kSheetLeastSize = 0.01;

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

/// Vertex of the cells' triangles, as kVertexShader takes it.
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

void SceneRenderer::Buffer::release() {
    if (array != 0) rlUnloadVertexArray(array);
    if (buffer != 0) rlUnloadVertexBuffer(buffer);
    array = buffer = 0;
}

SceneRenderer::SceneRenderer() {
    const std::string lit = std::string("#version 330\n") + kLightCode;
    face_shader_.load(kVertexShader, (lit + kFragmentShader).c_str());
    std::string cloud_code = lit + kCloudVertexShader;
    const std::string max_boundaries = "MAX_BOUNDARIES";
    cloud_code.replace(cloud_code.find(max_boundaries), max_boundaries.size(), std::to_string(kMaxShells + 1));
    auto define = [](const char* name, double value) {
        return std::string("#define ") + name + " " + std::to_string(value) + "\n";
    };
    cloud_code.insert(cloud_code.find('\n') + 1, define("SHEET_PERIOD", kSheetPeriod) +
                                                     define("SHEET_SHADE", kSheetShade) +
                                                     define("SHEET_OPACITY", kSheetOpacity) +
                                                     define("SHEET_LEAST_SIZE", kSheetLeastSize));
    cloud_shader_.load(cloud_code.c_str(), kCloudFragmentShader);
    segments_loc_ = GetShaderLocation(cloud_shader_.shader, "segments");
    part_loc_ = GetShaderLocation(cloud_shader_.shader, "part");
    radii_loc_ = GetShaderLocation(cloud_shader_.shader, "radii");
    fade_loc_ = GetShaderLocation(cloud_shader_.shader, "fade");
    fallen_loc_ = GetShaderLocation(cloud_shader_.shader, "fallen");
    sheet_loc_ = GetShaderLocation(cloud_shader_.shader, "sheet");
    edge_shader_ = LoadShaderFromMemory(kEdgeVertexShader, kEdgeFragmentShader);
    edge_color_loc_ = GetShaderLocation(edge_shader_, "edgeColor");
}

SceneRenderer::~SceneRenderer() {
    for (Buffer* buffer : {&faces_, &edges_, &clouds_.caps, &clouds_.walls, &rain_.caps, &rain_.walls}) buffer->release();
    if (cloud_indices_ != 0) rlUnloadVertexBuffer(cloud_indices_);
    rlUnloadTexture(color_texture_);
    rlUnloadTexture(corner_texture_);
    UnloadShader(edge_shader_);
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
    const auto location = static_cast<unsigned int>(edge_shader_.locs[SHADER_LOC_VERTEX_POSITION]);
    rlSetVertexAttribute(location, 3, RL_FLOAT, false, 0, 0);
    rlEnableVertexAttribute(location);
    rlDisableVertexArray();
}

void SceneRenderer::draw_edges(const Camera3D& camera, Color color, bool faces) {
    if (edges_.array == 0) return;
    rlDrawRenderBatchActive();  // what is batched goes under them
    const Vector4 rgba = ColorNormalize(color);
    SetShaderValue(edge_shader_, edge_color_loc_, &rgba, SHADER_UNIFORM_VEC4);
    rlEnableShader(edge_shader_.id);
    rlSetUniformMatrix(edge_shader_.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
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

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting) {
    if (faces_.array == 0) return;
    face_shader_.set(camera, lighting);
    rlEnableShader(face_shader_.shader.id);
    rlSetUniformMatrix(face_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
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

void SceneRenderer::draw_cloud_faces(const CloudBuffers& buffers, const View& view, bool sheets) const {
    std::vector<bool> in_sight = blocks_in_sight(buffers.blocks, view);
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
    if (view.eye.length() < static_cast<double>(radii_.back())) {
        draw(buffers.caps, kCloudBottoms, wall_indices + cap_indices, cap_indices, caps);
    }
    draw(buffers.caps, kCloudTops, wall_indices, cap_indices, caps);
    draw(buffers.walls, kCloudWalls, 0, wall_indices, [](const CloudBuffers::Block& b) { return b.walls; });
    if (sheets) {
        double thickest = 0.0;
        for (std::size_t s = 0; s + 1 < radii_.size(); ++s) {
            thickest = std::max(thickest, static_cast<double>(radii_[s + 1] - radii_[s]));
        }
        const double farthest = thickest / kSheetLeastSize;
        rlDisableBackfaceCulling();  // seen from both sides
        for (int sheet = 0;; ++sheet) {
            bool any = false;
            for (std::size_t b = 0; b < in_sight.size(); ++b) {
                const CloudBuffers::Block& block = buffers.blocks[b];
                in_sight[b] = in_sight[b] && sheet * kSheetPeriod < block.shells &&
                              (block.patch.center - view.eye).length() - block.patch.radius < farthest;
                any = any || in_sight[b];
            }
            if (!any) break;
            rlSetUniform(sheet_loc_, &sheet, RL_SHADER_UNIFORM_INT, 1);
            draw(buffers.caps, kRainSheets, wall_indices, cap_indices, caps);
        }
        rlEnableBackfaceCulling();
    }
    rlDisableVertexBuffer();
    rlDisableVertexArray();
}

void SceneRenderer::draw_clouds(const Camera3D& camera, const Lighting& lighting, bool clouds, bool rain,
                                double fade, double fallen) {
    clouds = clouds && !clouds_.blocks.empty();
    rain = rain && !rain_.blocks.empty();
    if (corner_texture_ == 0 || (!clouds && !rain)) return;
    rlDrawRenderBatchActive();  // what is batched must be in the depth buffer first
    cloud_shader_.set(camera, lighting);
    // The voxels are closed, so only their front faces (one layer of cloud
    // per cell); translucent: tested against the depth but not written into it.
    rlEnableBackfaceCulling();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    rlEnableShader(cloud_shader_.shader.id);
    rlSetUniformMatrix(cloud_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
    rlSetUniform(segments_loc_, &cloud_segments_, RL_SHADER_UNIFORM_INT, 1);
    const auto faded = static_cast<float>(fade);
    rlSetUniform(fade_loc_, &faded, RL_SHADER_UNIFORM_FLOAT, 1);
    const auto down = static_cast<float>(std::fmod(fallen, kSheetPeriod));
    rlSetUniform(fallen_loc_, &down, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(radii_loc_, radii_.data(), RL_SHADER_UNIFORM_FLOAT, static_cast<int>(radii_.size()));
    use_texture(corner_texture_);
    // The rain falls under the clouds, so from outside they are over it.
    const View seen = view(camera);
    if (rain) draw_cloud_faces(rain_, seen, true);
    if (clouds) draw_cloud_faces(clouds_, seen, false);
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
