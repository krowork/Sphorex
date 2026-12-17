// Sphorex Viewer — draws the chunks of a DeepWorld: their meshes on the GPU,
// each from where it is less where the eye is, the ground and then the
// water, blended over it by the way through it.
#pragma once

#include "atmosphere.hpp"
#include "deep_clouds.hpp"
#include "deep_weather.hpp"
#include "deep_world.hpp"
#include "mesh_residency.hpp"
#include "shader_program.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <unordered_map>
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
    /// What falls around the eye (falling_streaks()), if anything.
    std::vector<FallingStreak> falling;
    std::uint8_t falling_contents = 0;
};

class DeepRenderer {
public:
    DeepRenderer();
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
    /// Draws the frame into the window (between BeginDrawing() and the rest).
    void draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater);

    /// The cells of the sky to draw (DeepClouds' grids): those it does not
    /// have are sent to the GPU, one grid a frame, the finest first; until
    /// then each level is drawn as last sent.
    void set_sky(const std::array<std::shared_ptr<const CloudGrid>, DeepClouds::kLevels>& grids);
    /// Grids of the sky to send yet.
    [[nodiscard]] std::size_t sky_waiting() const noexcept;
    /// Cells of the sky sent that hold weather.
    [[nodiscard]] std::size_t sky_cells() const noexcept;

    [[nodiscard]] std::size_t meshes() const noexcept { return residency_.meshes(); }
    [[nodiscard]] std::size_t bytes() const noexcept { return residency_.bytes(); }
    [[nodiscard]] std::size_t triangles_drawn() const noexcept { return triangles_drawn_; }
    /// Chunks picked whose meshes are made but not on the GPU yet.
    [[nodiscard]] std::size_t waiting() const noexcept { return residency_.waiting(); }

private:
    struct GpuMesh {
        unsigned int array = 0;
        unsigned int vertices = 0;
        unsigned int indices = 0;
        int opaque = 0;       ///< indices of opaque faces, from the first
        int translucent = 0;  ///< then of water
        Vec3 origin;
        double reach = 0.0;  ///< the farthest of its vertices from its origin (m)
    };

    /// Sends a mesh to the GPU, in the place of the one it has (if any);
    /// returns its bytes there.
    std::size_t upload(const ChunkKey& key, const ChunkMesh& mesh);
    [[nodiscard]] static GpuMesh to_gpu(const ChunkMesh& mesh, std::size_t* bytes);
    static void release(const GpuMesh& mesh);
    /// Sends a grid of the sky that the GPU lacks, if any.
    void sync_sky();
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
    /// The cells of the sky, over all: the way of each pixel's ray
    /// through them (shaders/deep_sky.*).
    void draw_sky(const DeepCamera& camera, const Vec3& sky);
    /// The shadows of the clouds as the sun sees them, into their map
    /// (shaders/deep_cloud_shadow.frag), with where it lies for deep.frag,
    /// when the sky, the sun or the eye have changed enough since the last;
    /// none (the eye's share of the sun all over) without cells of the sky
    /// or with the sun low.
    void draw_cloud_shadow(const DeepCamera& camera);
    /// The depths of the ground's faces drawn as the sun sees them, in a
    /// near and a far box around the eye (shaders/deep_depth.frag), each when
    /// the sun, the eye or the chunks drawn have changed enough since it was
    /// drawn; none with the sun under the horizon.
    void draw_terrain_shadow(const DeepWorld& world, const DeepCamera& camera);
    /// The shafts of the sun's light through the air: what the air in the
    /// shadows of the terrain and the clouds does not scatter of it, taken
    /// from what is drawn (shaders/deep_rays.frag); none at night or under
    /// a grey sky.
    void draw_rays(const DeepCamera& camera, const DeepLight& light);
    /// Where no ground was drawn: the sky, the far stars over the horizon
    /// and the sun (shaders/deep_background.frag).
    void draw_background(const DeepCamera& camera, const DeepLight& light);
    /// The rain or snow falling around the eye, as lines.
    void draw_falling(const DeepLight& light);
    /// Leaves the GPU as raylib does, and the picture in the window.
    void present() const;
    /// Draws the ground's (opaque) or the water's faces of the chunks drawn.
    void draw_pass(const DeepWorld& world, const DeepCamera& camera, bool water);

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
    /// Where a program's uniforms of the sky's grids are (as deep_sky.frag
    /// names them).
    struct GridUniforms {
        int levels = -1, corner = -1, cell_size = -1, east = -1, north = -1, up_axis = -1, sigma = -1;
        int cells = -1, columns = -1;
        [[nodiscard]] static GridUniforms of(const Program& program);
    };
    /// Sets the grids sent, as seen from the eye, with the cells and the
    /// columns at the texture slots 2 and 3; returns how many (0: none).
    int set_grids(const Program& program, const GridUniforms& at, const DeepCamera& camera) const;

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
    /// Where the shader's uniforms are (shaders/deep.*).
    struct Uniforms {
        int view_proj = -1, offset = -1, eye_world = -1, sea_radius = -1, mode = -1, sky = -1;
        int log_far = -1, underwater = -1, water_color = -1, water_sigma = -1, screen = -1;
        int opaque_depth = -1, eye_grain = -1, material_colors = -1, sky_colors = -1, haze = -1;
    } uniforms_;
    // The sky: its program, the grids on the GPU (each level's 128³ cells
    // over the last's, and their columns), those sent and those to send.
    Program sky_program_;
    AirUniforms sky_air_uniforms_;
    GridUniforms sky_grid_uniforms_;
    struct SkyUniforms {
        int opaque_depth = -1, cam_right = -1, cam_up = -1, cam_ahead = -1, tan_half = -1, aspect = -1;
        int log_far = -1, sky = -1;
    } sky_uniforms_;
    // The shadows of the clouds: their program, its uniforms, their map
    // (its colours and its framebuffer) and where it lies, from the eye:
    // its centre (from the planet's centre) and its axes across the sun's
    // rays, over its whole width; and the sun and the grids it was drawn by.
    Program shadow_program_;
    GridUniforms shadow_grid_uniforms_;
    struct ShadowUniforms {
        int center = -1, u = -1, v = -1, sun_dir = -1, eye_up = -1, eye_height = -1, sea_radius = -1;
        int ceiling = -1, back_reach = -1;
    } shadow_uniforms_;
    unsigned int shadow_map_ = 0;
    unsigned int shadow_frame_ = 0;
    bool shadow_drawn_ = false;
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
        Vec3 eye, sun;
        std::vector<ChunkKey> chunks;
        std::size_t uploads = 0;
        double time = 0.0;
        Matrix clip{};
        double texel = 1.0;  ///< m
    };
    std::array<TerrainBox, 2> terrain_boxes_{};
    std::size_t uploads_ = 0;  ///< meshes sent to the GPU so far
    std::array<std::shared_ptr<const CloudGrid>, DeepClouds::kLevels> shadow_grids_{};
    // What is behind all: its program (of the sky's vertices), its
    // uniforms and the map of the stars (0: none).
    Program back_program_;
    AirUniforms back_air_uniforms_;
    struct BackUniforms {
        int opaque_depth = -1, cam_right = -1, cam_up = -1, cam_ahead = -1, tan_half = -1, aspect = -1;
        int pixel = -1, sun_angle = -1, star_map = -1, stars = -1, star_axes = -1;
    } back_uniforms_;
    unsigned int stars_ = 0;
    unsigned int sky_cells_ = 0;
    unsigned int sky_columns_ = 0;
    unsigned int sky_array_ = 0;  ///< of no vertices, to draw the triangle over the window
    std::array<std::shared_ptr<const CloudGrid>, DeepClouds::kLevels> sky_sent_{};
    std::array<std::shared_ptr<const CloudGrid>, DeepClouds::kLevels> sky_next_{};
    // The lines of what falls: their vertices, written each frame.
    unsigned int falling_array_ = 0;
    unsigned int falling_buffer_ = 0;
    std::size_t falling_capacity_ = 0;  ///< vertices
    std::unordered_map<ChunkKey, GpuMesh> meshes_;  ///< those residency_ holds
    MeshResidency residency_;
    std::size_t triangles_drawn_ = 0;

    int width_ = 0, height_ = 0;
    unsigned int color_ = 0, depth_ = 0;
    unsigned int scene_ = 0;  ///< colour and depth
    unsigned int water_ = 0;  ///< the colour only, for the water, which reads the depths
};

}  // namespace sphorex::viewer
