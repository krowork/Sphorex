// Sphorex Viewer — draws the chunks of a DeepWorld: their meshes on the GPU,
// each from where it is less where the eye is, the ground and then the
// water, blended over it by the way through it, and the clouds' blocks
// blended over all.
#pragma once

#include "atmosphere.hpp"
#include "background.hpp"
#include "deep_clouds.hpp"
#include "deep_params.hpp"
#include "deep_weather.hpp"
#include "deep_world.hpp"
#include "flat_key_map.hpp"
#include "mesh_arena.hpp"
#include "mesh_residency.hpp"
#include "shader_program.hpp"
#include "shadow_grid.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sphorex::viewer {

/// The sky and the sun.
struct DeepLight {
    Vec3 sun{1.0, 0.0, 0.0};  ///< unit, towards it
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
    /// Draws the water and the air as `view` says (deep.view.*).
    explicit DeepRenderer(const DeepView& view = {});
    /// Drops the meshes of the ground's chunks: those of another world.
    void forget_chunks() {
        residency_.clear();
        terrain_drawing_.reset();
    }
    /// How the water and the air are drawn from the next frame on.
    /// The textures, asked for the first time, are made on a thread of their
    /// own and show once they are done.
    void set_view(const DeepView& view);
    ~DeepRenderer();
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
    /// on the surface (not in orbit), with what is far blurred.
    void draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater,
              bool on_surface);

    /// The faces of the clouds to draw (DeepClouds' meshes): those it does
    /// not have are sent to the GPU, some each frame; until all are, and
    /// the last sky has faded in, the last whole sky is drawn. Then the new
    /// one fades in over the time the last took to come (kSkyFadeLeast …
    /// kSkyFadeMost s), so that the clouds, made in steps, move on smoothly:
    /// its chunks that the last did not have come in, the last's that it
    /// has not go, and those of both stay.
    void set_sky(std::vector<std::shared_ptr<const ChunkMesh>> meshes);
    static constexpr double kSkyFadeLeast = 0.25;
    static constexpr double kSkyFadeMost = 8.0;
    /// Meshes of the sky to send yet.
    [[nodiscard]] std::size_t sky_waiting() const noexcept;
    /// Is a sky fading in, or one waiting to?
    [[nodiscard]] bool sky_changing() const noexcept {
        return sky_pending_ || !sky_going_.empty() || !sky_coming_.empty();
    }
    /// Has the maps of the terrain's shadows drawn in one frame each: for
    /// pictures, which wait for them, and need no even frames.
    void draw_shadows_at_once(bool at_once) { shadows_at_once_ = at_once; }
    /// Was some of the map of the terrain's shadows to be drawn again in the last frame?
    [[nodiscard]] bool shadows_changing() const noexcept { return terrain_waiting_; }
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
    struct GpuMesh {
        unsigned int array = 0;
        unsigned int vertices = 0;  ///< its own buffers (none in the arena)
        unsigned int indices = 0;
        /// Its place in arena_, if there (in_arena), else at the start of its own.
        MeshArena::Place place;
        bool in_arena = false;
        [[nodiscard]] int base_vertex() const noexcept { return static_cast<int>(place.vertex); }
        int opaque = 0;       ///< indices of opaque faces, from the first
        int translucent = 0;  ///< then of water
        /// Of the opaque faces and of the translucent ones, the caps over
        /// the cells and under them (ChunkMesh's order).
        ChunkMesh::Caps opaque_caps, translucent_caps;
        Vec3 origin;
        double reach = 0.0;  ///< the farthest of its vertices from its origin (m)
        /// The least and the greatest distance of its vertices from the
        /// planet's centre (m).
        double lowest = 0.0, highest = 0.0;
        double ground_over = 0.0;  ///< ChunkMesh::ground_over_m
        std::uint64_t serial = 0;  ///< one more for each mesh sent, so that none has another's
        /// ChunkMesh's, after what facing() reads first, next to it.
        std::array<ChunkMesh::WallGroup, ChunkMesh::kWallGroups> opaque_walls{};
    };
    /// A chunk drawn: its cells' level and its mesh.
    struct InView {
        int level = 0;
        const GpuMesh* mesh = nullptr;
    };

    // The constructor's steps, in its order. `air` is the head of the
    // fragments' programs (deep_air.glsl), `lit` that of those lit by the
    // sun with its shadows (and deep_shadows.glsl).
    void load_program(const std::string& lit);
    void load_rays(const std::string& lit);
    void load_terrain_shadows();
    void load_cloud_shadows();
    void load_background(const std::string& air);
    void load_blur();

    /// Sends a mesh to the GPU, in the place of the one it has (if any);
    /// returns its bytes there.
    std::size_t upload(const ChunkKey& key, const ChunkMesh& mesh);
    [[nodiscard]] static GpuMesh to_gpu(const ChunkMesh& mesh, std::size_t* bytes);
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
    /// Adds them to arena_'s list, with the chunk's offset from the eye and
    /// its cells' thickness, and counts them as drawn.
    void add_to_list(const GpuMesh& mesh, const Facing& faces, const DeepCamera& camera, float cell_m);
    void release(const GpuMesh& mesh);
    /// Of the lines of what falls (their vertices, without indices).
    void release_falling();
    /// Sends meshes of the sky that the GPU lacks, if any, and draws the
    /// new sky from when all are there.
    void sync_sky();
    /// How far the fade into the sky drawn is (0 … 1).
    [[nodiscard]] double sky_fade() const;
    /// Drops from the GPU the meshes of the sky neither drawn nor going.
    void release_unused_sky();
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
    /// The depths of the ground's faces drawn as the sun sees them, in a
    /// near and a far box around the eye (shaders/deep_depth.frag), each when
    /// the sun or the eye have changed enough since it was drawn, or the
    /// chunks drawn within it; none with the sun under the horizon. A box is
    /// drawn over some frames, so many triangles in each, aside, and the last
    /// stays in the map until it is whole: at once it took as long as two
    /// frames of the GPU, in cells of 0.3 m among trees, several times a second.
    void draw_terrain_shadow(const DeepWorld& world, const DeepCamera& camera);
    /// Is what box k holds too far from what it should to wait for it?
    [[nodiscard]] bool terrain_shadow_lost(std::size_t k, const Vec3& watched) const;
    /// Should box k be drawn again? (It remembers the chunks it need not be
    /// drawn again for.)
    [[nodiscard]] bool terrain_shadow_stale(std::size_t k, const DeepWorld& world, const Vec3& watched);
    /// The chunks drawn that reach into box k around a centre (from the
    /// planet's centre): across the sun's rays of `grid` within its sides,
    /// and along them within its depth.
    [[nodiscard]] std::vector<ChunkKey> terrain_shadow_chunks(std::size_t k, const DeepWorld& world, const ShadowGrid& grid,
                                                              const Vec3& centre) const;
    /// Begins to draw box k as it is now, in place of any being drawn.
    void begin_terrain_shadow(std::size_t k, const DeepWorld& world, const DeepCamera& camera, bool whole);
    /// Draws up to some `left` triangles of the box being drawn (all of it if
    /// `whole`), and takes them from `left`; true once it is in the map.
    bool go_on_with_terrain_shadow(std::size_t& left);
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
    /// What is far blurred by its distance (shaders/deep_blur.frag): the
    /// deviation of each pixel into sigma_, then across the window into
    /// blur_color_, then up and down back into the scene's colours; nothing
    /// if deep.view.blur_px is 0.
    void draw_blur(const DeepCamera& camera);
    /// Leaves the GPU as raylib does, and the picture in the window.
    void present() const;
    /// The chunks drawn whose meshes are in the window (in_view_), from
    /// the eye and the side planes of its view.
    void pick_in_view(const DeepWorld& world, const DeepCamera& camera);
    /// Draws the ground's (opaque) or the water's faces of the chunks in view.
    void draw_pass(const DeepWorld& world, const DeepCamera& camera, bool water);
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
        int eye_height = -1, sigma = -1, scale = -1, radius = -1;
        [[nodiscard]] static AirUniforms of(const Program& program);
    };
    void set_air(const Program& program, const AirUniforms& at) const;

    /// Where a program's uniforms of the shadows are (deep_shadows.glsl).
    struct LitUniforms {
        int sunlight = -1, cloud_shadow = -1, center = -1, u = -1, v = -1, ceiling = -1, on = -1;
        int terrain_shadow = -1, terrain_clip = -1, terrain_shift = -1, terrain_texel = -1, terrain_on = -1;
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
    } rays_uniforms_;
    // The shafts at half the window's size: their colours (premultiplied,
    // in half floats) and framebuffer, and the program that lays them over
    // the window, with where its two textures are.
    Program rays_up_program_;
    int rays_up_rays_ = -1, rays_up_depth_ = -1;
    unsigned int rays_color_ = 0;
    unsigned int rays_frame_ = 0;
    /// Where the shader's uniforms are (shaders/deep.*).
    struct Uniforms {
        int view_proj = -1, offset = -1, eye_world = -1, sea_radius = -1, mode = -1, sky = -1;
        int log_far = -1, underwater = -1, water_color = -1, water_sigma = -1, fresh_sigma = -1, screen = -1;
        int opaque_depth = -1, eye_grain = -1, material_colors = -1, sky_look = -1, haze = -1, ground_cell = -1;
        int ground_over = -1, cell_m = -1, depth_share = -1, textured = -1;
        int eye_foot = -1, eye_tall = -1, foot_scale = -1, steady_up = -1;
    } uniforms_;
    /// The materials' textures, an array of them, kept once made (0: none
    /// yet), and while set_view() has them made, their texels.
    unsigned int material_textures_ = 0;
    std::unique_ptr<Background<std::vector<std::uint8_t>>> making_textures_;
    void load_textures(const std::vector<std::uint8_t>& texels);
    /// The up they are laid by: the eye's, held until it is kSteadyRad off.
    Vec3 steady_up_;
    /// Sends those made meanwhile to the GPU, if they are done.
    void take_textures();
    // The sky: the meshes of the clouds on the GPU, by the mesh they were
    // sent from; those drawn, and those to draw once all are sent and the
    // fade is over. While one is, those of the last sky that the one drawn
    // has not, and those of this one that the last had not.
    struct SkyMesh {
        std::shared_ptr<const ChunkMesh> mesh;
        GpuMesh gpu;
    };
    std::unordered_map<const ChunkMesh*, SkyMesh> sky_meshes_;
    std::vector<std::shared_ptr<const ChunkMesh>> sky_drawn_;
    std::vector<std::shared_ptr<const ChunkMesh>> sky_next_;
    std::vector<std::shared_ptr<const ChunkMesh>> sky_going_;
    std::unordered_set<const ChunkMesh*> sky_coming_;
    double sky_fade_from_ = 0.0;     ///< GetTime() as it began
    double sky_fade_seconds_ = 0.0;  ///< it takes
    double sky_came_ = -1.0;         ///< GetTime() of the last set_sky()
    double sky_interval_ = 0.0;      ///< between the last two
    bool sky_pending_ = false;
    std::uint64_t sky_number_ = 0;  ///< of the sky drawn, one more each time it changes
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
    unsigned int shadow_map_ = 0;
    unsigned int shadow_frame_ = 0;
    bool shadow_drawn_ = false;
    std::uint64_t shadow_sky_ = 0;
    double shadow_fade_ = 1.0;  ///< how far the sky's fade was (1: none)
    Vec3 shadow_origin_, shadow_u_, shadow_v_, shadow_sun_;
    // The shadows of the terrain: the program of its depths (deep.vert's),
    // their map (each box beside the last) and its framebuffer, and each
    // box as it was drawn: from where, by what sun and chunks, at what time,
    // and from the eye then to the map's coordinates (clip space).
    Program depth_program_;
    int depth_view_proj_ = -1, depth_offset_ = -1;
    unsigned int terrain_map_ = 0;
    unsigned int terrain_frame_ = 0;
    struct TerrainBox {
        bool drawn = false;
        Vec3 eye;
        Vec3 watched;  ///< DeepCamera::watched(), which it is around
        ShadowGrid grid;  ///< of its texels, across the rays of the sun it was drawn by
        Vec3 centre;  ///< from the planet's centre
        std::vector<ChunkKey> chunks;  ///< all those drawn then
        std::size_t uploads = 0;
        /// The meshes drawn into it (GpuMesh::serial), sorted: it is drawn
        /// again for other chunks only if those within it change.
        std::vector<std::uint64_t> meshes;
        double time = 0.0;
        Matrix clip{};
        double texel = 1.0;  ///< m
    };
    std::array<TerrainBox, 2> terrain_boxes_{};
    /// The box being drawn, to the framebuffer of one box beside the map.
    struct TerrainDrawing {
        std::size_t k = 0;
        TerrainBox box;
        std::vector<ChunkKey> chunks;  ///< to draw into it
        std::size_t next = 0;          ///< in chunks
        bool whole = false;            ///< in one frame
        bool cleared = false;
    };
    std::optional<TerrainDrawing> terrain_drawing_;
    bool shadows_at_once_ = false;
    bool terrain_waiting_ = false;  ///< shadows_changing()
    std::size_t terrain_last_ = 1;  ///< the box drawn last: the other goes first
    unsigned int terrain_aside_ = 0;
    unsigned int terrain_aside_frame_ = 0;
    std::size_t uploads_ = 0;  ///< meshes sent to the GPU so far
    // What is behind all: its program (of the sky's vertices), its
    // uniforms and the map of the stars (0: none).
    Program back_program_;
    AirUniforms back_air_uniforms_;
    struct BackUniforms {
        int opaque_depth = -1, cam_right = -1, cam_up = -1, cam_ahead = -1, tan_half = -1, aspect = -1;
        int pixel = -1, sun_angle = -1, star_map = -1, stars = -1, star_axes = -1;
        int moon_dir = -1, moon_at = -1, moon_axes = -1, moon_albedo = -1;
    } back_uniforms_;
    unsigned int stars_ = 0;
    unsigned int sky_array_ = 0;  ///< of no vertices, to draw the triangle over the window
    // The lines of what falls: their vertices, written each frame.
    unsigned int falling_array_ = 0;
    unsigned int falling_buffer_ = 0;
    std::size_t falling_capacity_ = 0;  ///< vertices
    FlatKeyMap<GpuMesh> meshes_;  ///< those residency_ holds
    /// The inward normals of the side planes of the frame's view, and the
    /// chunks drawn within them, the nearest first (pick_in_view()).
    std::array<Vec3, 4> view_sides_{};
    std::vector<InView> in_view_;
    MeshArena arena_;  ///< the chunks' meshes (before residency_, which drops them into it)
    MeshResidency residency_;
    std::size_t triangles_drawn_ = 0;
    GpuTimer gpu_shadows_, gpu_ground_, gpu_rest_;

    int width_ = 0, height_ = 0;
    unsigned int color_ = 0, depth_ = 0;
    unsigned int scene_ = 0;  ///< colour and depth
    unsigned int water_ = 0;  ///< the colour only, for the water, which reads the depths
    /// How far what each pixel shows is (deep.frag's seenDepth, half
    /// floats): the scene's second colours, and a framebuffer of them alone
    /// to clear them to the farthest.
    unsigned int seen_ = 0;
    unsigned int seen_frame_ = 0;
    // The blur: its program and uniforms, the colours blurred across the
    // window and their framebuffer, and the deviation of each pixel (half
    // floats) and theirs.
    Program blur_program_;
    struct BlurUniforms {
        int picture = -1, seen = -1, direction = -1, log_far = -1, blur_m = -1, most_px = -1, zoom = -1, reach = -1;
        int sigmas = -1, making = -1;
    } blur_uniforms_;
    unsigned int blur_color_ = 0;
    unsigned int blur_frame_ = 0;
    unsigned int sigma_ = 0;
    unsigned int sigma_frame_ = 0;
};

}  // namespace sphorex::viewer
