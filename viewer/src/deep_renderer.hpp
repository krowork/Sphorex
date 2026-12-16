// Sphorex Viewer — draws the chunks of a DeepWorld: their meshes on the GPU,
// each from where it is less where the eye is, the ground and then the
// water, blended over it by the way through it.
#pragma once

#include "deep_world.hpp"
#include "mesh_residency.hpp"
#include "shader_program.hpp"

#include <cstddef>
#include <unordered_map>

namespace sphorex::viewer {

/// The sky and the sun.
struct DeepLight {
    Vec3 sun{1.0, 0.0, 0.0};  ///< unit, towards it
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
    /// Draws the frame into the window (between BeginDrawing() and the rest).
    void draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater);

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
    };

    /// Sends a mesh to the GPU, in the place of the one it has (if any);
    /// returns its bytes there.
    std::size_t upload(const ChunkKey& key, const ChunkMesh& mesh);
    static void release(const GpuMesh& mesh);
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
    /// Leaves the GPU as raylib does, and the picture in the window.
    void present() const;
    /// Draws the ground's (opaque) or the water's faces of the chunks drawn.
    void draw_pass(const DeepWorld& world, const DeepCamera& camera, bool water);

    Program program_;
    /// Where the shader's uniforms are (shaders/deep.*).
    struct Uniforms {
        int view_proj = -1, offset = -1, eye_world = -1, sea_radius = -1, mode = -1, sun_dir = -1, sky = -1;
        int fog = -1, log_far = -1, underwater = -1, water_color = -1, water_sigma = -1, screen = -1;
        int opaque_depth = -1, eye_grain = -1, material_colors = -1;
    } uniforms_;
    std::unordered_map<ChunkKey, GpuMesh> meshes_;  ///< those residency_ holds
    MeshResidency residency_;
    std::size_t triangles_drawn_ = 0;

    int width_ = 0, height_ = 0;
    unsigned int color_ = 0, depth_ = 0;
    unsigned int scene_ = 0;  ///< colour and depth
    unsigned int water_ = 0;  ///< the colour only, for the water, which reads the depths
};

}  // namespace sphorex::viewer
