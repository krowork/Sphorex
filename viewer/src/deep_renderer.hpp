// Sphorex Viewer — draws the chunks of a DeepWorld: their meshes on the GPU,
// each from where it is less where the eye is, the ground and then the
// water, blended over it by the way through it.
#pragma once

#include "deep_world.hpp"

#include <raylib.h>

#include <cstddef>
#include <unordered_map>
#include <unordered_set>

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
    [[nodiscard]] bool holds(const ChunkKey& key) const { return meshes_.contains(key); }
    /// Draws the frame into the window (between BeginDrawing() and the rest).
    void draw(const DeepWorld& world, const DeepCamera& camera, const DeepLight& light, bool underwater);

    [[nodiscard]] std::size_t meshes() const noexcept { return meshes_.size(); }
    [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
    [[nodiscard]] std::size_t triangles_drawn() const noexcept { return triangles_drawn_; }
    /// Chunks picked whose meshes are made but not on the GPU yet.
    [[nodiscard]] std::size_t waiting() const noexcept { return waiting_; }

private:
    struct GpuMesh {
        unsigned int array = 0;
        unsigned int vertices = 0;
        unsigned int indices = 0;
        int opaque = 0;       ///< indices of opaque faces, from the first
        int translucent = 0;  ///< then of water
        Vec3 origin;
        std::size_t bytes = 0;
        std::uint64_t used = 0;  ///< the last frame it was wanted
    };

    void upload(const ChunkKey& key, const ChunkMesh& mesh);
    static void release(const GpuMesh& mesh);
    void resize(int width, int height);
    void draw_pass(const DeepWorld& world, const DeepCamera& camera, bool water);

    Shader shader_{};
    int view_proj_ = -1, offset_ = -1, eye_world_ = -1, sea_radius_ = -1, mode_ = -1, sun_dir_ = -1, sky_ = -1,
        fog_ = -1, log_far_ = -1, underwater_ = -1, water_color_ = -1, water_sigma_ = -1, screen_ = -1,
        opaque_depth_ = -1, eye_grain_ = -1, material_colors_ = -1;
    std::unordered_map<ChunkKey, GpuMesh> meshes_;
    std::unordered_set<ChunkKey> changed_;  ///< on the GPU, made again since
    std::size_t waiting_ = 0;
    std::size_t bytes_ = 0;
    std::uint64_t frame_ = 0;
    std::size_t triangles_drawn_ = 0;

    int width_ = 0, height_ = 0;
    unsigned int color_ = 0, depth_ = 0;
    unsigned int scene_ = 0;  ///< colour and depth
    unsigned int water_ = 0;  ///< the colour only, for the water, which reads the depths
};

}  // namespace sphorex::viewer
