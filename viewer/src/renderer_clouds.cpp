// The renderer's clouds, rain and snow, as faces of the planet's cells.
#include "renderer.hpp"

#include "gl_calls.hpp"
#include "renderer_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <future>
#include <utility>
#include <vector>

namespace sphorex::viewer {

using namespace rendering;

namespace {

/// What draw_cloud_faces() draws at once, as the shader knows it.
enum CloudPart { kCloudWalls = 0, kCloudTops = 1, kCloudBottoms = 2 };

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

}  // namespace

void SceneRenderer::upload_clouds(const CloudLayer& layer) {
    finish_clouds();  // of the layer before
    const int segments = std::max(1, layer.tessellation);
    const bool new_segments = segments != cloud_segments_;
    // Their vertex arrays have the triangles of other segments.
    auto drop_spares = [&] {
        for (auto& spares : cloud_copy_.spares) {
            for (Buffer& spare : spares) spare.release();
        }
    };
    if (new_segments) {
        // The faces drawn meanwhile would have the triangles of the others:
        // these are copied at once (it is a new scene anyway).
        cloud_segments_ = segments;
        drop_spares();
        if (cloud_indices_ != 0) rlUnloadVertexBuffer(cloud_indices_);
        const std::vector<std::uint16_t> indices = cloud_indices(segments);
        cloud_indices_ = rlLoadVertexBufferElement(
            indices.data(), static_cast<int>(indices.size() * sizeof(std::uint16_t)), false);
    }
    cloud_copy_.clouds = stage_cloud_faces(layer, cloud_copy_.spares[0]);
    cloud_copy_.rain = stage_cloud_faces(layer.rain, cloud_copy_.spares[1]);
    cloud_copy_.high = stage_cloud_faces(layer.high, cloud_copy_.spares[2]);
    cloud_copy_.copy = std::async(std::launch::async, [&layer, mapped = cloud_copy_.mapped, radii = radii_] {
        for (const CloudCopy::Mapped& m : mapped) {
            std::memcpy(m.memory, m.faces->data(), m.faces->size() * sizeof(CloudFace));
        }
        // Halfway up the cells of each column, on average.
        double sum = 0.0;
        std::size_t count = 0;
        for (const CloudFaces* faces : {static_cast<const CloudFaces*>(&layer), &layer.high}) {
            for (const CloudFace& cap : faces->caps) {
                if (cap.end >= radii.size() || cap.first >= cap.end) continue;
                sum += 0.5 * (static_cast<double>(radii[cap.first]) + static_cast<double>(radii[cap.end]));
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : 0.0f;
    });
    cloud_copy_.pending = true;
    if (new_segments) {
        finish_clouds();
        drop_spares();  // those drawn until now
    }
}

SceneRenderer::CloudBuffers SceneRenderer::stage_cloud_faces(const CloudFaces& faces, std::array<Buffer, 2>& spares) {
    /// Room to spare in a new buffer, for the clouds to grow into.
    constexpr double kRoom = 1.25;
    CloudBuffers buffers;
    auto stage = [&](const std::vector<CloudFace>& from, Buffer& spare, Buffer& to) {
        if (from.empty()) return;  // the spare is kept
        const std::size_t bytes = from.size() * sizeof(CloudFace);
        to = std::exchange(spare, {});
        if (to.capacity < bytes) {
            to.release();
            to.capacity = static_cast<std::size_t>(kRoom * static_cast<double>(bytes));
            to.buffer = rlLoadVertexBuffer(nullptr, static_cast<int>(to.capacity), true);
        }
        void* memory = map_buffer(to.buffer, bytes);
        if (memory == nullptr) {
            rlUpdateVertexBuffer(to.buffer, from.data(), static_cast<int>(bytes), 0);
            return;
        }
        cloud_copy_.mapped.push_back({to.buffer, memory, &from});
    };
    stage(faces.caps, spares[0], buffers.caps);
    stage(faces.walls, spares[1], buffers.walls);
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
    return buffers;
}

void SceneRenderer::attach_cloud_array(Buffer& buffer) const {
    if (buffer.buffer == 0 || buffer.array != 0) return;  // none, or a spare that has it
    buffer.array = rlLoadVertexArray();
    rlEnableVertexArray(buffer.array);
    rlEnableVertexBufferElement(cloud_indices_);  // the vertex array keeps it
    rlEnableVertexBuffer(buffer.buffer);
    for (unsigned int location = 0; location < 4; ++location) {
        rlEnableVertexAttribute(location);
        rlSetVertexAttributeDivisor(location, 1);
    }
    rlDisableVertexArray();
    rlDisableVertexBuffer();
}

void SceneRenderer::finish_clouds() {
    CloudCopy& copy = cloud_copy_;
    if (!copy.pending) return;
    cloud_shadow_radius_ = copy.copy.get();
    for (const CloudCopy::Mapped& m : copy.mapped) {
        if (!unmap_buffer(m.buffer)) {
            rlUpdateVertexBuffer(m.buffer, m.faces->data(), static_cast<int>(m.faces->size() * sizeof(CloudFace)), 0);
        }
    }
    const std::array<std::pair<CloudBuffers*, CloudBuffers*>, 3> layers{
        {{&clouds_, &copy.clouds}, {&rain_, &copy.rain}, {&high_, &copy.high}}};
    for (std::size_t i = 0; i < layers.size(); ++i) {
        auto [live, staged] = layers[i];
        attach_cloud_array(staged->caps);
        attach_cloud_array(staged->walls);
        // Those drawn until now are the spares for the next ones.
        for (auto [old, spare] : {std::pair{&live->caps, &copy.spares[i][0]}, {&live->walls, &copy.spares[i][1]}}) {
            if (old->buffer == 0) continue;
            if (spare->capacity < old->capacity) std::swap(*spare, *old);
            old->release();
        }
        *live = std::move(*staged);
        *staged = {};
    }
    ++clouds_revision_;
    copy.mapped.clear();
    copy.pending = false;
}

void SceneRenderer::begin_cloud_faces(const Matrix& clip, double fade, double streak_seconds) const {
    rlEnableShader(cloud_shader_.shader.id);
    rlSetUniformMatrix(cloud_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], clip);
    rlSetUniform(segments_loc_, &cloud_segments_, RL_SHADER_UNIFORM_INT, 1);
    const auto faded = static_cast<float>(fade);
    rlSetUniform(fade_loc_, &faded, RL_SHADER_UNIFORM_FLOAT, 1);
    constexpr float kOwnRadii = 0.0f;
    rlSetUniform(cap_radius_loc_, &kOwnRadii, RL_SHADER_UNIFORM_FLOAT, 1);
    constexpr float kAsColored = 1.0f;
    rlSetUniform(density_loc_, &kAsColored, RL_SHADER_UNIFORM_FLOAT, 1);
    // The faces' colours and no streaks, unless draw_clouds() says otherwise.
    constexpr float kAll = 1.0f, kNone = 0.0f;
    rlSetUniform(color_share_loc_, &kAll, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(streak_share_loc_, &kNone, RL_SHADER_UNIFORM_FLOAT, 1);
    // Nor the sheen of the star, which only the clouds seen get (not their
    // shadows, nor the rain).
    rlSetUniform(sheen_loc_, &kNone, RL_SHADER_UNIFORM_FLOAT, 1);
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
                                     bool both_sides, bool walls) const {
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
    if (walls) draw(buffers.walls, kCloudWalls, 0, wall_indices, [](const CloudBuffers::Block& b) { return b.walls; });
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
    begin_cloud_faces(world_to_clip(), drawn_fade(fade), streak_seconds);
    const View seen = view(camera);
    auto draw_density = [&](double times) {
        const auto value = static_cast<float>(times);
        rlSetUniform(density_loc_, &value, RL_SHADER_UNIFORM_FLOAT, 1);
    };
    // From orbit the rain is a colour; on the surface, only its streaks.
    auto shares = [&](double color, double streaks, double sheen = 1.0) {
        const auto c = static_cast<float>(color), s = static_cast<float>(streaks), g = static_cast<float>(sheen);
        rlSetUniform(color_share_loc_, &c, RL_SHADER_UNIFORM_FLOAT, 1);
        rlSetUniform(streak_share_loc_, &s, RL_SHADER_UNIFORM_FLOAT, 1);
        rlSetUniform(sheen_loc_, &g, RL_SHADER_UNIFORM_FLOAT, 1);
    };
    auto draw_rain = [&] {
        if (!rain) return;
        shares(1.0 - surface, surface, 0.0);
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

}  // namespace sphorex::viewer
