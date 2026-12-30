// The renderer of the deep planet: see deep_renderer.hpp and shaders/deep.*.
#include "render/deep_renderer.hpp"

#include "render/deep_renderer_shared.hpp"
#include "render/gl_calls.hpp"
#include "scene/atmosphere.hpp"
#include "scene/material_textures.hpp"
#include "shaders.hpp"
#include "ui/material_colors.hpp"

#include <rlgl.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

constexpr double kNear = 0.05;
using deep_render::kFar;
/// Meshes sent to the GPU each frame at most: some megabytes (a view of
/// some 2500 chunks in a quarter of a second at 60 frames a second).
constexpr std::size_t kUploadsPerFrame = 160;
/// Bytes of meshes kept on the GPU past those in use.
constexpr std::size_t kKeptBytes = std::size_t{384} << 20;
/// The eye's place is given to the shader's grain modulo this (m), which
/// floats hold exactly.
constexpr double kGrainWrapM = 4096.0;
/// The textures are laid by the up of a place this near (rad: some 20 km on
/// the Earth).
constexpr double kSteadyRad = 0.003;
/// The leaves' holes are gone this far from the eye (m; deep.frag's
/// kTextureEndM), and what is seen through them is drawn up to there.
constexpr double kLeafHolesM = 150.0;
/// How bright the far stars (assets/starmap.jpg) are drawn.
constexpr double kStarBrightness = 1.0;
/// The shafts of light are looked for this far through the air at most (m),
/// and the shadowed air dims this much more than the air's extinction alone
/// makes it (deep_rays.frag).
constexpr double kRaysReachM = 20'000.0;
constexpr double kRaysStrength = 3.0;

/// From the eye's place (it does not move: the world does) to clip space.
/// Only what is nearer than kNear is clipped by its depth: deep.frag writes
/// its own (gl_FragDepth). The depth in clip space is −kNear, whatever the
/// distance d (w), so z/w = −kNear/d: a far plane at kFar, as the usual
/// projection has, leaves z and w equal in floats once d is over a thousand
/// kilometres or so, and the faces seen from orbit fell beyond it here and
/// there, a frame at a time.
Matrix view_projection(const DeepCamera& camera, double aspect) {
    const DeepCamera::Frame f = camera.frame();
    const double t = 1.0 / std::tan(0.5 * camera.fovy);
    const std::array<std::array<double, 4>, 4> view{{{f.right.x, f.right.y, f.right.z, 0.0},
                                                      {f.up.x, f.up.y, f.up.z, 0.0},
                                                      {-f.ahead.x, -f.ahead.y, -f.ahead.z, 0.0},
                                                      {0.0, 0.0, 0.0, 1.0}}};
    const std::array<std::array<double, 4>, 4> projection{{{t / aspect, 0.0, 0.0, 0.0},
                                                            {0.0, t, 0.0, 0.0},
                                                            {0.0, 0.0, 0.0, -kNear},
                                                            {0.0, 0.0, -1.0, 0.0}}};
    std::array<float, 16> by_columns{};
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) {
            double sum = 0.0;
            for (std::size_t k = 0; k < 4; ++k) sum += projection[r][k] * view[k][c];
            by_columns[c * 4 + r] = static_cast<float>(sum);
        }
    }
    return to_matrix(by_columns);
}

/// How much it is day over an eye: 0 at night, 1 by day, between at dawn and
/// dusk (deep_daylight()).
double daylight(const DeepCamera& camera, const DeepLight& light) {
    return deep_daylight(dot(camera.eye.normalized(), light.sun));
}

/// The colours of the sky over an eye (deep_sky_colors()): blue by day,
/// red towards the sun as it sets, grey under clouds, dark by night, black
/// from high up, its blue thinning out over `sky_scale_m`.
SkyColors sky_over(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, double sky_scale_m,
                   const SkyPalette& palette) {
    const double height = camera.eye.length() - world.terrain().sea_radius();
    const double air = std::exp(-std::max(0.0, height) / sky_scale_m);
    const SkyColors sky = deep_sky_colors(dot(camera.eye.normalized(), light.sun), light.overcast, palette);
    return {sky.zenith * air, sky.horizon * air, sky.glow * air};
}

/// The sine of the horizon's height of the sea's ball seen from the eye:
/// under the level by the angle whose cosine is sea / radius.
double horizon_height(const DeepWorld& world, const DeepCamera& camera) {
    const double sea = world.terrain().sea_radius();
    const double radius = camera.eye.length();
    const double over_sea = radius - sea;
    return over_sea > 0.0 ? -std::sqrt(over_sea * (radius + sea)) / radius : 0.0;
}

/// The library's materials that are foliage, by bit, for deep.frag's `leaves`.
std::array<int, 3> leaf_bits() {
    static_assert(terrain::kDeepMaterialCount <= 96);
    std::array<std::uint32_t, 3> bits{};
    for (std::size_t m = 0; m < terrain::kDeepMaterialCount; ++m) {
        if (terrain::is_foliage(static_cast<terrain::DeepMaterial>(m))) bits[m / 32] |= 1u << (m % 32);
    }
    return std::bit_cast<std::array<int, 3>>(bits);
}

}  // namespace

DeepRenderer::DeepRenderer(const DeepView& view, Theme theme)
    : view_(view),
      theme_(std::move(theme)),
      material_colors_(shader_colors(theme_)),
      residency_({.uploads_per_frame = kUploadsPerFrame, .kept_bytes = kKeptBytes, .slack_bytes = kKeptBytes / 16},
                 [this](const ChunkKey& key, const ChunkMesh& mesh) { return upload(key, mesh); },
                 [this](const ChunkKey& key) {
                     const auto it = meshes_.find(key);
                     arena_.free(it->second.place);
                     meshes_.erase(it);
                 }) {
    // The fragments' programs start with the air's code (deep_air.glsl),
    // and those that light by the sun with its shadows' (deep_shadows.glsl).
    const std::string air = std::string("#version 330\n") + shaders::deep_air_glsl;
    const std::string lit = air + shaders::deep_shadows_glsl;
    load_program(lit);
    load_rays(lit);
    load_cloud_shadows();
    load_background(air);
}

/// The program that draws the chunks and the clouds, and its uniforms.
void DeepRenderer::load_program(const std::string& lit) {
    program_.load(shaders::deep_vert, (lit + shaders::deep_frag).c_str());
    air_uniforms_ = AirUniforms::of(program_);
    const auto at = [this](const char* name) { return program_.location(name); };
    Uniforms& u = uniforms_;
    u.view_proj = at("viewProj");
    u.offset = at("offset");
    cut_uniforms_ = CutUniforms::of(program_);
    u.eye_world = at("eyeWorld");
    u.sea_radius = at("seaRadius");
    u.mode = at("mode");
    u.sky = at("skyColor");
    u.log_far = at("logFar");
    u.underwater = at("underwater");
    u.water_color = at("waterColor");
    u.water_sigma = at("waterSigma");
    u.fresh_sigma = at("freshSigma");
    u.screen = at("screenSize");
    u.opaque_depth = at("opaqueDepth");
    u.eye_grain = at("eyeGrain");
    u.material_colors = at("materialColors");
    u.own_textures = at("ownTextures");
    u.sky_look = at("skyLook");
    u.haze = at("haze");
    u.ground_cell = at("groundCell");
    u.ground_over = at("groundOver");
    u.cell_m = at("cellM");
    u.depth_share = at("depthShare");
    u.textured = at("textured");
    u.fallen = at("fallen");
    u.turned = at("turned");
    u.drawn_share = at("drawnShare");
    u.leaf_cell = at("leafCell");
    u.leaves = at("leaves");
    u.seasonal = at("seasonal");
    u.year_turn = at("yearTurn");
    u.lapse = at("lapse");
    u.snowy = at("snowy");
    u.snow_rule = at("snowRule");
    u.sky_light = at("skyLight");
    u.sun_share = at("sunShare");
    u.grain_light = at("grainLight");
    u.overhang_light = at("overhangLight");
    u.plants_on_walls = at("plantsOnWalls");
    u.eye_foot = at("eyeFoot");
    u.eye_tall = at("eyeTall");
    u.steady_up = at("steadyUp");
    u.foot_scale = at("footScale");
    u.waves_along = at("wavesAlong");
    u.waves_across = at("wavesAcross");
    u.river_phase = at("riverPhase");
    // Always a slot of its own, textures or not: two samplers of different
    // types may not look at the same one.
    program_.set_sampler("materialTextures", deep_render::kMaterialSlot);
    program_.set_sampler("seasonColors", deep_render::kSeasonColorsSlot);
    program_.set_sampler("seasonWaves", deep_render::kSeasonWavesSlot);
    program_.set_sampler("seasonHeights", deep_render::kSeasonHeightsSlot);
    load_season_colors();
    // Asked for at the start, they are there from the first frame.
    if (view_.textures) load_textures(make_material_textures(theme_.textures()));
    lit_uniforms_ = LitUniforms::of(program_);
}

void DeepRenderer::set_view(const DeepView& view) {
    view_ = view;
    if (view_.textures && material_textures_ == 0 && !making_textures_) make_textures();
}

void DeepRenderer::set_theme(Theme theme) {
    const bool same_textures = theme.textures() == theme_.textures();
    theme_ = std::move(theme);
    material_colors_ = shader_colors(theme_);
    load_season_colors();
    shadow_drawn_ = false;  // by the clouds' opacity
    if (same_textures) return;
    if (making_textures_) {
        remake_textures_ = true;  // once those are done
    } else if (view_.textures) {
        make_textures();
    } else {
        material_textures_ = GpuTexture();  // made when they are asked for
    }
}

void DeepRenderer::load_season_colors() {
    season_colors_ = GpuTexture();
    if (!theme_.has_seasons()) return;
    const std::vector<Vector3> colors = season_colors(theme_);
    season_colors_ = GpuTexture(rlLoadTexture(colors.data(), static_cast<int>(kShaderColors), static_cast<int>(kSeasonNames.size()),
                                              PIXELFORMAT_UNCOMPRESSED_R32G32B32, 1));
}

void DeepRenderer::set_seasons(const SeasonMap& map) {
    season_waves_ = GpuTexture(
        rlLoadTexture(map.texels.data(), SeasonMap::kWidth, SeasonMap::kHeight, PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1));
    rlTextureParameters(season_waves_, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(season_waves_, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
    season_heights_ = GpuTexture(
        rlLoadTexture(map.heights.data(), SeasonMap::kWidth, SeasonMap::kHeight, PIXELFORMAT_UNCOMPRESSED_R32, 1));
    rlTextureParameters(season_heights_, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(season_heights_, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
    season_lapse_ = map.lapse_k_per_km / 1000.0;
    year_days_ = map.year_days;
    snow_ = map.snow;
}

void DeepRenderer::make_textures() {
    making_textures_ = std::make_unique<Background<Texels>>(
        [sources = theme_.textures()](ProgressSpan) { return make_material_textures(sources); });
}

void DeepRenderer::load_textures(const Texels& texels) {
    material_textures_ =
        GpuTexture(load_texture_array(kTextureSize, static_cast<int>(texels.size() / kTextureBytes), texels.data()));
}

void DeepRenderer::take_textures() {
    if (!making_textures_ || !making_textures_->done()) return;
    const auto made = std::move(making_textures_);
    if (std::exchange(remake_textures_, false)) {  // of a theme that is no longer
        make_textures();
        return;
    }
    load_textures(made->take());
}

/// The program of the shafts of light through the air (deep_rays.frag).
void DeepRenderer::load_rays(const std::string& lit) {
    rays_program_.load(shaders::deep_sky_vert, (lit + shaders::deep_rays_frag).c_str());
    rays_air_uniforms_ = AirUniforms::of(rays_program_);
    rays_lit_uniforms_ = LitUniforms::of(rays_program_);
    const auto rays_at = [this](const char* name) { return rays_program_.location(name); };
    rays_uniforms_ = {.opaque_depth = rays_at("opaqueDepth"), .cam_right = rays_at("camRight"),
                      .cam_up = rays_at("camUp"), .cam_ahead = rays_at("camAhead"), .tan_half = rays_at("tanHalf"),
                      .aspect = rays_at("aspect"), .log_far = rays_at("logFar"), .risen = rays_at("risen"), .clear_sky = rays_at("clearSky"),
                      .reach = rays_at("reach"), .strength = rays_at("strength"), .sun_color = rays_at("sunColor"),
                      .low_sun_color = rays_at("lowSunColor")};
    rays_up_program_.load(shaders::deep_sky_vert, shaders::deep_rays_up_frag);
    rays_up_rays_ = rays_up_program_.location("rays");
    rays_up_depth_ = rays_up_program_.location("opaqueDepth");
}


/// The program of the background: the sky, the far stars, the sun and the
/// moon.
void DeepRenderer::load_background(const std::string& air) {
    back_program_.load(shaders::deep_sky_vert, (air + shaders::deep_background_frag).c_str());
    back_air_uniforms_ = AirUniforms::of(back_program_);
    const auto back_at = [this](const char* name) { return back_program_.location(name); };
    BackUniforms& w = back_uniforms_;
    w.opaque_depth = back_at("opaqueDepth");
    w.cam_right = back_at("camRight");
    w.cam_up = back_at("camUp");
    w.cam_ahead = back_at("camAhead");
    w.tan_half = back_at("tanHalf");
    w.aspect = back_at("aspect");
    w.pixel = back_at("pixel");
    w.sun_angle = back_at("sunAngle");
    w.star_map = back_at("starMap");
    w.stars = back_at("stars");
    w.star_axes = back_at("starAxes");
    w.moon_dir = back_at("moonDir");
    w.moon_at = back_at("moonAt");
    w.moon_axes = back_at("moonAxes");
    w.moon_albedo = back_at("moonAlbedo");
    w.sun_color = back_at("sunColor");
    w.low_sun_color = back_at("lowSunColor");
}

void DeepRenderer::Facing::add(std::size_t first, int count) noexcept {
    if (count <= 0) return;
    if (size > 0) {
        Range& last = ranges[static_cast<std::size_t>(size - 1)];
        if (last.first + static_cast<std::size_t>(last.count) == first) {
            last.count += count;
            return;
        }
    }
    {
        ranges[static_cast<std::size_t>(size++)] = {first, count};
    }
}

int DeepRenderer::Facing::count() const noexcept {
    int n = 0;
    for (int i = 0; i < size; ++i) n += ranges[static_cast<std::size_t>(i)].count;
    return n;
}

DeepRenderer::Facing DeepRenderer::facing(const GpuMesh& mesh, bool translucent, const Vec3& eye) {
    const std::size_t first = translucent ? static_cast<std::size_t>(mesh.opaque) : 0;
    const int count = translucent ? mesh.translucent : mesh.opaque;
    const ChunkMesh::Caps& caps = translucent ? mesh.translucent_caps : mesh.opaque_caps;
    const auto over = static_cast<int>(caps.over), under = static_cast<int>(caps.under);
    if (count == 0) return {};
    // A face of normal n at a point a faces the eye if (eye − a)·n > 0. A
    // cap over a cell leans from the up at a, â, by an angle of sine s at
    // most, so that (eye − a)·n ≤ (|eye| − |a|)·cos + |eye − a|·s: none
    // faces an eye under them all by more than that. One under a cell leans
    // so from −â, and eye·â ≥ |eye| cos(the angle from the eye to the mesh
    // seen from the planet's centre, at most).
    const double far = (mesh.origin - eye).length() + mesh.reach;
    const double eye_radius = eye.length();
    const double cosine = std::sqrt(std::max(0.0, 1.0 - caps.tilt * caps.tilt));
    const bool none_over = over > 0 && (mesh.lowest - eye_radius) * cosine > far * caps.tilt;
    bool none_under = false;
    if (under > 0 && !none_over) {
        const double origin = mesh.origin.length();
        const double apart = std::atan2(cross(eye, mesh.origin).length(), dot(eye, mesh.origin)) +
                             (origin > mesh.reach ? std::asin(mesh.reach / origin) : std::numbers::pi);
        const double least_up = eye_radius * std::cos(std::min(apart, std::numbers::pi));
        none_under = (least_up - mesh.highest) * cosine > far * caps.tilt;
    }
    // Over, under, the walls (ChunkMesh's order).
    Facing out;
    if (!none_over) out.add(first, over);
    if (!none_under) out.add(first + static_cast<std::size_t>(over), under);
    std::size_t at = first + static_cast<std::size_t>(over + under);
    if (translucent) {
        out.add(at, count - over - under);
        return out;
    }
    const unsigned away = walls_facing_away(mesh.opaque_walls, mesh.origin, mesh.reach, eye);
    for (std::size_t k = 0; k < mesh.opaque_walls.size(); ++k) {
        const std::size_t n = mesh.opaque_walls[k].count;
        if ((away >> k & 1u) == 0) out.add(at, static_cast<int>(n));
        at += n;
    }
    return out;
}

std::size_t DeepRenderer::upload(const ChunkKey& key, const ChunkMesh& mesh) {
    // As send_mesh(), into the arena.
    GpuMesh gpu = unsent_mesh(mesh);
    std::size_t bytes = 0;
    if (!mesh.empty()) {
        gpu.place = arena_.put(mesh);
        gpu.array = arena_.array();
        bytes = gpu.place.vertices * sizeof(ChunkVertex) + gpu.place.indices * sizeof(std::uint32_t);
    }
    gpu.serial = ++uploads_;
    const auto found = meshes_.find(key);
    if (found != meshes_.end()) {
        arena_.free(found->second.place);
        found->second = gpu;
    } else {
        meshes_.emplace(key, gpu);
    }
    return bytes;
}

void DeepRenderer::sync(DeepWorld& world) {
    arena_.end_frame();  // the last frame's commands are all given
    terrain::ChunkStore& store = world.store();
    // What casts shadows from out of the view, after what stands in it.
    std::vector<ChunkKey> beside(world.backdrop());
    beside.insert(beside.end(), world.casters().begin(), world.casters().end());
    residency_.sync(store.take_ready(), world.picked(), beside, world.drawn(),
                    [&](std::span<const ChunkKey> keys) { return store.find_meshes(keys); });
    if (!residency_.lost().empty()) store.make_again(residency_.lost());
}

void DeepRenderer::resize(int width, int height) {
    // The old ones first, not to have both at once.
    scene_ = {};
    water_ = {};
    seen_frame_ = {};
    color_ = {};
    depth_ = {};
    seen_ = {};
    blur_.resize(width, height);
    rays_frame_ = {};
    rays_color_ = {};
    width_ = width;
    height_ = height;
    if (width <= 0 || height <= 0) return;
    color_ = GpuTexture(rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1));
    depth_ = GpuTexture(rlLoadTextureDepth(width, height, false));
    scene_ = GpuFramebuffer(rlLoadFramebuffer());
    rlFramebufferAttach(scene_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(scene_, depth_, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    // The distances, beside the colours: deep.frag writes both.
    seen_ = GpuTexture(rlLoadTexture(nullptr, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R16, 1));
    rlFramebufferAttach(scene_, seen_, RL_ATTACHMENT_COLOR_CHANNEL1, RL_ATTACHMENT_TEXTURE2D, 0);
    rlEnableFramebuffer(scene_);
    rlActiveDrawBuffers(2);
    seen_frame_ = GpuFramebuffer(rlLoadFramebuffer());
    rlFramebufferAttach(seen_frame_, seen_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    water_ = GpuFramebuffer(rlLoadFramebuffer());
    rlFramebufferAttach(water_, color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(scene_) || !rlFramebufferComplete(water_) || !rlFramebufferComplete(seen_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffers are not complete");
    }
    // Each pixel of the shafts' for two by two of the window's.
    rays_color_ = GpuTexture(
        rlLoadTexture(nullptr, (width + 1) / 2, (height + 1) / 2, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1));
    rays_frame_ = GpuFramebuffer(rlLoadFramebuffer());
    rlFramebufferAttach(rays_frame_, rays_color_, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(rays_frame_)) {
        TraceLog(LOG_WARNING, "Sphorex: the deep planet's framebuffer of the shafts of light is not complete");
        rays_frame_ = {};
        rays_color_ = {};
    }
    rlDisableFramebuffer();
}

std::size_t DeepRenderer::draw(const GpuMesh& mesh, const Facing& faces) {
    static_assert(std::tuple_size_v<decltype(Facing::ranges)> <= kMostRanges);
    std::array<std::size_t, kMostRanges> firsts{};
    std::array<int, kMostRanges> counts{};
    const auto n = static_cast<std::size_t>(faces.size);
    std::size_t triangles = 0;
    for (std::size_t i = 0; i < n; ++i) {
        firsts[i] = mesh.place.index + faces.ranges[i].first;
        counts[i] = faces.ranges[i].count;
        triangles += static_cast<std::size_t>(counts[i] / 3);
    }
    // In one call: the driver's work is mostly for each.
    if (n == 1) {
        draw_triangles(firsts[0], counts[0], mesh.base_vertex());
    } else if (n > 1) {
        draw_triangle_ranges(std::span(firsts).first(n), std::span(counts).first(n), mesh.base_vertex());
    }
    triangles_drawn_ += triangles;
    return triangles;
}

bool DeepRenderer::in_view(const Vec3& centre, double radius) const {
    return std::all_of(view_sides_.begin(), view_sides_.end(),
                       [&](const Vec3& side) { return dot(centre, side) >= -radius; });
}

namespace {
/// How far a chunk drawn in part is sunk to be drawn whole under the finer
/// ones, in its cells: its trees and hills are some two over their ground.
constexpr double kSunkCells = 3.0;
}  // namespace

void DeepRenderer::pick_in_view(const DeepWorld& world, const DeepCamera& camera) {
    // Inside the view, a point's sideways part over its part ahead is within
    // the tangent of half the window's angle that way.
    const DeepCamera::Frame f = camera.frame();
    const double high = std::tan(0.5 * camera.fovy);
    const double wide = high * static_cast<double>(width_) / height_;
    view_sides_ = {(f.ahead * wide - f.right).normalized(), (f.ahead * wide + f.right).normalized(),
                   (f.ahead * high - f.up).normalized(), (f.ahead * high + f.up).normalized()};
    // Those picked in the margin around the window, for turning, are on the
    // GPU but not drawn.
    in_view_.clear();
    cuts_ = false;
    std::vector<InView> sunk;  // the last: little of them is seen
    const double sea = world.terrain().sea_radius();
    for (const ChunkKey& key : world.drawn()) {
        const auto found = meshes_.find(key);
        if (found == meshes_.end() || found->second.array == 0) continue;
        const GpuMesh& mesh = found->second;
        if (!in_view(mesh.origin - camera.eye, mesh.reach)) continue;
        const std::span<const ChunkPart> parts = parts_of(world.parts(), key);
        if (parts.empty()) in_view_.push_back({key.level, &mesh, std::nullopt, {}});
        if (!parts.empty()) {
            const double cell_m = std::ldexp(world.ball().shell_thickness(), key.level);
            const Vec3 down = mesh.origin.normalized() * (-kSunkCells * cell_m);
            sunk.push_back({key.level, &mesh, std::nullopt, down});
        }
        for (const ChunkPart& part : parts) {
            const PartBall around = ball_of(world.ball(), part, mesh.origin, mesh.reach);
            if (!in_view(around.centre - camera.eye, around.radius)) continue;
            in_view_.push_back({key.level, &mesh, cut_of(world.ball(), part, camera.eye, sea), {}});
            cuts_ = true;
        }
    }
    in_view_.insert(in_view_.end(), sunk.begin(), sunk.end());
}

void DeepRenderer::draw_pass(const DeepWorld& world, const DeepCamera& camera, Pass pass) {
    const bool water = pass == Pass::Water;
    const Uniforms& u = uniforms_;
    program_.use();
    // In a list, each chunk's offset and cells are its own (MeshArena::Chunk),
    // and the uniforms 0.
    const bool list = arena_.lists();
    if (list) {
        program_.set_in_use(u.offset, Vec3{});
        program_.set_in_use(u.ground_over, 0.0f);
        program_.set_in_use(u.cell_m, 0.0f);
    }
    if (cuts_) cut_by_distances(true);
    int level = -1;  // that of the cells set last
    float cell_m = 0.0f;
    for (const InView& chunk : in_view_) {
        const GpuMesh& mesh = *chunk.mesh;
        const bool is_sunk = chunk.sunk != Vec3{};
        if (pass != Pass::Ground && is_sunk) continue;
        if (pass == Pass::LeafBacks && (!mesh.cutouts || (mesh.origin - camera.eye).length() - mesh.reach > kLeafHolesM)) {
            continue;
        }
        // The water from both sides; of the ground, the faces that may face the eye.
        Facing faces;
        if (water) {
            faces.add(static_cast<std::size_t>(mesh.opaque), mesh.translucent);
        } else if (pass == Pass::LeafBacks) {
            faces.add(0, mesh.opaque);
        } else {
            faces = facing(mesh, false, camera.eye - chunk.sunk);
        }
        if (faces.count() == 0) continue;
        // The nearest first: the levels change seldom from one to the next.
        const bool new_level = !water && chunk.level != level;
        if (new_level) {
            level = chunk.level;
            cell_m = static_cast<float>(std::ldexp(world.ball().shell_thickness(), level));
        }
        if (list) {
            add_to_list(chunk, faces, camera, water ? 0.0f : cell_m);
            continue;
        }
        program_.set_in_use(u.offset, mesh.origin + chunk.sunk - camera.eye);
        if (!water) {
            program_.set_in_use(u.ground_over, static_cast<float>(mesh.ground_over));
            if (new_level) program_.set_in_use(u.cell_m, cell_m);
        }
        if (chunk.cut) cut_uniforms_.set_in_use(program_, *chunk.cut);
        rlEnableVertexArray(mesh.array);
        draw(mesh, faces);
        if (chunk.cut) cut_uniforms_.set_in_use(program_, {});
    }
    if (list) {
        rlEnableVertexArray(arena_.array());
        arena_.draw_list();
    }
    rlDisableVertexArray();
    if (cuts_) cut_by_distances(false);
    program_.set(u.cell_m, 0.0f);  // for what is drawn next
}

void DeepRenderer::add_to_list(const InView& chunk, const Facing& faces, const DeepCamera& camera, float cell_m) {
    const GpuMesh& mesh = *chunk.mesh;
    const Vec3 offset = mesh.origin + chunk.sunk - camera.eye;
    arena_.add_chunk({.offset = {static_cast<float>(offset.x), static_cast<float>(offset.y),
                                 static_cast<float>(offset.z)},
                      .cell_m = cell_m,
                      .ground_over = static_cast<float>(mesh.ground_over),
                      .cut = chunk.cut.value_or(MeshArena::Cut{})});
    for (std::size_t i = 0; i < static_cast<std::size_t>(faces.size); ++i) {
        arena_.add_range(mesh.place, faces.ranges[i].first, faces.ranges[i].count);
        triangles_drawn_ += static_cast<std::size_t>(faces.ranges[i].count / 3);
    }
}

void DeepRenderer::draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater,
                        bool on_surface, std::span<const BlastLooks::Puff> puffs, double day) {
    const int width = GetRenderWidth();
    const int height = GetRenderHeight();
    if (width != width_ || height != height_) resize(width, height);
    if (scene_ == 0) return;
    rlDrawRenderBatchActive();
    triangles_drawn_ = 0;

    sky_.sync();
    const SkyColors colors = sky_over(world, camera, light, view_.sky_scale_m, theme_.sky);
    const Vec3 sky = colors.horizon;  // what the far fades into most
    const double sea = world.terrain().sea_radius();
    air_ = {.sun = light.sun, .up = camera.eye.normalized(), .horizon = horizon_height(world, camera),
            .colors = colors, .eye_height = camera.eye.length() - sea, .sea_radius = sea};
    gpu_shadows_.begin();
    draw_cloud_shadow(camera);
    terrain_shadow_.update({.world = world, .meshes = meshes_, .arena = arena_, .uploads = uploads_}, camera, light.sun);
    gpu_shadows_.end();
    const auto dim = static_cast<float>(0.3 + 0.6 * daylight(camera, light));
    const auto& water = theme_.water();
    const Vector4 under{water[0] * dim, water[1] * dim, water[2] * dim,
                        underwater ? static_cast<float>(air_.eye_height > 1.0 ? view_.fresh_sigma : view_.water_sigma) : 0.0f};
    clear(underwater ? Vec3{under.x, under.y, under.z} : light.haze_sigma > 0.0 ? light.haze_color : sky);
    if ((air_.up - steady_up_).length() > kSteadyRad) steady_up_ = air_.up;
    set_frame(world, camera, light, sky, under);
    pick_in_view(world, camera);
    gpu_ground_.begin();
    draw_ground(world, camera);
    gpu_ground_.end();
    gpu_rest_.begin();
    if (!underwater && light.haze_sigma <= 0.0) draw_background(camera, light);
    draw_water(world, camera);
    if (!underwater && light.haze_sigma <= 0.0) draw_rays(camera, light);
    draw_sky(world, camera);
    puffs_.draw({.frame = water_, .depth = depth_, .width = width_, .height = height_},
                view_projection(camera, static_cast<double>(width_) / height_), camera, puffs, day);
    draw_falling(light);
    if (on_surface) blur_.draw({.color = color_, .frame = water_, .seen = seen_}, view_, camera.zoom(), over_window_);
    present();
    gpu_rest_.end();
}

void DeepRenderer::clear(const Vec3& color) const {
    rlEnableFramebuffer(scene_);
    rlViewport(0, 0, width_, height_);
    const auto byte = [](double v) { return static_cast<unsigned char>(std::clamp(v, 0.0, 1.0) * 255.0 + 0.5); };
    rlClearColor(byte(color.x), byte(color.y), byte(color.z), 255);
    rlEnableDepthMask();
    rlClearScreenBuffers();
    // Where nothing is drawn, the sky: the farthest.
    rlEnableFramebuffer(seen_frame_);
    rlClearColor(255, 255, 255, 255);
    rlClearScreenBuffers();
    rlEnableFramebuffer(scene_);
}

void DeepRenderer::set_frame(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light,
                             const Vec3& sky, const Vector4& under) const {
    const Uniforms& u = uniforms_;
    const auto wrap = [](double v) { return v - kGrainWrapM * std::floor(v / kGrainWrapM); };
    program_.use();
    program_.set(u.view_proj, view_projection(camera, static_cast<double>(width_) / height_));
    program_.set(u.eye_world, camera.eye);
    program_.set(u.eye_grain, Vec3{wrap(camera.eye.x), wrap(camera.eye.y), wrap(camera.eye.z)});
    const double sea = world.terrain().sea_radius();
    program_.set(u.sea_radius, static_cast<float>(sea));
    // Where the textures of the walls are fixed: in doubles, as the eye's place.
    const double from_centre = camera.eye.length();
    const Vec3 foot = camera.eye * (sea / from_centre);
    program_.set(u.eye_foot, Vec3{wrap(foot.x), wrap(foot.y), wrap(foot.z)});
    program_.set(u.eye_tall, wrap(from_centre - sea));
    program_.set(u.steady_up, steady_up_);
    program_.set(u.foot_scale, sea / from_centre);
    const WaveDrift drift = wave_drift(light.waves_s);
    program_.set(u.waves_along, Vec3{drift.along[0], drift.along[1], drift.along[2]});
    program_.set(u.waves_across, Vec3{drift.across[0], drift.across[1], drift.across[2]});
    program_.set(u.river_phase, Vec3{drift.phase[0], drift.phase[1], drift.phase[2]});
    set_air(program_, air_uniforms_);
    set_shadows(program_, lit_uniforms_, camera, light);
    program_.set(u.haze, Vector4{static_cast<float>(light.haze_color.x), static_cast<float>(light.haze_color.y),
                                 static_cast<float>(light.haze_color.z), static_cast<float>(light.haze_sigma)});
    program_.set(u.sky, sky);
    program_.set(u.log_far, static_cast<float>(std::log2(1.0 + kFar)));
    program_.set(u.underwater, under);
    program_.set(u.water_color, to_vector(theme_.water()));
    program_.set(u.material_colors, std::span<const Vector3>(material_colors_));
    program_.set(u.own_textures, static_cast<int>(terrain::kDeepMaterialCount));
    SetShaderValueV(program_.shader, u.sky_look, theme_.clouds.data(), SHADER_UNIFORM_VEC4,
                    static_cast<int>(kSkyLooks));
    const ThemeLight& lit = theme_.light;
    program_.set(u.sky_light, Vector2{static_cast<float>(lit.night), static_cast<float>(lit.day - lit.night)});
    program_.set(u.sun_share, lit.sun);
    program_.set(u.seasonal, season_colors_ != 0 && season_waves_ != 0 ? 1 : 0);
    const auto [cosine, sine] = year_turn(light.t_days, year_days_);
    program_.set(u.year_turn, Vector2{static_cast<float>(cosine), static_cast<float>(sine)});
    program_.set(u.lapse, season_lapse_);
    program_.set(u.snowy, view_.snow && season_waves_ != 0 ? 1 : 0);
    program_.set(u.snow_rule, Vec3{snow_.snow_temperature_c, snow_.melt_mm_per_degree_day, year_days_});
    program_.set(u.grain_light, Vector2{static_cast<float>(1.0 - 0.5 * lit.grain), static_cast<float>(lit.grain)});
    program_.set(u.overhang_light, lit.overhang);
    program_.set(u.plants_on_walls, lit.plants_on_walls);
    program_.set(u.water_sigma, static_cast<float>(view_.water_sigma));
    program_.set(u.fresh_sigma, static_cast<float>(view_.fresh_sigma));
    program_.set(u.screen, Vector2{static_cast<float>(width_), static_cast<float>(height_)});
}

void DeepRenderer::draw_ground(const DeepWorld& world, const DeepCamera& camera) {
    program_.set(uniforms_.mode, 0);
    take_textures();
    const bool textured = view_.textures && material_textures_ != 0;
    program_.set(uniforms_.textured, textured ? 1 : 0);
    bind_texture_array(deep_render::kMaterialSlot, textured ? material_textures_ : 0u);
    bind_texture(deep_render::kSeasonColorsSlot, season_colors_, false);
    bind_texture(deep_render::kSeasonWavesSlot, season_waves_, false);
    bind_texture(deep_render::kSeasonHeightsSlot, season_heights_, false);
    rlEnableDepthTest();
    rlEnableBackfaceCulling();
    rlDisableColorBlend();
    const bool holes = textured && view_.leaf_holes;
    program_.set(uniforms_.leaf_cell, holes ? kLeafCellM : 0.0);
    program_.set(uniforms_.leaves, leaf_bits());
    draw_pass(world, camera, Pass::Ground);
    draw_falling_cells(world, camera, false);
    if (holes) {
        rlSetCullFace(RL_CULL_FACE_FRONT);
        draw_pass(world, camera, Pass::LeafBacks);
        draw_falling_cells(world, camera, true);
        rlSetCullFace(RL_CULL_FACE_BACK);
    }
    bind_texture_array(deep_render::kMaterialSlot, 0);
    bind_texture(deep_render::kSeasonColorsSlot, 0, false);
    bind_texture(deep_render::kSeasonWavesSlot, 0, false);
    bind_texture(deep_render::kSeasonHeightsSlot, 0, false);
}

void DeepRenderer::draw_falling_cells(const DeepWorld& world, const DeepCamera& camera, bool leaf_backs) {
    const std::vector<FallingCells::Look> looks = world.falling().looks();
    if (!leaf_backs) {
        std::erase_if(falling_meshes_, [&](const auto& sent) {
            return std::ranges::none_of(looks, [&](const FallingCells::Look& look) {
                return std::ranges::any_of(std::array{&look.meshes, &look.from_meshes, &look.next_meshes},
                                           [&](const auto* its) {
                                               return std::ranges::find(*its, sent.first) != its->end();
                                           });
            });
        });
    }
    if (looks.empty()) return;
    const Uniforms& u = uniforms_;
    program_.use();
    program_.set_in_use(u.ground_over, 0.0f);
    program_.set_in_use(u.cell_m, static_cast<float>(world.ball().shell_thickness()));
    // A share of its pixels, from one to another of an even pattern
    // (deep.frag), some metres down and turned from there. `carried`: its
    // textures and its grain go with it, or are those of the cells it is in.
    const auto draw_at = [&](const GpuMesh& mesh, double down, const std::optional<terrain::Turn>& turn,
                             const Vec3& flown, double from, double to, bool carried) {
        if (from >= to) return;
        const Vec3 moved = mesh.origin.normalized() * -down;
        const Vec3 origin = (turn ? turn->turned(mesh.origin + moved, turn->angle) : mesh.origin + moved) + flown;
        if (!in_view(origin - camera.eye, mesh.reach)) return;
        Facing faces;
        if (leaf_backs) {
            faces.add(0, mesh.opaque);
        } else {
            // The eye as if the mesh had not moved.
            const Vec3 eye = camera.eye - flown;
            faces = facing(mesh, false, (turn ? turn->turned(eye, -turn->angle) : eye) - moved);
        }
        if (faces.count() == 0) return;
        program_.set_in_use(u.offset, origin - camera.eye);
        program_.set_in_use(u.fallen, carried ? mesh.origin - origin : Vec3{});
        Vector4 turned{0.0f, 0.0f, 0.0f, 0.0f};
        if (turn) {
            const Vec3 axis = turn->axis * std::sin(0.5 * turn->angle);
            turned = {static_cast<float>(axis.x), static_cast<float>(axis.y), static_cast<float>(axis.z),
                      static_cast<float>(std::cos(0.5 * turn->angle))};
        }
        program_.set(u.turned, turned);
        program_.set(u.drawn_share, Vector2{static_cast<float>(from), static_cast<float>(to)});
        rlEnableVertexArray(mesh.array);
        draw(mesh, faces);
    };
    const auto draw_all = [&](const std::vector<std::shared_ptr<const ChunkMesh>>& meshes, double down,
                              const std::optional<terrain::Turn>& turn, const Vec3& flown, double from, double to,
                              bool carried) {
        if (from >= to) return;
        for (const std::shared_ptr<const ChunkMesh>& mesh : meshes) {
            if (mesh->empty() || (leaf_backs && !mesh->cutouts)) continue;
            auto found = falling_meshes_.find(mesh);
            if (found == falling_meshes_.end()) {
                found = falling_meshes_.emplace(mesh, send_mesh(*mesh)).first;
                program_.use();
            }
            draw_at(found->second.mesh, down, turn, flown, from, to, carried);
        }
    };
    for (const FallingCells::Look& look : looks) {
        if (view_.fall_fades) {
            draw_all(look.next_meshes, look.next, {}, {}, 0.0, look.share, false);
            draw_all(look.from_meshes, look.from, {}, {}, look.share, 1.0, false);
        } else {
            draw_all(look.meshes, look.down, look.turn, look.flown.value_or(Vec3{}), 0.0, look.whole, true);
        }
    }
    rlDisableVertexArray();
    program_.set_in_use(u.fallen, Vec3{});
    program_.set(u.turned, Vector4{0.0f, 0.0f, 0.0f, 0.0f});
    program_.set(u.drawn_share, Vector2{0.0f, 0.0f});
    program_.set_in_use(u.offset, Vec3{});
    program_.set_in_use(u.cell_m, 0.0f);
}

void DeepRenderer::draw_water(const DeepWorld& world, const DeepCamera& camera) {
    // Its own framebuffer, with the same colours, reads the depths of the
    // scene's.
    rlEnableFramebuffer(water_);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    program_.set(uniforms_.opaque_depth, 1);
    program_.set(uniforms_.mode, 1);
    // Whether they are shown, as draw_ground() set it.
    bind_texture_array(deep_render::kMaterialSlot, view_.textures ? material_textures_ : 0u);
    draw_pass(world, camera, Pass::Water);
    bind_texture_array(deep_render::kMaterialSlot, 0);
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
}

void DeepRenderer::draw_sky(const DeepWorld& world, const DeepCamera& camera) {
    sky_triangles_ = 0;
    if (sky_.drawn().empty()) return;
    // Over the scene's depths without writing them, the farthest chunks
    // first so that the nearer blend over them; only the faces towards the
    // eye, so that each cloud is its skin.
    rlEnableFramebuffer(scene_);
    rlEnableDepthTest();
    rlDisableDepthMask();
    rlEnableBackfaceCulling();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    program_.use();
    program_.set(uniforms_.mode, 2);
    // Tested against the ground as near as a cell of it: far off its cells
    // are kilometres thick, their tops over the far clouds' layer.
    program_.set(uniforms_.ground_cell, static_cast<float>(world.cell_per_metre(camera, height_)));
    // Those in the view only (pick_in_view()'s planes), widened by each
    // one's reach.
    // While a sky fades in, those of the last that it has not too.
    using Fade = SkyMeshes::Fade;
    struct Drawn {
        double distance = 0.0;
        const GpuMesh* gpu = nullptr;
        Fade fade = Fade::None;
    };
    std::vector<Drawn> order;
    order.reserve(sky_.drawn().size() + sky_.going().size());
    sky_.for_each([&](const GpuMesh& gpu, Fade fade) {
        const Vec3 to = gpu.origin - camera.eye;
        if (in_view(to, gpu.reach)) order.push_back({to.length(), &gpu, fade});
    });
    std::sort(order.begin(), order.end(), [](const Drawn& a, const Drawn& b) { return a.distance > b.distance; });
    const auto fade = static_cast<float>(sky_.fade());
    Fade set = Fade::None;
    program_.set_in_use(uniforms_.depth_share, 1.0f);
    for (const auto& [distance, gpu, its_fade] : order) {
        const Facing faces = facing(*gpu, true, camera.eye);
        if (faces.count() == 0) continue;
        if (its_fade != set) {
            program_.set_in_use(uniforms_.depth_share, its_fade == Fade::In    ? fade
                                                       : its_fade == Fade::Out ? 1.0f - fade
                                                                               : 1.0f);
            set = its_fade;
        }
        program_.set_in_use(uniforms_.offset, gpu->origin - camera.eye);
        rlEnableVertexArray(gpu->array);
        sky_triangles_ += draw(*gpu, faces);
    }
    rlDisableVertexArray();
    rlEnableDepthMask();
}


void DeepRenderer::draw_rays(const DeepCamera& camera, const DeepLight& light) {
    const double rise = dot(air_.sun, air_.up);
    const double risen = std::clamp((rise + 0.01) / 0.03, 0.0, 1.0);
    const double sun = risen * risen * (3.0 - 2.0 * risen);
    if (rays_frame_ == 0 || sun <= 0.0) return;
    const RaysUniforms& r = rays_uniforms_;
    const DeepCamera::Frame f = camera.frame();
    rays_program_.use();
    set_air(rays_program_, rays_air_uniforms_);
    set_shadows(rays_program_, rays_lit_uniforms_, camera, light);
    rays_program_.set(r.cam_right, f.right);
    rays_program_.set(r.cam_up, f.up);
    rays_program_.set(r.cam_ahead, f.ahead);
    rays_program_.set(r.tan_half, std::tan(0.5 * camera.fovy));
    rays_program_.set(r.aspect, static_cast<double>(width_) / height_);
    rays_program_.set(r.log_far, std::log2(1.0 + kFar));
    rays_program_.set(r.risen, sun);
    rays_program_.set(r.clear_sky, 1.0 - std::clamp(light.overcast, 0.0, 1.0));
    rays_program_.set(r.reach, kRaysReachM);
    rays_program_.set(r.strength, kRaysStrength);
    rays_program_.set(r.sun_color, theme_.sun.shafts);
    rays_program_.set(r.low_sun_color, theme_.sun.low);
    rays_program_.set(r.opaque_depth, 1);

    // At half the window's size, each pixel written whole...
    rlEnableFramebuffer(rays_frame_);
    rlViewport(0, 0, (width_ + 1) / 2, (height_ + 1) / 2);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    rays_program_.use();
    over_window_.draw();

    // ...then over what is drawn, in the framebuffer without the depths
    // they read: their light added, what is there dimmed by their alpha.
    // (raylib leaves no program nor vertices in use as it changes how
    // colours blend: they are taken after.)
    rlEnableFramebuffer(water_);
    rlViewport(0, 0, width_, height_);
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY);
    rlActiveTextureSlot(3);
    rlEnableTexture(rays_color_);
    rays_up_program_.use();
    rays_up_program_.set(rays_up_rays_, 3);
    rays_up_program_.set(rays_up_depth_, 1);
    over_window_.draw();
    rlActiveTextureSlot(3);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    program_.use();
}

DeepRenderer::AirUniforms DeepRenderer::AirUniforms::of(const Program& program) {
    const auto at = [&](const char* name) { return program.location(name); };
    return {.sun_dir = at("sunDir"), .eye_up = at("eyeUp"), .horizon = at("horizon"),
            .zenith = at("zenithColor"), .horizon_color = at("horizonColor"), .glow = at("glowColor"),
            .eye_height = at("eyeHeight"), .sigma = at("airSigma"), .scale = at("airScale"), .radius = at("airRadius"),
            .tint = at("airTint")};
}

void DeepRenderer::set_air(const Program& program, const AirUniforms& at) const {
    program.set(at.sun_dir, air_.sun);
    program.set(at.eye_up, air_.up);
    program.set(at.horizon, air_.horizon);
    program.set(at.zenith, air_.colors.zenith);
    program.set(at.horizon_color, air_.colors.horizon);
    program.set(at.glow, air_.colors.glow);
    program.set(at.eye_height, air_.eye_height);
    program.set(at.sigma, 1.0 / view_.air_m);  // the air's extinction at the sea's level, mean of the colours
    program.set(at.scale, view_.air_scale_m);
    program.set(at.radius, air_.sea_radius);
    program.set(at.tint, theme_.air_tint);
}

bool DeepRenderer::load_stars(const char* path) {
    if (!FileExists(path)) return false;
    Texture2D stars = LoadTexture(path);
    if (stars.id == 0) return false;
    GenTextureMipmaps(&stars);
    SetTextureFilter(stars, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(stars, TEXTURE_WRAP_REPEAT);
    stars_ = GpuTexture(stars.id);
    return true;
}

void DeepRenderer::draw_background(const DeepCamera& camera, const DeepLight& light) {
    const BackUniforms& w = back_uniforms_;
    const DeepCamera::Frame f = camera.frame();
    const double tan_half = std::tan(0.5 * camera.fovy);
    back_program_.use();
    back_program_.set(w.cam_right, f.right);
    back_program_.set(w.cam_up, f.up);
    back_program_.set(w.cam_ahead, f.ahead);
    back_program_.set(w.tan_half, tan_half);
    back_program_.set(w.aspect, static_cast<double>(width_) / height_);
    back_program_.set(w.pixel, 2.0 * tan_half / height_);
    set_air(back_program_, back_air_uniforms_);
    back_program_.set(w.sun_angle, light.sun_angle);
    back_program_.set(w.sun_color, theme_.sun.color);
    back_program_.set(w.low_sun_color, theme_.sun.low);
    back_program_.set(w.stars, stars_ != 0 ? kStarBrightness : 0.0);
    back_program_.set(w.star_axes, std::span<const Vec3>(light.star_axes));
    // The moon: where it is from the eye, as a direction and the sine of its
    // angular radius, and from the planet's centre in planet radii, for the
    // planet's shadow on it (floats hold both well, unlike metres).
    const DeepLight::Moon& moon = light.moon;
    const Vec3 to_moon = moon.centre - camera.eye;
    const double moon_far = to_moon.length();
    if (moon.present && moon_far > moon.radius_m) {
        const Vec3 d = to_moon / moon_far;
        const Vec3 at = moon.centre / moon.planet_radius_m;
        back_program_.set(w.moon_dir, Vector4{static_cast<float>(d.x), static_cast<float>(d.y),
                                              static_cast<float>(d.z), static_cast<float>(moon.radius_m / moon_far)});
        back_program_.set(w.moon_at, Vector4{static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z),
                                             static_cast<float>(moon.radius_m / moon.planet_radius_m)});
        back_program_.set(w.moon_axes, std::span<const Vec3>(moon.axes));
        back_program_.set(w.moon_albedo, moon.albedo);
    } else {
        back_program_.set(w.moon_dir, Vector4{0.0f, 0.0f, 1.0f, 0.0f});
    }
    back_program_.set(w.opaque_depth, 1);
    back_program_.set(w.star_map, 2);

    // In the framebuffer without the depths it reads, in place of the
    // colour it was cleared to.
    rlEnableFramebuffer(water_);
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    rlDisableColorBlend();
    rlActiveTextureSlot(1);
    rlEnableTexture(depth_);
    rlActiveTextureSlot(2);
    rlEnableTexture(stars_);
    back_program_.use();
    over_window_.draw();
    rlActiveTextureSlot(2);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlEnableColorBlend();
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
    program_.use();
}

void DeepRenderer::draw_falling(const DeepLight& light) {
    if (light.falling.empty()) return;
    const std::size_t count = 2 * light.falling.size();
    const Vec3 up{0.0, 0.0, 1.0};  // not read: what falls is lit by the sky alone
    std::vector<ChunkVertex> vertices;
    vertices.reserve(count);
    const std::uint32_t packed = ChunkVertex::pack(up, light.falling_contents);
    const auto vertex = [&](const Vec3& p) {
        vertices.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}, packed});
    };
    for (const FallingStreak& streak : light.falling) {
        vertex(streak.head);
        vertex(streak.tail);
    }
    constexpr int stride = sizeof(ChunkVertex);
    if (count > falling_capacity_) {
        falling_capacity_ = count;
        falling_array_ = GpuVertexArray(rlLoadVertexArray());
        rlEnableVertexArray(falling_array_);
        falling_buffer_ = GpuBuffer(rlLoadVertexBuffer(nullptr, static_cast<int>(count) * stride, true));
        set_vertex_attributes();
    } else {
        rlEnableVertexArray(falling_array_);
    }
    rlUpdateVertexBuffer(falling_buffer_, vertices.data(), static_cast<int>(count) * stride, 0);
    // Over the scene's depths, without writing them.
    rlEnableFramebuffer(scene_);
    rlEnableDepthTest();
    rlDisableDepthMask();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);
    program_.set(uniforms_.mode, 3);
    program_.set(uniforms_.offset, Vec3{});
    draw_line_array(0, static_cast<int>(count));
    rlDisableVertexArray();
    rlEnableDepthMask();
}

void DeepRenderer::present() const {
    bind_texture(deep_render::kShadowSlot, 0, false);
    bind_texture(deep_render::kTerrainSlot, 0, false);
    rlDisableShader();
    rlDisableFramebuffer();
    rlEnableDepthMask();
    rlDisableDepthTest();
    rlEnableBackfaceCulling();
    rlViewport(0, 0, width_, height_);
    const Texture2D picture{color_, width_, height_, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    const auto w = static_cast<float>(GetScreenWidth());
    const auto h = static_cast<float>(GetScreenHeight());
    DrawTexturePro(picture, {0.0f, 0.0f, static_cast<float>(width_), -static_cast<float>(height_)},
                   {0.0f, 0.0f, w, h}, {0.0f, 0.0f}, 0.0f, WHITE);
}

}  // namespace sphorex::viewer
