// The renderer's clouds, rain and snow, as faces of the planet's cells.
#include "renderer.hpp"

#include "gl_calls.hpp"
#include "renderer_internal.hpp"
#include "shaders.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <future>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::viewer::rendering {

namespace {

/// What draw_faces() draws at once, as the shader knows it.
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

CloudPass::CloudPass() {
    const std::string lit = lit_prelude();
    std::string vertex_code = lit + shaders::clouds_vert;
    const std::string max_boundaries = "MAX_BOUNDARIES";
    vertex_code.replace(vertex_code.find(max_boundaries), max_boundaries.size(), std::to_string(kMaxShells + 1));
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
    vertex_code.insert(vertex_code.find('\n') + 1, streak_defines + look_defines);
    std::string fragment_code = lit + shaders::clouds_frag;
    fragment_code.insert(fragment_code.find('\n') + 1, streak_defines);
    program_.load(vertex_code.c_str(), fragment_code.c_str());
    segments_loc_ = program_.location("segments");
    part_ = program_.location("part");
    radii_loc_ = program_.location("radii");
    fade_ = program_.location("fade");
    cap_radius_ = program_.location("capRadius");
    density_ = program_.location("density");
    least_opacity_ = program_.location("leastOpacity");
    color_share_ = program_.location("colorShare");
    sheen_ = program_.location("sheen");
    streak_share_ = program_.location("streakShare");
    streak_time_ = program_.location("streakTime");
    rain_frames_ = program_.location("rainFrames");
    snow_frames_ = program_.location("snowFrames");
    program_.set_sampler("rainMap", kRainSlot);
    program_.set_sampler("snowMap", kSnowSlot);
}

CloudPass::~CloudPass() {
    finish();  // its threads write into the buffers
    for (Buffer* buffer : {&clouds_.caps, &clouds_.walls, &rain_.caps, &rain_.walls, &high_.caps, &high_.walls}) {
        buffer->release();
    }
    for (auto& spares : copy_.spares) {
        for (Buffer& spare : spares) spare.release();
    }
    if (indices_ != 0) rlUnloadVertexBuffer(indices_);
    rlUnloadTexture(corner_texture_);
    for (Texture2D* t : {&rain_streaks_.texture, &snow_streaks_.texture}) {
        if (t->id != 0) UnloadTexture(*t);
    }
    program_.unload();
}

void CloudPass::upload_columns(PreparedScene& prepared) {
    rlUnloadTexture(corner_texture_);
    corner_texture_ = 0;
    radii_ = std::move(prepared.radii);
    cones_ = std::move(prepared.cones);
    level_blocks_ = std::move(prepared.cloud_level_blocks);
    if (prepared.corner_texels.empty()) return;
    corner_texture_ = rlLoadTexture(prepared.corner_texels.data(), 3 * kColumnsPerRow, prepared.corner_rows,
                                    RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
}

bool CloudPass::Streaks::load(const char* path) {
    if (!FileExists(path)) return false;
    int count = 0;
    Image image = LoadImageAnim(path, &count);  // the frames one under the other
    if (image.data == nullptr || count <= 0) return false;
    Texture2D loaded = LoadTextureFromImage(image);
    UnloadImage(image);
    if (loaded.id == 0) return false;
    smooth_and_repeat(loaded);
    if (texture.id != 0) UnloadTexture(texture);
    texture = loaded;
    frames = count;
    return true;
}

bool CloudPass::load_streaks(const char* rain_path, const char* snow_path) {
    const bool both = rain_streaks_.load(rain_path);
    return snow_streaks_.load(snow_path) && both;
}

void CloudPass::upload(const CloudLayer& layer) {
    finish();  // of the layer before
    // The plain grid has no columns of clouds, so no mesh: its layer is empty.
    const int segments = std::max(1, layer.mesh ? layer.mesh->tessellation : segments_);
    const bool new_segments = segments != segments_;
    // Their vertex arrays have the triangles of other segments.
    auto drop_spares = [&] {
        for (auto& spares : copy_.spares) {
            for (Buffer& spare : spares) spare.release();
        }
    };
    if (new_segments) {
        // The faces drawn meanwhile would have the triangles of the others:
        // these are copied at once (it is a new scene anyway).
        segments_ = segments;
        drop_spares();
        if (indices_ != 0) rlUnloadVertexBuffer(indices_);
        const std::vector<std::uint16_t> indices = cloud_indices(segments);
        indices_ = rlLoadVertexBufferElement(indices.data(), static_cast<int>(indices.size() * sizeof(std::uint16_t)),
                                             false);
    }
    copy_.clouds = stage(layer, copy_.spares[0]);
    copy_.rain = stage(layer.rain, copy_.spares[1]);
    copy_.high = stage(layer.high, copy_.spares[2]);
    // Of the planet's columns, not of the coarse ones too.
    const std::size_t fine_blocks = level_blocks_.size() > 1 ? level_blocks_[1] : level_blocks_.size();
    copy_.copy = std::async(std::launch::async, [&layer, mapped = copy_.mapped, radii = radii_, fine_blocks] {
        for (const Copy::Mapped& m : mapped) {
            std::memcpy(m.memory, m.faces->data(), m.faces->size() * sizeof(CloudFace));
        }
        // Halfway up the cells of each column, on average.
        double sum = 0.0;
        std::size_t count = 0;
        for (const CloudFaces* faces : {static_cast<const CloudFaces*>(&layer), &layer.high}) {
            const std::size_t caps =
                fine_blocks > 0 && fine_blocks <= faces->blocks.size() ? faces->blocks[fine_blocks - 1].caps_end
                                                                       : faces->caps.size();
            for (const CloudFace& cap : std::span(faces->caps).first(caps)) {
                if (cap.end >= radii.size() || cap.first >= cap.end) continue;
                sum += 0.5 * (static_cast<double>(radii[cap.first]) + static_cast<double>(radii[cap.end]));
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : 0.0f;
    });
    copy_.pending = true;
    if (new_segments) {
        finish();
        drop_spares();  // those drawn until now
    }
}

CloudPass::Buffers CloudPass::stage(const CloudFaces& faces, std::array<Buffer, 2>& spares) {
    /// Room to spare in a new buffer, for the clouds to grow into.
    constexpr double kRoom = 1.25;
    Buffers buffers;
    auto stage_faces = [&](const std::vector<CloudFace>& from, Buffer& spare, Buffer& to) {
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
        copy_.mapped.push_back({to.buffer, memory, &from});
    };
    stage_faces(faces.caps, spares[0], buffers.caps);
    stage_faces(faces.walls, spares[1], buffers.walls);
    CloudFaces::Block before;
    for (std::size_t b = 0; b < faces.blocks.size() && b < cones_.size(); ++b) {
        const CloudFaces::Block& block = faces.blocks[b];
        auto range = [](std::uint32_t first, std::uint32_t end) {
            return Range{static_cast<int>(first), static_cast<int>(end - first)};
        };
        if (block.first < block.end) {
            const auto& [direction, angle] = cones_[b];
            const auto level = static_cast<int>(std::upper_bound(level_blocks_.begin(), level_blocks_.end(), b) -
                                                level_blocks_.begin()) - 1;
            // With coarse levels, each block of every level is a detail patch.
            const std::size_t first = level_blocks_[static_cast<std::size_t>(level)];
            const int detail = level_blocks_.size() > 2 ? static_cast<int>(b - first) : -1;
            buffers.blocks.push_back({cone_patch(direction, angle, radii_[block.first], radii_[block.end]),
                                      range(before.caps_end, block.caps_end),
                                      range(before.walls_end, block.walls_end), block.end - block.first, level,
                                      detail});
        }
        before = block;
    }
    return buffers;
}

void CloudPass::attach_array(Buffer& buffer) const {
    if (buffer.buffer == 0 || buffer.array != 0) return;  // none, or a spare that has it
    buffer.array = rlLoadVertexArray();
    rlEnableVertexArray(buffer.array);
    rlEnableVertexBufferElement(indices_);  // the vertex array keeps it
    rlEnableVertexBuffer(buffer.buffer);
    for (unsigned int location = 0; location < 4; ++location) {
        rlEnableVertexAttribute(location);
        rlSetVertexAttributeDivisor(location, 1);
    }
    rlDisableVertexArray();
    rlDisableVertexBuffer();
}

void CloudPass::finish() {
    if (!copy_.pending) return;
    shadow_radius_ = copy_.copy.get();
    for (const Copy::Mapped& m : copy_.mapped) {
        if (!unmap_buffer(m.buffer)) {
            rlUpdateVertexBuffer(m.buffer, m.faces->data(), static_cast<int>(m.faces->size() * sizeof(CloudFace)), 0);
        }
    }
    const std::array<std::pair<Buffers*, Buffers*>, 3> layers{
        {{&clouds_, &copy_.clouds}, {&rain_, &copy_.rain}, {&high_, &copy_.high}}};
    for (std::size_t i = 0; i < layers.size(); ++i) {
        auto [live, staged] = layers[i];
        attach_array(staged->caps);
        attach_array(staged->walls);
        // Those drawn until now are the spares for the next ones.
        for (auto [old, spare] : {std::pair{&live->caps, &copy_.spares[i][0]}, {&live->walls, &copy_.spares[i][1]}}) {
            if (old->buffer == 0) continue;
            if (spare->capacity < old->capacity) std::swap(*spare, *old);
            old->release();
        }
        *live = std::move(*staged);
        *staged = {};
    }
    ++revision_;
    copy_.mapped.clear();
    copy_.pending = false;
}

void CloudPass::begin_faces(const Matrix& clip, double fade, double streak_seconds) const {
    program_.use();
    rlSetUniformMatrix(program_.mvp(), clip);
    program_.set(segments_loc_, segments_);
    program_.set(fade_, fade);
    program_.set(cap_radius_, 0.0f);  // their own radii
    program_.set(density_, 1.0f);     // as coloured
    // The faces' colours and no streaks, unless draw() says otherwise.
    program_.set(color_share_, 1.0f);
    program_.set(streak_share_, 0.0f);
    // Nor the sheen of the star, which only the clouds seen get (not their
    // shadows, nor the rain).
    program_.set(sheen_, 0.0f);
    // Whole loops of the animations go away, to keep the time precise.
    const auto loop = static_cast<double>(std::max(1, rain_streaks_.frames * snow_streaks_.frames)) / kStreakFps;
    program_.set(streak_time_, static_cast<float>(std::fmod(streak_seconds, loop)));
    program_.set(rain_frames_, rain_streaks_.frames);
    program_.set(snow_frames_, snow_streaks_.frames);
    for (const auto& [slot, streaks] : {std::pair{kRainSlot, &rain_streaks_}, std::pair{kSnowSlot, &snow_streaks_}}) {
        if (streaks->texture.id == 0) continue;
        rlActiveTextureSlot(slot);
        rlEnableTexture(streaks->texture.id);
    }
    rlSetUniform(radii_loc_, radii_.data(), RL_SHADER_UNIFORM_FLOAT, static_cast<int>(radii_.size()));
    use_texture(corner_texture_);
}

void CloudPass::end_faces() const {
    for (const int slot : {kRainSlot, kSnowSlot}) {
        rlActiveTextureSlot(slot);
        rlDisableTexture();
    }
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();
}

void CloudPass::draw_faces(const Buffers& buffers, const std::vector<bool>& in_sight, const Vec3& eye,
                           bool both_sides, bool walls) const {
    const int wall_indices = 6 * segments_, cap_indices = 3 * segments_ * segments_;
    auto draw = [&](const Buffer& buffer, int part, int first_index, int indices, auto&& range) {
        if (buffer.array == 0) return;
        program_.set(part_, part);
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
    auto caps = [](const Buffers::Block& b) { return b.caps; };
    // Over all the shells, the camera sees no cloud from below.
    if (eye.length() < static_cast<double>(radii_.back())) {
        draw(buffers.caps, kCloudBottoms, wall_indices + cap_indices, cap_indices, caps);
    }
    draw(buffers.caps, kCloudTops, wall_indices, cap_indices, caps);
    if (both_sides) rlDisableBackfaceCulling();  // their streaks; the shader leaves out the backs of the faces
    if (walls) draw(buffers.walls, kCloudWalls, 0, wall_indices, [](const Buffers::Block& b) { return b.walls; });
    if (both_sides) rlEnableBackfaceCulling();
    rlDisableVertexBuffer();
    rlDisableVertexArray();
}

void CloudPass::draw(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere,
                     const View& seen, bool clouds, bool rain, double fade, double streak_seconds, double density,
                     double surface, std::span<const int> levels) const {
    const bool high = clouds && !high_.blocks.empty();
    clouds = clouds && !clouds_.blocks.empty();
    rain = rain && !rain_.blocks.empty();
    if (corner_texture_ == 0 || (!clouds && !rain && !high)) return;
    rlDrawRenderBatchActive();  // what is batched must be in the depth buffer first
    const int cloud_levels = static_cast<int>(level_blocks_.size()) - 1;
    // The blocks in sight, each at the level of its patch.
    auto in_sight = [&](const Buffers& buffers) {
        std::vector<bool> seen_blocks(buffers.blocks.size());
        for (std::size_t i = 0; i < seen_blocks.size(); ++i) {
            const auto& block = buffers.blocks[i];
            seen_blocks[i] = drawn_at(block.level, block.detail, levels, cloud_levels) && seen.sees(block.patch);
        }
        return seen_blocks;
    };
    program_.set_lighting(camera, lighting, atmosphere);
    // The voxels are closed, so only their front faces (one layer of cloud
    // per cell); translucent: tested against the depth but not written into it.
    rlEnableBackfaceCulling();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    begin_faces(world_to_clip(), drawn_fade(fade), streak_seconds);
    // From orbit the rain is a colour; on the surface, only its streaks.
    auto shares = [&](double color, double streaks, double sheen = 1.0) {
        program_.set(color_share_, color);
        program_.set(streak_share_, streaks);
        program_.set(sheen_, sheen);
    };
    auto draw_rain = [&] {
        if (!rain) return;
        shares(1.0 - surface, surface, 0.0);
        program_.set(density_, 1.0);
        draw_faces(rain_, in_sight(rain_), seen.eye, true);
    };
    // The rain falls under the clouds, so from outside they are over it, and
    // from below it is before them.
    const bool from_outside = seen.eye.length() >= static_cast<double>(radii_.back());
    // The high clouds are over the others, thin: never thicker than one face each.
    auto draw_high = [&] {
        if (!high) return;
        shares(1.0, 0.0);
        program_.set(density_, 1.0);
        draw_faces(high_, in_sight(high_), seen.eye, false);
    };
    if (from_outside) draw_rain();
    if (!from_outside) draw_high();
    if (clouds) {
        shares(1.0, 0.0);
        program_.set(density_, density);
        const std::vector<bool> clouds_in_sight = in_sight(clouds_);
        if (density > 1.0) {
            // The faces are in no order: the far ones would show over the near
            // ones. First, the depths of those that hide what is behind.
            program_.set(least_opacity_, kHidingOpacity);
            rlColorMask(false, false, false, false);
            rlEnableDepthMask();
            draw_faces(clouds_, clouds_in_sight, seen.eye, false);
            rlDisableDepthMask();
            rlColorMask(true, true, true, true);
            program_.set(least_opacity_, 0.0f);
        }
        draw_faces(clouds_, clouds_in_sight, seen.eye, false);
    }
    if (from_outside) draw_high();
    if (!from_outside) draw_rain();
    end_faces();
    EndBlendMode();
    rlEnableDepthMask();
}

bool CloudPass::cast_any() const {
    return corner_texture_ != 0 && (!clouds_.blocks.empty() || !high_.blocks.empty());
}

void CloudPass::draw_shadow_casters(const ShadowBox& box, double fade) const {
    begin_faces(to_matrix(box.clip), fade, 0.0);
    // Each column casts one shadow, from its tops alone, all at one height:
    // what all its clouds let through, without the overlaps and the gaps of
    // those at other heights or of their walls, seen askew from the star.
    program_.set(cap_radius_, shadow_radius_);
    // Wherever it is day the star is over the clouds.
    const Vec3 far_away = box.star * (2.0 * static_cast<double>(radii_.back()));
    for (const Buffers* layer : {&high_, &clouds_}) {
        std::vector<bool> casting(layer->blocks.size());
        for (std::size_t i = 0; i < casting.size(); ++i) {
            casting[i] = layer->blocks[i].level == 0 && box.casts(layer->blocks[i].patch);
        }
        draw_faces(*layer, casting, far_away, false, false);
    }
    end_faces();
}

}  // namespace sphorex::viewer::rendering
