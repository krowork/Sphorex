// Sphorex Viewer — GPU side: uploads a Scene to raylib meshes and draws it.
#pragma once

#include "atmosphere.hpp"
#include "culling.hpp"
#include "lighting.hpp"
#include "renderer_passes.hpp"
#include "scene.hpp"
#include "scene_pick.hpp"

#include <raylib.h>

#include <array>
#include <cstdint>
#include <vector>

namespace sphorex::viewer {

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
    /// (with the colours masked by the caller), as last drawn with colours
    /// from the same eye: of the same detail.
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
    /// Whether some of the finer cells wanted at the last frame are still
    /// being built or waiting to be (refine.hpp).
    [[nodiscard]] bool refining() const { return faces_.refining(); }
    /// The depths finer than the planet's that the faces towards `dir` are
    /// drawn with (refine.hpp): 0 for the planet's own.
    [[nodiscard]] int refined_under(const Vec3& dir) const {
        return faces_.refined_at(surface_index(locate_surface(dir, kDetailPatchDepth)));
    }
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
    /// The level of detail to draw each detail patch of the camera's view
    /// with (detail_level()), or none: the finest everywhere; and the depths
    /// finer than the planet's it needs (refine_depths()), as many as
    /// kRefinedCells allow, or none (and none unless `refine`).
    /// The haze of `lighting` dims what is far, which may then be coarser.
    [[nodiscard]] rendering::PatchLevels detail(const Camera3D& camera, const Lighting& lighting,
                                                bool refine = true) const;

    rendering::FacePass faces_;
    rendering::EdgePass edges_;
    rendering::CloudPass clouds_;
    rendering::ShadowPass shadows_;
    rendering::SkyPass sky_;
    std::vector<double> level_cell_angles_;  ///< PreparedScene's
    std::vector<Patch> detail_patches_;      ///< PreparedScene's
    /// The detail patches across the edges of each (SurfaceTiling::neighbors()).
    std::vector<std::array<std::uint32_t, 3>> patch_neighbors_;
    /// Of the faces last drawn with colours, and from where.
    rendering::PatchLevels drawn_levels_;
    Vector3 drawn_from_{};
};

/// Draws line segments (pairs of points) with the immediate-mode batcher,
/// which sends them every frame: for a few, or for those that change.
void draw_segments(const std::vector<Vec3>& points, Color color);

}  // namespace sphorex::viewer
