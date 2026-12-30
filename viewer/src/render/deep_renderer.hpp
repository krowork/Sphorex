// Sphorex Viewer — draws the chunks of a DeepWorld: their meshes on the GPU,
// each from where it is less where the eye is, the ground and then the
// water, blended over it by the way through it, and the clouds' blocks
// blended over all.
#pragma once

#include "render/chunk_cut.hpp"
#include "render/deep_blur.hpp"
#include "render/deep_puffs.hpp"
#include "render/deep_sky_meshes.hpp"
#include "render/deep_terrain_shadow.hpp"
#include "render/gpu_mesh.hpp"
#include "render/gpu_object.hpp"
#include "render/mesh_arena.hpp"
#include "render/shader_program.hpp"
#include "render/window_triangle.hpp"
#include "scene/atmosphere.hpp"
#include "scene/background.hpp"
#include "scene/deep_clouds.hpp"
#include "scene/deep_params.hpp"
#include "scene/deep_weather.hpp"
#include "scene/deep_world.hpp"
#include "scene/extension.hpp"
#include "scene/flat_key_map.hpp"
#include "scene/material_textures.hpp"
#include "scene/seasons.hpp"
#include "scene/theme.hpp"
#include "scene/mesh_residency.hpp"
#include "ui/material_colors.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::viewer {

/// The sky and the sun.
struct DeepLight {
    Vec3 sun{1.0, 0.0, 0.0};  ///< unit, towards it
    double t_days = 0.0;  ///< the time, for the seasons
    double waves_s = 0.0;  ///< how long the water's waves have drifted (wave_drift())
    /// Angular radius of its disc (rad), as seen from the planet.
    double sun_angle = 0.00465;
    /// The planet's axes among the far stars (StarSystem::body_axes()).
    std::array<Vec3, 3> star_axes{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
    /// Share of the sun's light that the clouds let through to the ground.
    double sunlight = 1.0;
    /// How grey the clouds make the sky (0 … 1).
    double overcast = 0.0;
    /// The cloud the eye is in, if any: how much light it takes per metre
    /// (0: none) and its colour, lit.
    double haze_sigma = 0.0;
    Vec3 haze_color{0.8, 0.8, 0.8};
    /// The moon (star::Moon), if the planet has one, in the world's frame:
    /// planet-centred, in metres.
    struct Moon {
        bool present = false;
        Vec3 centre;
        double radius_m = 0.0;
        /// Its own axes (star::Moon::axes()), which its markings turn with.
        std::array<Vec3, 3> axes{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
        double albedo = 0.12;
        double planet_radius_m = 1.0;  ///< whose shadow it may be in
    } moon;
    /// What falls around the eye (falling_streaks()), if anything.
    std::vector<FallingStreak> falling;
    std::uint8_t falling_contents = 0;
};

class DeepRenderer {
public:
    /// Draws the water and the air as `view` says (deep.view.*), and the
    /// rest as `theme` does.
    explicit DeepRenderer(const DeepView& view = {}, Theme theme = default_theme());
    /// The seasons of the planet, for the colours a theme gives them and the
    /// snow: without it each has one colour all the year, and no snow falls on it.
    void set_seasons(const SeasonMap& map);
    /// Does the theme, or the snow, need set_seasons() yet?
    [[nodiscard]] bool wants_seasons() const { return (season_colors_ != 0 || view_.snow) && season_waves_ == 0; }
    /// Those set are of another planet.
    void forget_seasons() {
        season_waves_ = GpuTexture();
        season_heights_ = GpuTexture();
    }
    /// Drops the meshes of the ground's chunks: those of another world.
    void forget_chunks() {
        residency_.clear();
        terrain_shadow_.forget();
    }
    /// How the water and the air are drawn from the next frame on.
    /// The textures, asked for the first time, are made on a thread of their
    /// own and show once they are done.
    void set_view(const DeepView& view);
    /// What it all looks like from the next frame on; its textures, if they
    /// are others, once they are made, as set_view()'s.
    void set_theme(Theme theme);
    DeepRenderer(const DeepRenderer&) = delete;
    DeepRenderer& operator=(const DeepRenderer&) = delete;

    /// Sends to the GPU the meshes of the chunks picked that it lacks, the
    /// nearest first, and those made again since (after edits), up to some
    /// each frame; drops those that are neither picked nor drawn.
    void sync(DeepWorld& world);
    /// Has it the chunk's mesh, to draw it?
    [[nodiscard]] bool holds(const ChunkKey& key) const { return residency_.holds(key); }
    /// Loads the map of the far stars (an equirectangular picture); without
    /// it none are drawn. False if it cannot be read.
    bool load_stars(const char* path);
    /// Draws the frame into the window (between BeginDrawing() and the rest);
    /// on the surface (not in orbit), with what is far blurred. With the puffs of
    /// the explosions, the farthest first, lit by the day (0 … 1).
    void draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater,
              bool on_surface, std::span<const BlastLooks::Puff> puffs = {}, double day = 1.0);

    /// The faces of the clouds to draw from when all are sent and the last
    /// sky has faded in (SkyMeshes::set()).
    void set_sky(std::vector<std::shared_ptr<const ChunkMesh>> meshes) { sky_.set(std::move(meshes)); }
    /// Meshes of the sky to send yet.
    [[nodiscard]] std::size_t sky_waiting() const noexcept { return sky_.waiting(); }
    /// Is a sky fading in, or one waiting to?
    [[nodiscard]] bool sky_changing() const noexcept { return sky_.changing(); }
    /// Has the maps of the terrain's shadows drawn in one frame each: for
    /// pictures, which wait for them, and need no even frames.
    void draw_shadows_at_once(bool at_once) { terrain_shadow_.draw_at_once(at_once); }
    /// Was some of the map of the terrain's shadows to be drawn again in the last frame?
    [[nodiscard]] bool shadows_changing() const noexcept { return terrain_shadow_.changing(); }
    /// Triangles of the clouds drawn in the last frame.
    [[nodiscard]] std::size_t sky_triangles() const noexcept { return sky_triangles_; }

    [[nodiscard]] std::size_t meshes() const noexcept { return residency_.meshes(); }
    [[nodiscard]] std::size_t bytes() const noexcept { return residency_.bytes(); }
    [[nodiscard]] std::size_t triangles_drawn() const noexcept { return triangles_drawn_; }
    /// How long the GPU took for the frames drawn so far: for the maps of the
    /// shadows, for the ground and for the rest (the water, the sky, the blur…).
    [[nodiscard]] const GpuTimer& gpu_shadows() const noexcept { return gpu_shadows_; }
    [[nodiscard]] const GpuTimer& gpu_ground() const noexcept { return gpu_ground_; }
    [[nodiscard]] const GpuTimer& gpu_rest() const noexcept { return gpu_rest_; }
    /// Chunks picked whose meshes are made but not on the GPU yet.
    [[nodiscard]] std::size_t waiting() const noexcept { return residency_.waiting(); }

private:
    /// A chunk drawn: its cells' level, its mesh and, of one drawn in part,
    /// where it is cut. Its edges there do not meet the finer chunks' ground:
    /// it is drawn whole too, sunk under them (kSunkCells), so that the sky
    /// is not seen through the cracks.
    struct InView {
        int level = 0;
        const GpuMesh* mesh = nullptr;
        std::optional<MeshArena::Cut> cut;
        Vec3 sunk;  ///< how far it is moved down (m)
    };

    // The constructor's steps, in its order. `air` is the head of the
    // fragments' programs (deep_air.glsl), `lit` that of those lit by the
    // sun with its shadows (and deep_shadows.glsl).
    void load_program(const std::string& lit);
    void load_rays(const std::string& lit);
    void load_cloud_shadows();
    void load_background(const std::string& air);

    /// Sends a mesh to the GPU, in the place of the one it has (if any);
    /// returns its bytes there.
    std::size_t upload(const ChunkKey& key, const ChunkMesh& mesh);
    /// Ranges of indices of a mesh, in its buffer: the first and how many.
    struct Facing {
        struct Range {
            std::size_t first = 0;
            int count = 0;
        };
        /// The caps over the cells, those under them and the groups of walls,
        /// at most, those that follow each other joined.
        std::array<Range, 2 + ChunkMesh::kWallGroups> ranges{};
        int size = 0;
        /// Adds indices [first, first + count).
        void add(std::size_t first, int count) noexcept;
        [[nodiscard]] int count() const noexcept;
    };
    /// Of the opaque faces of a mesh, or of the translucent ones, those that
    /// may face an eye: none of the caps over the cells if it is under them
    /// all, none of those under them if over them all; of the opaque walls,
    /// none of a group that faces away from it from all of the mesh.
    [[nodiscard]] static Facing facing(const GpuMesh& mesh, bool translucent, const Vec3& eye);
    /// Draws them from the vertex array bound, and counts them as drawn;
    /// returns how many triangles.
    /// Draws the faces of a mesh whose vertex array is bound.
    std::size_t draw(const GpuMesh& mesh, const Facing& faces);
    /// Adds them to arena_'s list, with the chunk's offset from the eye, its
    /// cells' thickness and where it is cut, and counts them as drawn.
    void add_to_list(const InView& chunk, const Facing& faces, const DeepCamera& camera, float cell_m);
    void resize(int width, int height);

    // The parts of draw(), in their order.
    /// Clears the scene's framebuffer to this colour, and its depths.
    void clear(const Vec3& color) const;
    /// The uniforms of the frame: the eye, the sun, the sky's colour and the
    /// water's seen from under it (with how thick it is: 0 out of it).
    void set_frame(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, const Vec3& sky,
                   const Vector4& under) const;
    /// The opaque faces, into the scene's colours and depths.
    void draw_ground(const DeepWorld& world, const DeepCamera& camera);
    /// What falls (DeepWorld::falling()), with the ground, as
    /// DeepView::fall_fades says.
    void draw_falling_cells(const DeepWorld& world, const DeepCamera& camera, bool leaf_backs);
    /// The water's faces, blended over the ground, reading its depths.
    void draw_water(const DeepWorld& world, const DeepCamera& camera);
    /// The faces of the clouds, blended over all, the farthest chunks
    /// first (deep.frag's mode 2).
    void draw_sky(const DeepWorld& world, const DeepCamera& camera);
    /// The shadows of the clouds as the sun sees them, into their map
    /// (shaders/deep_cloud_shadow.frag), with where it lies for deep.frag:
    /// their faces drawn along the sun's rays onto the ground, what each lets through
    /// multiplied, and the lowest and highest of them. Drawn again when the
    /// sky, the sun or the eye have changed enough since the last; none (the
    /// eye's share of the sun all over) without clouds or with the sun low.
    void draw_cloud_shadow(const DeepCamera& camera);
    /// The shafts of the sun's light through the air: what the air in the
    /// shadows of the terrain and the clouds does not scatter of it, taken
    /// from what is drawn (shaders/deep_rays.frag), at half the window's
    /// size and then laid over it (shaders/deep_rays_up.frag); none at
    /// night or under a grey sky.
    void draw_rays(const DeepCamera& camera, const DeepLight& light);
    /// Where no ground was drawn: the sky, the far stars over the horizon
    /// and the sun (shaders/deep_background.frag).
    void draw_background(const DeepCamera& camera, const DeepLight& light);
    /// The rain or snow falling around the eye, as lines.
    void draw_falling(const DeepLight& light);
    /// Leaves the GPU as raylib does, and the picture in the window.
    void present() const;
    /// The chunks drawn whose meshes are in the window (in_view_), from
    /// the eye and the side planes of its view.
    void pick_in_view(const DeepWorld& world, const DeepCamera& camera);
    /// Draws the ground's (opaque) or the water's faces of the chunks in view.
    /// LeafBacks: what is seen of the leaves through their holes, from within.
    enum class Pass : std::uint8_t { Ground, LeafBacks, Water };
    void draw_pass(const DeepWorld& world, const DeepCamera& camera, Pass pass);
    /// Is a ball (its centre from the eye, its radius) at least partly within
    /// the side planes of the view?
    [[nodiscard]] bool in_view(const Vec3& centre, double radius) const;

    /// The air of the frame, which all the programs see things through
    /// (shaders/deep_air.glsl): the sun, the eye's up and its horizon (a
    /// sine), the sky's colours, the eye's height and the sea's radius (m).
    struct Air {
        Vec3 sun{1.0, 0.0, 0.0};
        Vec3 up{0.0, 0.0, 1.0};
        double horizon = 0.0;
        SkyColors colors{};
        double eye_height = 0.0;
        double sea_radius = 1.0;
    } air_;
    /// Where a program's uniforms of the air are.
    struct AirUniforms {
        int sun_dir = -1, eye_up = -1, horizon = -1, zenith = -1, horizon_color = -1, glow = -1;
        int eye_height = -1, sigma = -1, scale = -1, radius = -1, tint = -1;
        [[nodiscard]] static AirUniforms of(const Program& program);
    };
    void set_air(const Program& program, const AirUniforms& at) const;

    /// Where a program's uniforms of the shadows are (deep_shadows.glsl).
    struct LitUniforms {
        int sunlight = -1, cloud_shadow = -1, center = -1, u = -1, v = -1, ceiling = -1, on = -1;
        TerrainShadow::Uniforms terrain;
        [[nodiscard]] static LitUniforms of(const Program& program);
    };
    /// Sets the maps of the shadows as drawn, from the eye now, at their
    /// texture slots (4 and 5).
    void set_shadows(const Program& program, const LitUniforms& at, const DeepCamera& camera,
                     const DeepLight& light) const;

    DeepView view_;  ///< how the water and the air are drawn
    Program program_;
    AirUniforms air_uniforms_;
    LitUniforms lit_uniforms_;
    // The shafts of light: their program (of the sky's vertices) and its uniforms.
    Program rays_program_;
    AirUniforms rays_air_uniforms_;
    LitUniforms rays_lit_uniforms_;
    struct RaysUniforms {
        int opaque_depth = -1, cam_right = -1, cam_up = -1, cam_ahead = -1, tan_half = -1, aspect = -1;
        int log_far = -1, risen = -1, clear_sky = -1, reach = -1, strength = -1;
        int sun_color = -1, low_sun_color = -1;
    } rays_uniforms_;
    // The shafts at half the window's size: their colours (premultiplied,
    // in half floats) and framebuffer, and the program that lays them over
    // the window, with where its two textures are.
    Program rays_up_program_;
    int rays_up_rays_ = -1, rays_up_depth_ = -1;
    GpuTexture rays_color_;
    GpuFramebuffer rays_frame_;
    /// Where the shader's uniforms are (shaders/deep.*).
    struct Uniforms {
        int view_proj = -1, offset = -1, eye_world = -1, sea_radius = -1, mode = -1, sky = -1;
        int log_far = -1, underwater = -1, water_color = -1, water_sigma = -1, fresh_sigma = -1, screen = -1;
        int opaque_depth = -1, eye_grain = -1, material_colors = -1, own_textures = -1, sky_look = -1, haze = -1, ground_cell = -1;
        int fallen = -1, turned = -1, drawn_share = -1;
        int ground_over = -1, cell_m = -1, depth_share = -1, textured = -1, leaf_cell = -1, leaves = -1;
        int eye_foot = -1, eye_tall = -1, foot_scale = -1, steady_up = -1;
        int waves_along = -1, waves_across = -1, river_phase = -1;
        int sky_light = -1, sun_share = -1, grain_light = -1, overhang_light = -1, plants_on_walls = -1;
        int seasonal = -1, year_turn = -1, lapse = -1, snowy = -1, snow_rule = -1;
    } uniforms_;
    CutUniforms cut_uniforms_;
    Theme theme_;
    /// The materials' textures, an array of them, kept once made (0: none
    /// yet), and while set_view() has them made, their texels.
    std::array<Vector3, kShaderColors> material_colors_;
    GpuTexture material_textures_;
    std::unique_ptr<Background<Texels>> making_textures_;
    /// The colours of the seasons (0: the theme has none), and the planet's
    /// map of them, with its lapse rate (K/m) and its year (days).
    GpuTexture season_colors_, season_waves_, season_heights_;
    double season_lapse_ = 0.0, year_days_ = 1.0;
    climate::SnowParams snow_;
    void load_season_colors();
    bool remake_textures_ = false;  ///< those being made are of another theme
    void make_textures();
    void load_textures(const Texels& texels);
    /// The up they are laid by: the eye's, held until it is kSteadyRad off.
    Vec3 steady_up_;
    /// Sends those made meanwhile to the GPU, if they are done.
    void take_textures();
    /// The meshes of what falls, sent as each is first drawn.
    std::unordered_map<std::shared_ptr<const ChunkMesh>, OwnMesh> falling_meshes_;
    SkyMeshes sky_;
    std::size_t sky_triangles_ = 0;
    // The shadows of the clouds: their program (deep.vert's), its uniforms,
    // their map (its colours and its framebuffer) and where it lies, from
    // the eye: its centre (from the planet's centre) and its axes across the
    // sun's rays, over its whole width; and the sun and the sky it was drawn by.
    Program shadow_program_;
    struct ShadowUniforms {
        int view_proj = -1, offset = -1, eye_world = -1, sea_radius = -1, pass = -1, sky_look = -1;
        int center = -1, sun_dir = -1, ceiling = -1, back_reach = -1, depth_share = -1;
    } shadow_uniforms_;
    GpuTexture shadow_map_;
    GpuFramebuffer shadow_frame_;
    bool shadow_drawn_ = false;
    std::uint64_t shadow_sky_ = 0;
    double shadow_fade_ = 1.0;  ///< how far the sky's fade was (1: none)
    Vec3 shadow_origin_, shadow_u_, shadow_v_, shadow_sun_;
    TerrainShadow terrain_shadow_;
    std::size_t uploads_ = 0;  ///< meshes sent to the GPU so far
    // What is behind all: its program (of the sky's vertices), its
    // uniforms and the map of the stars (0: none).
    Program back_program_;
    AirUniforms back_air_uniforms_;
    struct BackUniforms {
        int opaque_depth = -1, cam_right = -1, cam_up = -1, cam_ahead = -1, tan_half = -1, aspect = -1;
        int pixel = -1, sun_angle = -1, star_map = -1, stars = -1, star_axes = -1;
        int moon_dir = -1, moon_at = -1, moon_axes = -1, moon_albedo = -1;
        int sun_color = -1, low_sun_color = -1;
    } back_uniforms_;
    GpuTexture stars_;
    WindowTriangle over_window_;
    // The lines of what falls: their vertices, written each frame.
    GpuVertexArray falling_array_;
    GpuBuffer falling_buffer_;
    std::size_t falling_capacity_ = 0;  ///< vertices
    FlatKeyMap<GpuMesh> meshes_;  ///< those residency_ holds
    /// The inward normals of the side planes of the frame's view, and the
    /// chunks drawn within them, the nearest first (pick_in_view()).
    std::array<Vec3, 4> view_sides_{};
    std::vector<InView> in_view_;
    bool cuts_ = false;  ///< some of them are drawn in part
    MeshArena arena_;  ///< the chunks' meshes (before residency_, which drops them into it)
    MeshResidency residency_;
    std::size_t triangles_drawn_ = 0;
    GpuTimer gpu_shadows_, gpu_ground_, gpu_rest_;

    int width_ = 0, height_ = 0;
    GpuTexture color_, depth_;
    GpuFramebuffer scene_;  ///< colour and depth
    GpuFramebuffer water_;  ///< the colour only, for the water, which reads the depths
    /// How far what each pixel shows is (deep.frag's seenDepth, half
    /// floats): the scene's second colours, and a framebuffer of them alone
    /// to clear them to the farthest.
    GpuTexture seen_;
    GpuFramebuffer seen_frame_;
    DeepBlur blur_;
    DeepPuffs puffs_;
};

}  // namespace sphorex::viewer
