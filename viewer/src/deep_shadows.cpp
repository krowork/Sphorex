// The shadows of the deep planet's renderer: the maps of the clouds' and the
// terrain's shadows as the sun sees them, and how the lit programs read them
// (see deep_renderer.hpp and shaders/deep_shadows.glsl).
#include "deep_renderer.hpp"

#include "deep_renderer_shared.hpp"
#include "gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

using deep_render::kShadowSlot;
using deep_render::kSkyLook;
using deep_render::kSkyLooks;
using deep_render::kTerrainSlot;

/// The map of the clouds' shadows: texels a side, and how wide it is (m),
/// on the ground around the eye: texels of some 40 m, finer than the
/// clouds' blocks (their edges are softened in deep_shadows.glsl).
constexpr int kShadowSide = 2048;
constexpr double kShadowWidthM = 80'000.0;
/// No weather over this height (m).
constexpr double kShadowCeilingM = 20'000.0;
/// The faces farther than this from the eye (m) away from the sun take
/// none of its light on the map.
constexpr double kShadowBackM = 60'000.0;
/// With the sun under this height (a sine) the map is not drawn: its rays
/// would go too far through the air, and the sun gives little light.
constexpr double kShadowLowestSun = 0.03;
/// The map is drawn again when the sun has turned this much (rad) since,
/// or the eye has gone this far (m) from its centre, or the sky drawn has
/// changed, or the sky's fade into the next gone on this much (or ended):
/// else it stays where it was drawn.
constexpr double kShadowTurnRad = 0.002;
constexpr double kShadowMoveM = 10'000.0;
constexpr double kShadowFadeStep = 0.1;
/// The map of the terrain's shadows: texels a side of each box, half the
/// width of each (m) around the eye, or what it looks at from afar
/// (DeepCamera::watched()), across the sun's rays, and how far
/// along them each reaches each way (m): the near box sharp, the far one
/// for the long shadows of the hills.
constexpr int kTerrainSide = 2048;
constexpr std::array<double, 2> kTerrainHalfM{1'500.0, 30'000.0};
constexpr std::array<double, 2> kTerrainDepthM{40'000.0, 150'000.0};
/// A box is drawn again when the sun has turned this much (rad) since, the
/// eye has gone this far (m) from where it was, or other chunks are drawn
/// within it, after this long at least (s) if more are coming: while the eye flies they come
/// every frame, and the near box drawn for each took a third of the GPU's
/// frame; else it stays as it is. Until the sun has turned so much the
/// texels stay where they are on the ground (ShadowGrid).
constexpr double kTerrainTurnRad = 0.002;
constexpr std::array<double, 2> kTerrainMoveM{200.0, 4'000.0};
constexpr std::array<double, 2> kTerrainChunksS{0.25, 1.0};
/// It is drawn over some frames, about this many triangles in each: some
/// 1 ms of the GPU's. Once the sun or the eye have gone this many times as far as that, all
/// of it in one: the eye is elsewhere, or the time flies.
constexpr std::size_t kTerrainTriangles = 1'000'000;
constexpr double kTerrainLost = 3.0;

}  // namespace

/// The program of the terrain's depths seen from the sun, and the map of
/// its shadows that they draw (none if the GPU cannot make it).
void DeepRenderer::load_terrain_shadows() {
    depth_program_.load(shaders::deep_vert, shaders::deep_depth_frag);
    depth_view_proj_ = depth_program_.location("viewProj");
    depth_offset_ = depth_program_.location("offset");
    // A framebuffer of depths alone, `boxes` of them side by side.
    const auto load = [](unsigned int& map, unsigned int& frame, int boxes) {
        map = rlLoadTextureDepth(boxes * kTerrainSide, kTerrainSide, false);
        if (map == 0) return false;
        frame = rlLoadFramebuffer();
        rlEnableFramebuffer(frame);
        draw_only_depths();
        rlFramebufferAttach(frame, map, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
        const bool complete = rlFramebufferComplete(frame);
        if (!complete) {
            TraceLog(LOG_WARNING, "Sphorex: the deep planet's map of the terrain's shadows is not complete");
            rlUnloadFramebuffer(frame);  // with its depths
            map = frame = 0;
        }
        rlDisableFramebuffer();
        return complete;
    };
    if (load(terrain_map_, terrain_frame_, 2)) {
        compare_depths(terrain_map_);
        if (!load(terrain_aside_, terrain_aside_frame_, 1)) {
            rlUnloadFramebuffer(terrain_frame_);
            terrain_map_ = terrain_frame_ = 0;
        }
    }
}

/// The program of the clouds' shadows, and their map.
void DeepRenderer::load_cloud_shadows() {
    shadow_program_.load(shaders::deep_vert, shaders::deep_cloud_shadow_frag);
    const auto shadow_at = [this](const char* name) { return shadow_program_.location(name); };
    shadow_uniforms_ = {.view_proj = shadow_at("viewProj"), .offset = shadow_at("offset"),
                        .eye_world = shadow_at("eyeWorld"), .sea_radius = shadow_at("seaRadius"),
                        .pass = shadow_at("pass"), .sky_look = shadow_at("skyLook"),
                        .center = shadow_at("mapCenter"), .sun_dir = shadow_at("sunDir"),
                        .ceiling = shadow_at("ceiling"), .back_reach = shadow_at("backReach"),
                        .depth_share = shadow_at("depthShare")};
    shadow_map_ = rlLoadTexture(nullptr, kShadowSide, kShadowSide, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    // Blended between texels, for the soft edges of the shadows
    // (deep_shadows.glsl); the heights are read each texel on its own.
    rlTextureParameters(shadow_map_, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(shadow_map_, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(shadow_map_, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
    rlTextureParameters(shadow_map_, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
    shadow_frame_ = rlLoadFramebuffer();
    rlFramebufferAttach(shadow_frame_, shadow_map_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(shadow_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's map of the clouds' shadows is not complete");
    }
    rlDisableFramebuffer();
}

void DeepRenderer::draw_cloud_shadow(const DeepCamera& camera) {
    if (shadow_frame_ == 0 || dot(air_.sun, air_.up) < kShadowLowestSun ||
        (sky_drawn_.empty() && sky_going_.empty())) {
        shadow_drawn_ = false;
        return;
    }
    const bool fading = !sky_going_.empty() || !sky_coming_.empty();
    const double fade = fading ? sky_fade() : 1.0;
    const bool fade_kept =
        fade >= 1.0 ? shadow_fade_ >= 1.0 : std::abs(fade - shadow_fade_) < kShadowFadeStep;
    const bool fresh = shadow_drawn_ && shadow_sky_ == sky_number_ && fade_kept &&
                       std::acos(std::clamp(dot(shadow_sun_, air_.sun), -1.0, 1.0)) < kShadowTurnRad &&
                       (camera.eye - shadow_origin_).length() < kShadowMoveM;
    if (fresh) return;
    // Its axes over the ground, along the sun's rays: a point is where its
    // ray meets the level of the eye, so that each texel is as wide on the
    // ground however high the sun (across the rays, a low sun would stretch
    // it into squares of hundreds of metres). Its centre on the eye's,
    // moved by less than a texel to fixed texels, so that the shadows do
    // not jump sideways when it is drawn again.
    const Vec3 any = std::abs(air_.up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 east = cross(any, air_.up).normalized();
    const Vec3 north = cross(air_.up, east);
    const double rise = dot(air_.sun, air_.up);
    const Vec3 u = east - air_.up * (dot(air_.sun, east) / rise);
    const Vec3 v = north - air_.up * (dot(air_.sun, north) / rise);
    const double texel = kShadowWidthM / kShadowSide;
    const auto snap = [&](double x) { return texel * std::floor(x / texel) - x; };
    const Vec3 center = east * snap(dot(camera.eye, u)) + north * snap(dot(camera.eye, v));
    shadow_origin_ = camera.eye + center;
    shadow_sun_ = air_.sun;
    shadow_sky_ = sky_number_;
    shadow_fade_ = fade;
    shadow_u_ = u / kShadowWidthM;
    shadow_v_ = v / kShadowWidthM;
    // From the eye to clip space: by u and v over half the width,
    // the depth the same for all (none is tested).
    const double half = 0.5 * kShadowWidthM;
    const std::array<std::array<double, 4>, 4> rows{{{u.x / half, u.y / half, u.z / half, -dot(center, u) / half},
                                                     {v.x / half, v.y / half, v.z / half, -dot(center, v) / half},
                                                     {0.0, 0.0, 0.0, 0.0},
                                                     {0.0, 0.0, 0.0, 1.0}}};
    std::array<float, 16> by_columns{};
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) by_columns[c * 4 + r] = static_cast<float>(rows[r][c]);
    }
    const ShadowUniforms& s = shadow_uniforms_;
    shadow_program_.set(s.view_proj, to_matrix(by_columns));
    shadow_program_.set(s.eye_world, camera.eye);
    shadow_program_.set(s.sea_radius, static_cast<float>(air_.sea_radius));
    shadow_program_.set(s.center, center);
    shadow_program_.set(s.sun_dir, air_.sun);
    shadow_program_.set(s.ceiling, kShadowCeilingM);
    shadow_program_.set(s.back_reach, kShadowBackM);
    SetShaderValueV(shadow_program_.shader, s.sky_look, kSkyLook.data(), SHADER_UNIFORM_VEC4, kSkyLooks);

    // All lets the sun through, and nothing stands in it, until the faces
    // say otherwise.
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(shadow_frame_);
    rlViewport(0, 0, kShadowSide, kShadowSide);
    rlClearColor(255, 0, 0, 255);
    rlClearScreenBuffers();
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    // First what they let through, multiplied (red); then the lowest and
    // highest of them, the most of each (green and blue).
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) {
            rlSetBlendFactors(RL_ZERO, RL_SRC_COLOR, RL_FUNC_ADD);
            rlColorMask(true, false, false, false);
        } else {
            rlSetBlendFactors(RL_ONE, RL_ONE, RL_MAX);
            rlColorMask(false, true, true, false);
        }
        rlSetBlendMode(RL_BLEND_CUSTOM);
        shadow_program_.use();  // raylib leaves none in use as it changes how colours blend
        shadow_program_.set(s.pass, pass);
        // While the sky fades in, those of the last that it has not too.
        const auto cast = [&](const std::shared_ptr<const ChunkMesh>& mesh, double share) {
            const GpuMesh& gpu = sky_meshes_.at(mesh.get()).gpu;
            if (gpu.array == 0 || gpu.translucent == 0) return;
            shadow_program_.set_in_use(s.depth_share, static_cast<float>(share));
            shadow_program_.set_in_use(s.offset, gpu.origin - camera.eye);
            rlEnableVertexArray(gpu.array);
            draw_triangles(static_cast<std::size_t>(gpu.opaque), gpu.translucent);
        };
        for (const auto& mesh : sky_drawn_) cast(mesh, sky_coming_.contains(mesh.get()) ? fade : 1.0);
        for (const auto& mesh : sky_going_) cast(mesh, 1.0 - fade);
        rlDisableVertexArray();
    }
    rlColorMask(true, true, true, true);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    rlDisableFramebuffer();
    shadow_drawn_ = true;
}

void DeepRenderer::draw_terrain_shadow(const DeepWorld& world, const DeepCamera& camera) {
    if (terrain_frame_ == 0 || dot(air_.sun, air_.up) < -0.02) {
        for (TerrainBox& box : terrain_boxes_) box.drawn = false;
        terrain_drawing_.reset();
        terrain_waiting_ = false;
        return;
    }
    const Vec3 watched = camera.watched();
    std::size_t left = shadows_at_once_ ? std::numeric_limits<std::size_t>::max() : kTerrainTriangles;
    for (std::size_t k = 0; k < terrain_boxes_.size(); ++k) {
        if (!terrain_shadow_lost(k, watched)) continue;
        begin_terrain_shadow(k, world, camera, true);
        (void)go_on_with_terrain_shadow(left);
    }
    do {
        for (std::size_t i = 1; i <= terrain_boxes_.size() && !terrain_drawing_; ++i) {
            const std::size_t k = (terrain_last_ + i) % terrain_boxes_.size();
            if (terrain_shadow_stale(k, world, watched)) begin_terrain_shadow(k, world, camera, false);
        }
        terrain_waiting_ = terrain_drawing_.has_value();
    } while (terrain_drawing_ && left > 0 && go_on_with_terrain_shadow(left));
}

bool DeepRenderer::terrain_shadow_lost(std::size_t k, const Vec3& watched) const {
    const TerrainBox& box = terrain_boxes_[k];
    return !box.drawn || box.grid.angle_to(air_.sun) > kTerrainLost * kTerrainTurnRad ||
           (watched - box.watched).length() > kTerrainLost * kTerrainMoveM[k];
}

bool DeepRenderer::terrain_shadow_stale(std::size_t k, const DeepWorld& world, const Vec3& watched) {
    TerrainBox& box = terrain_boxes_[k];
    if (box.grid.angle_to(air_.sun) >= kTerrainTurnRad || (watched - box.watched).length() >= kTerrainMoveM[k]) {
        return true;
    }
    // Those out of the view too: their trees' shadows fall into it.
    const std::vector<ChunkKey>& chunks = world.casting();
    if (box.uploads == uploads_ && box.chunks == chunks) return false;
    // With no more chunks on their way there is nothing to wait for.
    const bool coming = world.picking() || world.store().pending() > 0;
    if (coming && GetTime() - box.time < kTerrainChunksS[k]) return false;
    // Other chunks are drawn, or made again: drawn again only if those
    // within it changed.
    std::vector<std::uint64_t> meshes;
    for (const ChunkKey& key : terrain_shadow_chunks(k, world, box.grid, box.centre)) {
        meshes.push_back(meshes_.find(key)->second.serial);
    }
    std::sort(meshes.begin(), meshes.end());
    box.chunks = chunks;
    box.uploads = uploads_;
    return meshes != box.meshes;
}

std::vector<ChunkKey> DeepRenderer::terrain_shadow_chunks(std::size_t k, const DeepWorld& world, const ShadowGrid& grid,
                                                          const Vec3& centre) const {
    std::vector<ChunkKey> out;
    const double across_reach = kTerrainHalfM[k] * std::sqrt(2.0);
    const Vec3 w = grid.sun();
    for (const ChunkKey& key : world.casting()) {
        const auto found = meshes_.find(key);
        if (found == meshes_.end() || found->second.array == 0 || found->second.opaque == 0) continue;
        const GpuMesh& mesh = found->second;
        const Vec3 at = mesh.origin - centre;
        const double along = dot(at, w);
        if (std::abs(along) > kTerrainDepthM[k] + mesh.reach) continue;
        if ((at - w * along).length() > across_reach + mesh.reach) continue;
        out.push_back(key);
    }
    return out;
}

void DeepRenderer::begin_terrain_shadow(std::size_t k, const DeepWorld& world, const DeepCamera& camera, bool whole) {
    TerrainDrawing& drawing = terrain_drawing_.emplace();
    drawing.k = k;
    drawing.whole = whole;
    TerrainBox& box = drawing.box;
    box.grid = terrain_boxes_[k].grid;
    const double half = kTerrainHalfM[k], depth = kTerrainDepthM[k];
    // Its centre on the eye's (or what it watches), moved by less than a texel to those of
    // its grid, so that the shadows do not jump sideways when it is drawn
    // again. Its axes are across the sun's rays, and along them towards it.
    const double texel = 2.0 * half / kTerrainSide;
    const Vec3 watched = camera.watched();
    box.grid.turn_to(air_.sun, watched, kTerrainTurnRad);
    const Vec3 c = box.grid.centre_near(watched, texel) - camera.eye;
    const Vec3 &u = box.grid.u(), &v = box.grid.v(), &w = box.grid.sun();
    // From the eye to clip space: across by u and v, and the nearer the
    // sun the less deep.
    const std::array<std::array<double, 4>, 4> rows{{{u.x / half, u.y / half, u.z / half, -dot(c, u) / half},
                                                     {v.x / half, v.y / half, v.z / half, -dot(c, v) / half},
                                                     {-w.x / depth, -w.y / depth, -w.z / depth, dot(c, w) / depth},
                                                     {0.0, 0.0, 0.0, 1.0}}};
    std::array<float, 16> by_columns{};
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t col = 0; col < 4; ++col) by_columns[col * 4 + r] = static_cast<float>(rows[r][col]);
    }
    box.drawn = true;
    box.eye = camera.eye;
    box.watched = watched;
    box.centre = camera.eye + c;
    box.chunks = world.casting();
    box.uploads = uploads_;
    box.time = GetTime();
    box.clip = to_matrix(by_columns);
    box.texel = texel;
    drawing.chunks = terrain_shadow_chunks(k, world, box.grid, box.centre);
    box.meshes.reserve(drawing.chunks.size());
}

bool DeepRenderer::go_on_with_terrain_shadow(std::size_t& left) {
    TerrainDrawing& drawing = *terrain_drawing_;
    TerrainBox& box = drawing.box;
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(terrain_aside_frame_);
    rlEnableDepthTest();
    rlEnableDepthMask();
    rlDisableBackfaceCulling();
    rlViewport(0, 0, kTerrainSide, kTerrainSide);
    if (!drawing.cleared) rlClearScreenBuffers();
    drawing.cleared = true;
    depth_program_.use();
    depth_program_.set(depth_view_proj_, box.clip);
    // In a list, if the GPU can: each mesh's offset is its own (MeshArena::Chunk).
    const bool list = arena_.lists();
    if (list) depth_program_.set_in_use(depth_offset_, Vec3{});
    for (; drawing.next < drawing.chunks.size() && (drawing.whole || left > 0); ++drawing.next) {
        // Gone since it began, it is not in box.meshes: the box is drawn again.
        const auto found = meshes_.find(drawing.chunks[drawing.next]);
        if (found == meshes_.end() || found->second.array == 0 || found->second.opaque == 0) continue;
        const GpuMesh& mesh = found->second;
        box.meshes.push_back(mesh.serial);
        left -= std::min(left, static_cast<std::size_t>(mesh.opaque) / 3);
        const Vec3 offset = mesh.origin - box.eye;
        if (list) {
            arena_.add_chunk({.offset = {static_cast<float>(offset.x), static_cast<float>(offset.y),
                                         static_cast<float>(offset.z)}});
            arena_.add_range(mesh.place, 0, mesh.opaque);
            continue;
        }
        depth_program_.set_in_use(depth_offset_, offset);
        rlEnableVertexArray(mesh.array);
        draw_triangles(mesh.place.index, mesh.opaque, mesh.base_vertex());
    }
    if (list) {
        rlEnableVertexArray(arena_.array());
        arena_.draw_list();
    }
    rlDisableVertexArray();
    const bool done = drawing.next == drawing.chunks.size();
    if (done) {
        // To its place in the map, which is of the same depths.
        constexpr int kDepths = 0x0100;  // GL_DEPTH_BUFFER_BIT, which rlgl does not name
        const int x = static_cast<int>(drawing.k) * kTerrainSide;
        rlBindFramebuffer(RL_READ_FRAMEBUFFER, terrain_aside_frame_);
        rlBindFramebuffer(RL_DRAW_FRAMEBUFFER, terrain_frame_);
        rlBlitFramebuffer(0, 0, kTerrainSide, kTerrainSide, x, 0, x + kTerrainSide, kTerrainSide, kDepths);
        std::sort(box.meshes.begin(), box.meshes.end());
        terrain_last_ = drawing.k;
        terrain_boxes_[drawing.k] = std::move(box);
        terrain_drawing_.reset();
    }
    rlEnableBackfaceCulling();
    rlDisableFramebuffer();
    return done;
}

DeepRenderer::LitUniforms DeepRenderer::LitUniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.sunlight = at("sunLight"), .cloud_shadow = at("cloudShadow"), .center = at("shadowCenter"),
            .u = at("shadowU"), .v = at("shadowV"), .ceiling = at("shadowCeiling"), .on = at("shadowOn"),
            .terrain_shadow = at("terrainShadow"), .terrain_clip = at("terrainClip"),
            .terrain_shift = at("terrainShift"), .terrain_texel = at("terrainTexel"), .terrain_on = at("terrainOn")};
}

void DeepRenderer::set_shadows(const Program& program, const LitUniforms& at, const DeepCamera& camera,
                               const DeepLight& light) const {
    program.set(at.sunlight, static_cast<float>(std::clamp(light.sunlight, 0.0, 1.0)));
    program.set(at.on, shadow_drawn_ ? 1.0f : 0.0f);
    program.set(at.center, shadow_origin_ - camera.eye);
    program.set(at.u, shadow_u_);
    program.set(at.v, shadow_v_);
    program.set(at.ceiling, static_cast<float>(kShadowCeilingM));
    program.set(at.cloud_shadow, kShadowSlot);
    bind_texture(kShadowSlot, shadow_drawn_ ? shadow_map_ : 0, false);
    const bool terrain = terrain_boxes_[0].drawn && terrain_boxes_[1].drawn;
    std::array<Matrix, 2> clips{};
    std::array<Vec3, 2> shifts{};
    std::array<float, 2> texels{};
    for (std::size_t k = 0; k < 2; ++k) {
        const TerrainBox& box = terrain_boxes_[k];
        clips[k] = box.clip;
        shifts[k] = camera.eye - box.eye;  // from the eye then to the eye now
        texels[k] = static_cast<float>(box.texel);
    }
    program.set(at.terrain_on, terrain ? 1.0f : 0.0f);
    program.use();
    if (at.terrain_clip >= 0) rlSetUniformMatrices(at.terrain_clip, clips.data(), 2);
    program.set(at.terrain_shift, std::span<const Vec3>(shifts));
    SetShaderValueV(program.shader, at.terrain_texel, texels.data(), SHADER_UNIFORM_FLOAT, 2);
    program.set(at.terrain_shadow, kTerrainSlot);
    bind_texture(kTerrainSlot, terrain ? terrain_map_ : 0, false);
}

}  // namespace sphorex::viewer
