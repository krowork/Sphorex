// Sphorex Viewer — GPU side: uploads a Scene to raylib meshes and draws it.
#pragma once

#include "atmosphere.hpp"
#include "culling.hpp"
#include "renderer_passes.hpp"
#include "scene.hpp"
#include "scene_pick.hpp"

#include <raylib.h>

#include <array>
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
    /// How thick the water around the eye is, when it is under water (0 =
    /// not): the share of the light lost per unit of the scene.
    double underwater = 0.0;
};

/// Owns the GPU meshes of the current scene and the programs that draw them:
/// one pass of each kind (renderer_passes.hpp), called in their order.
/// Must be created after InitWindow() and destroyed before CloseWindow().
class SceneRenderer {
public:
    SceneRenderer();
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    /// What upload() sends of a scene, worked out from it on any thread:
    /// that takes longer than to send it.
    using Prepared = rendering::PreparedScene;
    [[nodiscard]] static Prepared prepare(const Scene& scene);
    /// Replaces the GPU data with the scene's triangle soup, its cells'
    /// colours and the planet's columns, over which the clouds are drawn.
    /// `prepared`: prepare(scene).
    void upload(const Scene& scene, Prepared prepared);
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
    [[nodiscard]] bool has_stars() const { return sky_.has_stars(); }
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
    /// Draws the faces with the given lighting: the opaque ones, then the
    /// water over them, see-through. `colors`: false to draw only their depths
    /// (with the colours masked by the caller).
    void draw_faces(const Camera3D& camera, const Lighting& lighting = {}, bool colors = true);

    /// Replaces the cell edges.
    void upload_edges(const SceneEdges& edges);
    /// Draws the edges in one opaque colour, over what is already drawn. `faces`: so
    /// are the faces, and only the edges around them can be seen. Of the lighting, only its air counts.
    void draw_edges(const Camera3D& camera, Color color, bool faces, const Lighting& lighting = {});

    /// Begins to replace the cloud, high cloud and rain cells (empty = none),
    /// e.g. after update_clouds(): other threads copy them to the GPU, while
    /// the ones before are still drawn, until finish_clouds(). The layer must
    /// not change nor go away until then.
    void upload_clouds(const CloudLayer& layer);
    /// Draws from now on the clouds that upload_clouds() began to copy,
    /// waiting for the copy if it is not done (it takes a few milliseconds
    /// at the finest depths: a frame later it is). Nothing if none.
    void finish_clouds();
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
    /// The air over the cells.
    [[nodiscard]] Atmosphere atmosphere(const Lighting& lighting) const;
    /// What the camera sees past the planet: to be called while it draws.
    [[nodiscard]] View view(const Camera3D& camera) const;
    /// Whether the camera is out of all the cells, so that it sees none from within.
    [[nodiscard]] bool outside(const Camera3D& camera) const;
    /// The level of detail to draw the camera's view with (detail_level()).
    [[nodiscard]] int detail(const Camera3D& camera) const;

    rendering::FacePass faces_;
    rendering::EdgePass edges_;
    rendering::CloudPass clouds_;
    rendering::ShadowPass shadows_;
    rendering::SkyPass sky_;
    std::vector<double> level_cell_angles_;  ///< PreparedScene's
};

/// Draws line segments (pairs of points) with the immediate-mode batcher,
/// which sends them every frame: for a few, or for those that change.
void draw_segments(const std::vector<Vec3>& points, Color color);

}  // namespace sphorex::viewer
