// The shadows that the terrain casts: see deep_terrain_shadow.hpp.
#include "render/deep_terrain_shadow.hpp"

#include "render/deep_renderer_shared.hpp"
#include "render/gl_calls.hpp"
#include "shaders.hpp"

#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <span>
#include <utility>

namespace sphorex::viewer {

namespace {

using deep_render::kTerrainSlot;

/// The map of the terrain's shadows: texels a side of each box, half the
/// width of each (m) around the eye, or what it looks at from afar
/// (DeepCamera::watched()), across the sun's rays, and how far
/// along them each reaches each way (m): the near box sharp, the far one
/// for the long shadows of the hills.
constexpr int kSide = 2048;
constexpr std::array<double, 2> kHalfM{1'500.0, 30'000.0};
constexpr std::array<double, 2> kDepthM{40'000.0, 150'000.0};
/// A box is drawn again when the sun has turned this much (rad) since, the
/// eye has gone this far (m) from where it was, or other chunks are drawn
/// within it, after this long at least (s) if more are coming: while the eye flies they come
/// every frame, and the near box drawn for each took a third of the GPU's
/// frame; else it stays as it is. Until the sun has turned so much the
/// texels stay where they are on the ground (ShadowGrid).
constexpr double kTurnRad = 0.002;
constexpr std::array<double, 2> kMoveM{200.0, 4'000.0};
constexpr std::array<double, 2> kChunksS{0.25, 1.0};
/// It is drawn over some frames, about this many triangles in each: some
/// 1 ms of the GPU's. Once the sun or the eye have gone this many times as far as that, all
/// of it in one: the eye is elsewhere, or the time flies.
constexpr std::size_t kTriangles = 1'000'000;
constexpr double kLost = 3.0;

}  // namespace

/// The program of the terrain's depths seen from the sun, and the map of
/// its shadows that they draw (none if the GPU cannot make it).
TerrainShadow::TerrainShadow() {
    program_.load(shaders::deep_vert, shaders::deep_depth_frag);
    view_proj_ = program_.location("viewProj");
    offset_ = program_.location("offset");
    eye_world_ = program_.location("eyeWorld");
    sea_radius_ = program_.location("seaRadius");
    cut_uniforms_ = CutUniforms::of(program_);
    // A framebuffer of depths alone, `boxes` of them side by side.
    const auto load = [](GpuTexture& map, GpuFramebuffer& frame, int boxes) {
        map = GpuTexture(rlLoadTextureDepth(boxes * kSide, kSide, false));
        if (map == 0) return false;
        frame = GpuFramebuffer(rlLoadFramebuffer());
        rlEnableFramebuffer(frame);
        draw_only_depths();
        rlFramebufferAttach(frame, map, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
        const bool complete = rlFramebufferComplete(frame);
        if (!complete) {
            TraceLog(LOG_WARNING, "Sphorex: the deep planet's map of the terrain's shadows is not complete");
            frame = {};
            map = {};
        }
        rlDisableFramebuffer();
        return complete;
    };
    if (load(map_, frame_, 2)) {
        compare_depths(map_);
        if (!load(aside_, aside_frame_, 1)) {
            frame_ = {};
            map_ = {};
        }
    }
}

void TerrainShadow::update(const Casters& casters, const DeepCamera& camera, const Vec3& sun) {
    if (frame_ == 0 || dot(sun, camera.eye.normalized()) < -0.02) {
        for (Box& box : boxes_) box.drawn = false;
        drawing_.reset();
        waiting_ = false;
        return;
    }
    const Vec3 watched = camera.watched();
    std::size_t left = at_once_ ? std::numeric_limits<std::size_t>::max() : kTriangles;
    for (std::size_t k = 0; k < boxes_.size(); ++k) {
        if (!lost(k, sun, watched)) continue;
        begin(k, casters, camera, sun, true);
        (void)go_on(casters, left);
    }
    do {
        for (std::size_t i = 1; i <= boxes_.size() && !drawing_; ++i) {
            const std::size_t k = (last_ + i) % boxes_.size();
            if (stale(k, casters, sun, watched)) begin(k, casters, camera, sun, false);
        }
        waiting_ = drawing_.has_value();
    } while (drawing_ && left > 0 && go_on(casters, left));
}

bool TerrainShadow::lost(std::size_t k, const Vec3& sun, const Vec3& watched) const {
    const Box& box = boxes_[k];
    return !box.drawn || box.grid.angle_to(sun) > kLost * kTurnRad ||
           (watched - box.watched).length() > kLost * kMoveM[k];
}

bool TerrainShadow::stale(std::size_t k, const Casters& casters, const Vec3& sun, const Vec3& watched) {
    const DeepWorld& world = casters.world;
    Box& box = boxes_[k];
    if (box.grid.angle_to(sun) >= kTurnRad || (watched - box.watched).length() >= kMoveM[k]) {
        return true;
    }
    // Those out of the view too: their trees' shadows fall into it.
    const std::vector<ChunkKey>& chunks = world.casting();
    if (box.uploads == casters.uploads && box.chunks == chunks && box.parts == world.parts()) return false;
    // With no more chunks on their way there is nothing to wait for.
    const bool coming = world.picking() || world.store().pending() > 0;
    if (coming && GetTime() - box.time < kChunksS[k]) return false;
    // Other chunks are drawn, or made again: drawn again only if those
    // within it changed.
    std::vector<std::uint64_t> meshes;
    std::vector<ChunkPart> cuts;
    for (const ChunkKey& key : chunks_within(k, casters, box.grid, box.centre)) {
        meshes.push_back(casters.meshes.find(key)->second.serial);
        std::ranges::copy(parts_of(world.parts(), key), std::back_inserter(cuts));
    }
    std::sort(meshes.begin(), meshes.end());
    std::sort(cuts.begin(), cuts.end());
    box.chunks = chunks;
    box.parts = world.parts();
    box.uploads = casters.uploads;
    return meshes != box.meshes || cuts != box.cuts;
}

std::vector<ChunkKey> TerrainShadow::chunks_within(std::size_t k, const Casters& casters, const ShadowGrid& grid,
                                                   const Vec3& centre) {
    std::vector<ChunkKey> out;
    const double across_reach = kHalfM[k] * std::sqrt(2.0);
    const Vec3 w = grid.sun();
    for (const ChunkKey& key : casters.world.casting()) {
        const auto found = casters.meshes.find(key);
        if (found == casters.meshes.end() || found->second.array == 0 || found->second.opaque == 0) continue;
        const GpuMesh& mesh = found->second;
        const Vec3 at = mesh.origin - centre;
        const double along = dot(at, w);
        if (std::abs(along) > kDepthM[k] + mesh.reach) continue;
        if ((at - w * along).length() > across_reach + mesh.reach) continue;
        out.push_back(key);
    }
    return out;
}

void TerrainShadow::begin(std::size_t k, const Casters& casters, const DeepCamera& camera, const Vec3& sun, bool whole) {
    Drawing& drawing = drawing_.emplace();
    drawing.k = k;
    drawing.whole = whole;
    Box& box = drawing.box;
    box.grid = boxes_[k].grid;
    const double half = kHalfM[k], depth = kDepthM[k];
    // Its centre on the eye's (or what it watches), moved by less than a texel to those of
    // its grid, so that the shadows do not jump sideways when it is drawn
    // again. Its axes are across the sun's rays, and along them towards it.
    const double texel = 2.0 * half / kSide;
    const Vec3 watched = camera.watched();
    box.grid.turn_to(sun, watched, kTurnRad);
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
    box.chunks = casters.world.casting();
    box.parts = casters.world.parts();
    box.uploads = casters.uploads;
    box.time = GetTime();
    box.clip = to_matrix(by_columns);
    box.texel = texel;
    drawing.chunks = chunks_within(k, casters, box.grid, box.centre);
    box.meshes.reserve(drawing.chunks.size());
}

bool TerrainShadow::go_on(const Casters& casters, std::size_t& left) {
    Drawing& drawing = *drawing_;
    Box& box = drawing.box;
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(aside_frame_);
    rlEnableDepthTest();
    rlEnableDepthMask();
    rlDisableBackfaceCulling();
    rlViewport(0, 0, kSide, kSide);
    if (!drawing.cleared) rlClearScreenBuffers();
    drawing.cleared = true;
    program_.use();
    program_.set(view_proj_, box.clip);
    // In a list, if the GPU can: each mesh's offset is its own (MeshArena::Chunk).
    const bool list = casters.arena.lists();
    if (list) program_.set_in_use(offset_, Vec3{});
    if (!box.parts.empty()) cut_by_distances(true);
    const DeepBall& ball = casters.world.ball();
    const double sea = casters.world.terrain().sea_radius();
    program_.set(eye_world_, box.eye);
    program_.set(sea_radius_, sea);
    for (; drawing.next < drawing.chunks.size() && (drawing.whole || left > 0); ++drawing.next) {
        // Gone since it began, it is not in box.meshes: the box is drawn again.
        const auto found = casters.meshes.find(drawing.chunks[drawing.next]);
        if (found == casters.meshes.end() || found->second.array == 0 || found->second.opaque == 0) continue;
        const GpuMesh& mesh = found->second;
        box.meshes.push_back(mesh.serial);
        const Vec3 offset = mesh.origin - box.eye;
        const auto draw = [&](const MeshArena::Cut& cut) {
            left -= std::min(left, static_cast<std::size_t>(mesh.opaque) / 3);
            if (list) {
                casters.arena.add_chunk({.offset = {static_cast<float>(offset.x), static_cast<float>(offset.y),
                                                    static_cast<float>(offset.z)},
                                         .cut = cut});
                casters.arena.add_range(mesh.place, 0, mesh.opaque);
                return;
            }
            program_.set_in_use(offset_, offset);
            cut_uniforms_.set_in_use(program_, cut);
            rlEnableVertexArray(mesh.array);
            draw_triangles(mesh.place.index, mesh.opaque, mesh.base_vertex());
        };
        const std::span<const ChunkPart> parts = parts_of(box.parts, drawing.chunks[drawing.next]);
        if (parts.empty()) draw({});
        for (const ChunkPart& part : parts) {
            box.cuts.push_back(part);
            draw(cut_of(ball, part, box.eye, sea));
        }
    }
    if (list) {
        rlEnableVertexArray(casters.arena.array());
        casters.arena.draw_list();
    }
    rlDisableVertexArray();
    if (!box.parts.empty()) cut_by_distances(false);
    const bool done = drawing.next == drawing.chunks.size();
    if (done) {
        // To its place in the map, which is of the same depths.
        constexpr int kDepths = 0x0100;  // GL_DEPTH_BUFFER_BIT, which rlgl does not name
        const int x = static_cast<int>(drawing.k) * kSide;
        rlBindFramebuffer(RL_READ_FRAMEBUFFER, aside_frame_);
        rlBindFramebuffer(RL_DRAW_FRAMEBUFFER, frame_);
        rlBlitFramebuffer(0, 0, kSide, kSide, x, 0, x + kSide, kSide, kDepths);
        std::sort(box.meshes.begin(), box.meshes.end());
        std::sort(box.cuts.begin(), box.cuts.end());
        last_ = drawing.k;
        boxes_[drawing.k] = std::move(box);
        drawing_.reset();
    }
    rlEnableBackfaceCulling();
    rlDisableFramebuffer();
    return done;
}

TerrainShadow::Uniforms TerrainShadow::Uniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.map = at("terrainShadow"), .clip = at("terrainClip"), .shift = at("terrainShift"),
            .texel = at("terrainTexel"), .on = at("terrainOn")};
}

void TerrainShadow::set(const Program& program, const Uniforms& at, const Vec3& eye) const {
    const bool drawn = boxes_[0].drawn && boxes_[1].drawn;
    std::array<Matrix, 2> clips{};
    std::array<Vec3, 2> shifts{};
    std::array<float, 2> texels{};
    for (std::size_t k = 0; k < 2; ++k) {
        const Box& box = boxes_[k];
        clips[k] = box.clip;
        shifts[k] = eye - box.eye;  // from the eye then to the eye now
        texels[k] = static_cast<float>(box.texel);
    }
    program.set(at.on, drawn ? 1.0f : 0.0f);
    program.use();
    if (at.clip >= 0) rlSetUniformMatrices(at.clip, clips.data(), 2);
    program.set(at.shift, std::span<const Vec3>(shifts));
    SetShaderValueV(program.shader, at.texel, texels.data(), SHADER_UNIFORM_FLOAT, 2);
    program.set(at.map, kTerrainSlot);
    bind_texture(kTerrainSlot, drawn ? map_ : 0u, false);
}

}  // namespace sphorex::viewer
