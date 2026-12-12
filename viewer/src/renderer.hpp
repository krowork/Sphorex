// Sphorex Viewer — GPU side: uploads a Scene to raylib meshes and draws it.
#pragma once

#include "atmosphere.hpp"
#include "culling.hpp"
#include "scene.hpp"
#include "scene_pick.hpp"
#include "shadows.hpp"

#include <raylib.h>

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace sphorex::viewer {

/// How the faces are lit.
struct Lighting {
    enum class Mode { Headlight = 0, Star = 1, DailyMean = 2 };
    Mode mode = Mode::Headlight;
    /// Unit direction to the star, scene frame (Star; DailyMean uses only its
    /// z, the sine of the star's declination).
    Vec3 star_direction{0.0, 0.0, 1.0};
    /// DailyMean: flux now / flux at the mean distance (semi-major axis).
    double flux_scale = 1.0;
    /// Star: how dark the shadows of the last cast_shadows() are on the faces,
    /// from 0 = none to 1.
    double shadows = 0.0;
    /// Star and DailyMean: how much the air around a camera on the surface is
    /// seen, from 0 = none to 1: its sky, the light of it and how it dims what is far.
    double air = 0.0;
    AirLook air_look;
    /// Brightness of the far stars behind all (0 = none), and the frame of
    /// the scene's axes among them (StarSystem::body_axes()).
    double stars = 0.0;
    std::array<Vec3, 3> axes_among_stars{Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}};
    /// Star: angular radius (radians) of the star's disc, for the eclipses.
    double star_angle = 0.0;
    /// Star: share of the star's disc seen from the camera, past the moon (it
    /// darkens the sky in an eclipse).
    double starlight = 1.0;
    /// Star: the moon, in the scene's frame and units (radius 0 = none).
    struct MoonLook {
        Vec3 centre;
        double radius = 0.0;
        /// Its own axes (star::Moon::axes()), which its markings turn with.
        std::array<Vec3, 3> axes{Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}};
        double albedo = 0.12;
        double planet_radius = 1.0;  ///< of the planet, whose shadow falls on it
    } moon;
};

/// Owns the GPU meshes of the current scene and the shading program.
/// Must be created after InitWindow() and destroyed before CloseWindow().
class SceneRenderer {
public:
    SceneRenderer();
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    /// Replaces the GPU data with the scene's triangle soup, its cells'
    /// colours and the planet's columns, over which the clouds are drawn.
    void upload(const Scene& scene);
    /// Replaces only the cells' colours (the scene's cells must be the ones
    /// last uploaded), e.g. after recolor_climate().
    void update_colors(const Scene& scene);
    /// Works out the shadows that the faces cast on each other around an eye on
    /// the surface and, if `clouds`, those of the clouds on them (`fade`: as in
    /// draw_clouds()). To be called before the frame's drawing begins.
    void cast_shadows(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds, double fade = 1.0);
    /// Loads the map of the far stars: an equirectangular image of the whole
    /// sky. Returns false (and shows none) if it cannot.
    bool load_stars(const char* path);
    [[nodiscard]] bool has_stars() const { return stars_.id != 0; }
    /// Draws the stars and the sky of Lighting::air, over the whole window and
    /// behind all that is drawn later. The sky's light hides the stars.
    void draw_sky(const Camera3D& camera, const Lighting& lighting) const;
    /// How much the far stars show, from 0 = not at all (none loaded, or the
    /// sky's light hides them) to 1, as draw_sky() dims them overhead.
    [[nodiscard]] double stars_seen(const Camera3D& camera, const Lighting& lighting) const;
    /// Draws the moon of Lighting::moon (lit by the star: Lighting::Mode::Star
    /// only), where it is, behind what is nearer. Call it after the opaque
    /// geometry.
    void draw_moon(const Camera3D& camera, const Lighting& lighting) const;
    /// Draws the faces with the given lighting.
    void draw_faces(const Camera3D& camera, const Lighting& lighting = {});

    /// Replaces the cell edges.
    void upload_edges(const SceneEdges& edges);
    /// Draws the edges in one opaque colour, over what is already drawn. `faces`: so
    /// are the faces, and only the edges around them can be seen. Of the lighting, only its air counts.
    void draw_edges(const Camera3D& camera, Color color, bool faces, const Lighting& lighting = {});

    /// Replaces the cloud, high cloud and rain cells (empty = none), e.g. after update_clouds().
    void upload_clouds(const CloudLayer& layer);
    /// Draws the rain, the clouds over it, or both, blended over what is
    /// already drawn (call it after the opaque geometry). It does not write
    /// the depth buffer. `fade`: from 0 = the clouds before (see
    /// CloudFace::before) to 1 = those uploaded. `streak_seconds`: the time of
    /// the animation of the streaks of the rain and the snow (see load_streaks()).
    /// `surface`: from 0 = in orbit, where the rain and the snow are their
    /// colour, to 1 = on the surface, where they are only their streaks.
    /// `density`: of the clouds, not of the rain: each face lets through as much as so many of them.
    /// Over 1, the most opaque ones do write the depth buffer, and hide all behind them.
    void draw_clouds(const Camera3D& camera, const Lighting& lighting = {}, bool clouds = true, bool rain = true,
                     double fade = 1.0, double streak_seconds = 0.0, double density = 1.0,
                     double surface = 0.0);
    /// Loads the animations (GIFs, tiles with transparency) drawn over the
    /// walls of the rain and of the snow. Returns false if either cannot be:
    /// that one has no streaks.
    bool load_streaks(const char* rain_path, const char* snow_path);

private:
    /// A shading program with the lights and the air of Lighting.
    struct LitShader {
        Shader shader{};
        int view_pos_loc = -1;
        int sun_dir_loc = -1;
        int light_mode_loc = -1;
        int flux_scale_loc = -1;
        int air_loc = -1;
        int sky_zenith_loc = -1;
        int sky_horizon_loc = -1;
        int sky_glow_loc = -1;
        int horizon_dip_loc = -1;
        int air_shell_loc = -1;
        int skylight_loc = -1;
        int moon_ball_loc = -1;
        int star_angle_loc = -1;

        void load(const char* vertex_code, const char* fragment_code);
        void set(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const;
    };
    /// Consecutive vertices or instances that are drawn together, or not at all.
    struct Range {
        int first = 0;
        int count = 0;
    };
    /// Vertices or instances on the GPU.
    struct Buffer {
        unsigned int array = 0;  ///< vertex array (0: none)
        unsigned int buffer = 0;

        void release();
    };
    /// The clouds or the rain: their caps and walls, one instance each, by blocks.
    struct CloudBuffers {
        struct Block {
            Patch patch;
            Range caps, walls;
            int shells = 0;  ///< that its cells span, at most
        };
        Buffer caps, walls;
        std::vector<Block> blocks;  ///< those with any face
    };

    void upload_faces(const Scene& scene);
    void upload_columns(const Scene& scene);
    /// Cone of each block of cells (see cloud_block_columns()).
    struct Cone {
        Vec3 direction;
        double angle = 0.0;
    };
    /// The cells the clouds are drawn over: the planet's columns, or those of
    /// a local sky. The corners of each one's triangle (three texels each),
    /// the cone of each block of them, and the triangles of their faces.
    struct CloudGrid {
        unsigned int corners = 0;  ///< texture (0: none)
        std::vector<Cone> cones;
        int segments = 0;          ///< per edge of the caps and walls (0: not set yet)
        unsigned int indices = 0;  ///< their triangles, with that many

        /// Replaces the cells, given their triangles (unit directions).
        void set_cells(std::span<const std::array<Vec3, 3>> cells);
        void set_segments(int segments);
        void release();
    };
    void upload_cloud_faces(const CloudFaces& faces, const CloudGrid& grid, CloudBuffers& buffers) const;
    /// Sets the clouds' shader to draw them with this matrix from the world to
    /// clip space, until end_cloud_faces().
    void begin_cloud_faces(const Matrix& clip, double fade, double streak_seconds) const;
    void end_cloud_faces() const;
    /// Draws the blocks `in_sight` of an eye. `both_sides`: the walls also from
    /// behind, for their streaks.
    void draw_cloud_faces(const CloudGrid& grid, const CloudBuffers& buffers, std::vector<bool> in_sight,
                          const Vec3& eye, bool both_sides) const;
    /// Draws the puffs of the local sky (see CloudPuff), `fade` of them.
    void draw_puffs(const Matrix& clip, double fade) const;
    /// The same for the columns' faces and those of the local sky, in sight.
    void draw_both(const CloudBuffers& columns, const CloudBuffers& local, const View& seen, bool both_sides) const;
    /// The air over the cells.
    [[nodiscard]] Atmosphere atmosphere(const Lighting& lighting) const {
        return Atmosphere::over(opaque_radius_, highest_, lighting.air_look.haze);
    }
    /// What the camera sees past the planet: to be called while it draws.
    [[nodiscard]] View view(const Camera3D& camera) const;
    /// Whether the camera is out of all the cells, so that it sees none from within.
    [[nodiscard]] bool outside(const Camera3D& camera) const;

    /// What is seen from the star, a box beside the other: the depths of the
    /// faces and, on its own, how much the clouds before them let through.
    struct ShadowMap {
        static constexpr int kTexels = 2048;  ///< per side of a box
        /// The same for the clouds: fewer, as many layers of them cover each.
        static constexpr int kCloudTexels = kTexels / 2;
        unsigned int framebuffer = 0;
        unsigned int depths = 0;
        unsigned int cloud_framebuffer = 0;  ///< with depths of its own, copied from the others
        unsigned int clouds = 0;
        bool tried = false;   ///< to make it: only once
        bool usable = false;  ///< else there are no shadows

        void load();
        void release();
    };
    /// Draws on its map what the clouds let through to the shadow boxes.
    void cast_cloud_shadows(double fade) const;
    /// Gives the face shader the shadows, or none.
    void set_shadows(double strength) const;

    LitShader face_shader_;
    Shader shadow_shader_{};
    ShadowMap shadow_map_;
    std::array<ShadowBox, kShadowBoxes> shadow_boxes_;
    int shadows_loc_ = -1;
    int shadow_clips_loc_ = -1;
    int shadow_texels_loc_ = -1;
    Buffer faces_;  ///< the cells' triangles
    struct Block {
        Patch patch;
        Range vertices;
    };
    std::vector<Block> face_blocks_;
    double highest_ = 0.0;         ///< of all the cells
    double opaque_radius_ = 0.0;   ///< see opaque_radius()
    unsigned int color_texture_ = 0;  ///< the cells' colours
    std::size_t color_count_ = 0;  ///< cells in that texture

    LitShader cloud_shader_;
    CloudBuffers clouds_, rain_, high_;
    CloudGrid columns_grid_;  ///< the planet's columns (no corners: no planet)
    /// The sky around a camera on the surface, and its clouds.
    CloudGrid local_grid_;
    std::shared_ptr<const LocalSky> local_sky_;
    CloudBuffers local_clouds_, local_rain_, local_high_;
    /// Its clouds as drawn: soft puffs.
    LitShader puff_shader_;
    int puff_fade_loc_ = -1;
    Buffer puffs_;
    int puff_count_ = 0;
    int segments_loc_ = -1;
    int part_loc_ = -1;
    int radii_loc_ = -1;
    int fade_loc_ = -1;
    int density_loc_ = -1;
    int least_opacity_loc_ = -1;
    int streak_time_loc_ = -1;
    int color_share_loc_ = -1;
    int streak_share_loc_ = -1;
    int rain_frames_loc_ = -1;
    int snow_frames_loc_ = -1;
    /// An animation of streaks: its frames, one under the other.
    struct Streaks {
        Texture2D texture{};
        int frames = 0;

        bool load(const char* path);
    };
    Streaks rain_streaks_, snow_streaks_;
    std::vector<float> radii_;   ///< boundaries of the shells

    Buffer edges_;  ///< the ends of the cells' edges
    std::vector<Block> edge_blocks_;
    std::size_t exposed_edge_blocks_ = 0;  ///< the first ones: see SceneEdges::exposed
    LitShader edge_shader_;
    int edge_color_loc_ = -1;

    LitShader sky_shader_;
    int ahead_loc_ = -1;
    int right_loc_ = -1;
    int above_loc_ = -1;
    int stars_loc_ = -1;
    int star_axes_loc_ = -1;
    Texture2D stars_{};
    unsigned int sky_array_ = 0;  ///< a vertex array without attributes

    LitShader moon_shader_;
    int moon_ahead_loc_ = -1;
    int moon_right_loc_ = -1;
    int moon_above_loc_ = -1;
    int moon_mvp_loc_ = -1;
    int moon_axes_loc_ = -1;
    int moon_albedo_loc_ = -1;
    int planet_radius_loc_ = -1;
    /// Sets the directions of the window's middle, side and top (see kSkyVertexShader).
    static void set_window_directions(const Shader& shader, int ahead_loc, int right_loc, int above_loc);
};

/// Draws line segments (pairs of points) with the immediate-mode batcher,
/// which sends them every frame: for a few, or for those that change.
void draw_segments(const std::vector<Vec3>& points, Color color);

}  // namespace sphorex::viewer
