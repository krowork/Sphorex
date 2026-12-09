// Sphorex Viewer — GPU side: uploads a Scene to raylib meshes and draws it.
#pragma once

#include "scene.hpp"

#include <raylib.h>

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
};

/// Owns the GPU meshes of the current scene and the shading program.
/// Must be created after InitWindow() and destroyed before CloseWindow().
class SceneRenderer {
public:
    SceneRenderer();
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    /// Replaces the GPU data with the scene's triangle soup.
    void upload(const Scene& scene);
    /// Replaces only the vertex colours (the scene's geometry must be the one
    /// last uploaded), e.g. after recolor_climate().
    void update_colors(const Scene& scene);
    /// Draws the faces with the given lighting.
    void draw_faces(const Camera3D& camera, const Lighting& lighting = {});

    /// Replaces the cloud deck (empty = none).
    void upload_clouds(const CloudLayer& layer);
    /// Replaces only the deck's vertex colours, e.g. after update_clouds().
    void update_cloud_colors(const CloudLayer& layer);
    /// Draws the deck, blended over what is already drawn (call it after the
    /// opaque geometry). It does not write the depth buffer.
    void draw_clouds(const Camera3D& camera, const Lighting& lighting = {});

    /// Replaces the river ribbons and lakes (empty = none).
    void upload_rivers(const RiverLayer& layer);
    /// Draws them, opaque, over the faces (call it after draw_faces).
    void draw_rivers(const Camera3D& camera, const Lighting& lighting = {});

private:
    void set_lighting(const Camera3D& camera, const Lighting& lighting);

    std::vector<Mesh> meshes_;
    std::vector<Mesh> cloud_meshes_;
    std::vector<Mesh> river_meshes_;
    Shader shader_{};
    Material material_{};
    int view_pos_loc_ = -1;
    int sun_dir_loc_ = -1;
    int light_mode_loc_ = -1;
    int flux_scale_loc_ = -1;
};

/// Draws line segments (pairs of points) with the immediate-mode batcher.
void draw_segments(const std::vector<Vec3>& points, Color color);

}  // namespace sphorex::viewer
