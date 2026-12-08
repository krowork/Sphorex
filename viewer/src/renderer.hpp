// Sphorex Viewer — GPU side: uploads a Scene to raylib meshes and draws it.
#pragma once

#include "scene.hpp"

#include <raylib.h>

#include <vector>

namespace sphorex::viewer {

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
    /// Draws the faces with a two-sided headlight shading.
    void draw_faces(const Camera3D& camera);

private:
    void release_meshes();

    std::vector<Mesh> meshes_;
    Shader shader_{};
    Material material_{};
    int view_pos_loc_ = -1;
};

/// Draws line segments (pairs of points) with the immediate-mode batcher.
void draw_segments(const std::vector<Vec3>& points, Color color);

}  // namespace sphorex::viewer
