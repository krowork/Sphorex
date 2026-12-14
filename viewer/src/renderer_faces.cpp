// The renderer's cells: their faces, opaque and of water, and their edges.
#include "renderer.hpp"

#include "gl_calls.hpp"
#include "renderer_internal.hpp"
#include "shaders.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace sphorex::viewer::rendering {

namespace {

using FaceVertex = PreparedScene::FaceVertex;
constexpr int kPackedNormal = 0x8D9F;  // GL_INT_2_10_10_10_REV, which rlgl does not name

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

auto vertices_of(const Block& b) { return b.vertices; }

}  // namespace

// ------------------------------------------------------------------- faces

FacePass::FacePass() {
    // The shaders are in viewer/shaders, embedded at build time (shaders.hpp).
    // Those without a #version line of their own go after light.glsl, which
    // they use, and after the #defines they need.
    const std::string boxes = "#define SHADOW_BOXES " + std::to_string(kShadowBoxes) + "\n";
    const std::string water_defines = define("WATER_GLINT", kWaterGlint) +
                                      define("WATER_GLINT_POWER", kWaterGlintPower) +
                                      define("WATER_SHEEN", kWaterSheen) +
                                      define("WATER_SHEEN_POWER", kWaterSheenPower) +
                                      define("WATER_MOST_OPACITY", kWaterMostOpacity) +
                                      define("WATER_SHELL_OPACITY", kWaterShellOpacity);
    program_.load(shaders::faces_vert, (lit_prelude() + boxes + water_defines + shaders::faces_frag).c_str());
    water_pass_ = program_.location("waterPass");
    underwater_ = program_.location("underwater");
    shadows_ = program_.location("shadows");
    shadow_clips_ = program_.location("shadowClips");
    shadow_texels_ = program_.location("shadowTexels");
    // Even without shadows: samplers of two kinds cannot look at the same slot.
    program_.set_sampler("shadowMap", kShadowSlot);
    program_.set_sampler("cloudMap", kCloudShadowSlot);
}

FacePass::~FacePass() {
    faces_.release();
    rlUnloadTexture(color_texture_);
    program_.unload();
}

void FacePass::upload(const Scene& scene, PreparedScene& prepared) {
    faces_.release();
    blocks_ = std::move(prepared.face_blocks);
    levels_ = 1;
    for (const Block& block : blocks_) levels_ = std::max(levels_, block.level + 1);
    ++revision_;
    highest_ = prepared.highest;
    opaque_radius_ = prepared.opaque_radius;
    const std::vector<FaceVertex>& vertices = prepared.vertices;
    if (!vertices.empty()) {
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
    rlUnloadTexture(color_texture_);
    color_count_ = scene.colors.size();
    color_texture_ = rlLoadTexture(nullptr, kCellsPerRow, rows(color_count_, kCellsPerRow),
                                   RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    update_colors(scene);
}

void FacePass::update_colors(const Scene& scene) {
    if (scene.colors.size() != color_count_) return;  // not the uploaded cells
    update_texels(color_texture_, scene.colors);
}

void FacePass::draw(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere,
                    const View& seen, bool outside, bool colors, const ShadowPass& shadows, int level) const {
    program_.set_lighting(camera, lighting, atmosphere);
    program_.use();
    rlSetUniformMatrix(program_.mvp(), world_to_clip());
    set_shadows(lighting.shadows, shadows);
    program_.set(underwater_, Vector4{static_cast<float>(kUnderwaterColor[0]), static_cast<float>(kUnderwaterColor[1]),
                                      static_cast<float>(kUnderwaterColor[2]), static_cast<float>(lighting.underwater)});
    program_.set(water_pass_, 0);
    use_texture(color_texture_);
    rlEnableVertexArray(faces_.array);
    // What is drawn is closed, cut away or not: its back faces only show from within.
    if (!outside) rlDisableBackfaceCulling();
    rlDisableColorBlend();  // they are opaque
    level = std::clamp(level, 0, levels_ - 1);
    std::vector<bool> in_sight(blocks_.size()), water_in_sight(blocks_.size());
    for (std::size_t i = 0; i < blocks_.size(); ++i) {
        if (blocks_[i].level != level || !seen.sees(blocks_[i].patch)) continue;
        (blocks_[i].water ? water_in_sight : in_sight)[i] = true;
    }
    auto draw = [](int first, int count) { rlDrawVertexArray(first, count); };
    draw_in_sight(blocks_, in_sight, vertices_of, draw);
    // The water: its nearest faces into the depths first, then only those
    // over the rest, so that each pixel sees through one of them.
    if (std::find(water_in_sight.begin(), water_in_sight.end(), true) != water_in_sight.end()) {
        if (colors) rlColorMask(false, false, false, false);
        draw_in_sight(blocks_, water_in_sight, vertices_of, draw);
        if (colors) {
            // The faces are drawn at once, not batched: nothing to send before
            // (which would unbind the program and its arrays).
            rlColorMask(true, true, true, true);
            program_.set(water_pass_, 1);
            rlEnableColorBlend();  // in the alpha mode, as all but the clouds leave it
            rlDisableDepthMask();
            draw_in_sight(blocks_, water_in_sight, vertices_of, draw);
            rlEnableDepthMask();
        }
    }
    rlEnableColorBlend();
    rlEnableBackfaceCulling();
    rlDisableVertexArray();
    rlDisableTexture();
    rlDisableShader();
}

void FacePass::set_shadows(double strength, const ShadowPass& shadows) const {
    const float strength_used = shadows.usable() ? static_cast<float>(strength) : 0.0f;
    program_.set(shadows_, strength_used);
    if (strength_used <= 0.0f) return;
    std::array<Matrix, kShadowBoxes> clips;
    std::array<float, kShadowBoxes> texels{};
    for (std::size_t i = 0; i < clips.size(); ++i) {
        clips[i] = to_matrix(shadows.boxes()[i].clip);
        texels[i] = static_cast<float>(shadows.boxes()[i].texel);
    }
    rlSetUniformMatrices(shadow_clips_, clips.data(), kShadowBoxes);
    rlSetUniform(shadow_texels_, texels.data(), RL_SHADER_UNIFORM_FLOAT, kShadowBoxes);
    rlActiveTextureSlot(kShadowSlot);
    rlEnableTexture(shadows.depths());
    rlActiveTextureSlot(kCloudShadowSlot);
    rlEnableTexture(shadows.clouds());
}

void FacePass::draw_shadow_casters(const ShadowBox& box) const {
    rlEnableVertexArray(faces_.array);
    // Only the opaque faces of the planet's cells: the water lets the star
    // through to the ground under it.
    std::vector<bool> casting(blocks_.size());
    for (std::size_t i = 0; i < blocks_.size(); ++i) {
        casting[i] = blocks_[i].level == 0 && !blocks_[i].water && box.casts(blocks_[i].patch);
    }
    draw_in_sight(blocks_, casting, vertices_of, [](int first, int count) { rlDrawVertexArray(first, count); });
    rlDisableVertexArray();
}

// ------------------------------------------------------------------- edges

EdgePass::EdgePass() {
    program_.load(shaders::edges_vert, (lit_prelude() + shaders::edges_frag).c_str());
    color_ = program_.location("edgeColor");
}

EdgePass::~EdgePass() {
    edges_.release();
    program_.unload();
}

void EdgePass::upload(const SceneEdges& edges) {
    edges_.release();
    blocks_.clear();
    exposed_blocks_ = 0;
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
            blocks_.push_back({point_patch(std::span(positions).subspan(3 * first, 3 * count)),
                               {static_cast<int>(first), static_cast<int>(count)}});
        }
    };
    add_blocks(0, edges.exposed);
    exposed_blocks_ = blocks_.size();
    add_blocks(edges.exposed, edges.points.size());

    edges_.array = rlLoadVertexArray();
    rlEnableVertexArray(edges_.array);
    edges_.buffer = rlLoadVertexBuffer(positions.data(), static_cast<int>(positions.size() * sizeof(float)), false);
    const auto location = static_cast<unsigned int>(program_.shader.locs[SHADER_LOC_VERTEX_POSITION]);
    rlSetVertexAttribute(location, 3, RL_FLOAT, false, 0, 0);
    rlEnableVertexAttribute(location);
    rlDisableVertexArray();
}

void EdgePass::draw(const Camera3D& camera, Color color, bool faces, const Lighting& lighting,
                    const Atmosphere& atmosphere, View seen) const {
    if (edges_.array == 0) return;
    rlDrawRenderBatchActive();  // what is batched goes under them
    program_.set_lighting(camera, lighting, atmosphere);
    program_.set(color_, ColorNormalize(color));
    program_.use();
    rlSetUniformMatrix(program_.mvp(), world_to_clip());
    rlEnableVertexArray(edges_.array);
    rlDisableColorBlend();  // blending on several samples per pixel costs far more than the lines
    if (!faces) seen.opaque_radius = 0.0;  // nothing hides the far side
    const auto blocks = std::span(blocks_).first(faces ? exposed_blocks_ : blocks_.size());
    draw_in_sight(blocks, blocks_in_sight(blocks, seen), vertices_of, draw_line_array);
    rlEnableColorBlend();
    rlDisableVertexArray();
    rlDisableShader();
}

}  // namespace sphorex::viewer::rendering
