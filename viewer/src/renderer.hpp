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

    /// Replaces the GPU data with the scene's triangle soup, its cells'
    /// colours and the planet's columns, over which the clouds are drawn.
    void upload(const Scene& scene);
    /// Replaces only the cells' colours (the scene's cells must be the ones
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
    /// A shading program with the lights of Lighting.
    struct LitShader {
        Shader shader{};
        int view_pos_loc = -1;
        int sun_dir_loc = -1;
        int light_mode_loc = -1;
        int flux_scale_loc = -1;

        void load(const char* vertex_code);
        void set(const Camera3D& camera, const Lighting& lighting) const;
    };
    /// The caps or the walls of the clouds or the rain, one instance each.
    struct FaceBuffer {
        unsigned int array = 0;  ///< vertex array (0: none)
        unsigned int buffer = 0;
        int count = 0;

        void upload(const std::vector<CloudFace>& faces);
        void release();
    };
    struct FaceBuffers {
        FaceBuffer caps, walls;
    };

    void release_edges();
    void upload_columns(const Scene& scene);
    void draw_cloud_faces(const FaceBuffers& faces);

    std::vector<Mesh> meshes_;
    LitShader face_shader_;
    Material material_{};        ///< face_shader_ and, as its texture, the cells' colours
    std::size_t color_count_ = 0;  ///< cells in that texture

    LitShader cloud_shader_;
    FaceBuffers clouds_, rain_;
    unsigned int corner_texture_ = 0;  ///< corners of each planet column's triangle (0: no planet)
    int segments_loc_ = -1;
    int walls_loc_ = -1;
    int radii_loc_ = -1;
    int cloud_segments_ = 1;     ///< per edge of the clouds' caps and walls
    std::vector<float> radii_;   ///< boundaries of the shells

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
