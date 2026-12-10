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

    /// Replaces the cell edges (pairs of points; empty = none).
    void upload_edges(const std::vector<Vec3>& points);
    /// Draws the edges in one colour, over what is already drawn.
    void draw_edges(Color color);

    /// Replaces the cloud and rain cells (empty = none), e.g. after update_clouds().
    void upload_clouds(const CloudLayer& layer);
    /// Draws the rain, the clouds over it, or both, blended over what is
    /// already drawn (call it after the opaque geometry). It does not write
    /// the depth buffer.
    void draw_clouds(const Camera3D& camera, const Lighting& lighting = {}, bool clouds = true, bool rain = true);

private:
    void release_edges();
    void set_lighting(const Camera3D& camera, const Lighting& lighting);

    std::vector<Mesh> meshes_;
    std::vector<Mesh> cloud_meshes_;
    std::vector<Mesh> rain_meshes_;
    Shader shader_{};
    Material material_{};
    int view_pos_loc_ = -1;
    int sun_dir_loc_ = -1;
    int light_mode_loc_ = -1;
    int flux_scale_loc_ = -1;

    unsigned int edge_array_ = 0;   ///< vertex array of the edges (0: none)
    unsigned int edge_buffer_ = 0;  ///< its positions
    int edge_vertices_ = 0;
    Shader edge_shader_{};
    int edge_color_loc_ = -1;
};

/// Draws line segments (pairs of points) with the immediate-mode batcher,
/// which sends them every frame: for a few, or for those that change.
void draw_segments(const std::vector<Vec3>& points, Color color);

}  // namespace sphorex::viewer
