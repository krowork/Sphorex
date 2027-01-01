// Sphorex Viewer — the meshes of a deep planet's chunks in two large
// buffers of the GPU, its vertices and its indices, with one vertex array
// over them: a mesh sent is a range of each (RangeAllocator), not buffers
// and a vertex array of its own, which the driver made and dropped with a
// wait of the GPU that could take a frame.
//
// A mesh is written to a buffer that stays mapped (one third of it for each
// of the last three frames) and copied from there to its place by the GPU,
// in order with its other commands; without one (no OpenGL 4.4), it is sent
// to its place. A range given back is handed out again only once the GPU has
// done all the frames that may have drawn it (a fence at the end of each).
// The buffers grow, copied on the GPU, if a mesh finds no room.
//
// Where the GPU can (can_draw_lists()), the ranges of many meshes are drawn
// in one call, as a list: each with where its chunk is (Chunk), which the
// vertex array gives the shader as attributes 5 to 15 (shaders/deep.vert),
// one row for each chunk, not as uniforms set between calls.
#pragma once

#include "render/gl_calls.hpp"
#include "render/gpu_object.hpp"
#include "scene/range_allocator.hpp"

#include <sphorex/sphorex.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::viewer {

class MeshArena {
public:
    /// Where a mesh is: its first vertex and first index, and how many.
    struct Place {
        std::size_t vertex = 0, vertices = 0;
        std::size_t index = 0, indices = 0;
    };

    MeshArena() = default;
    MeshArena(const MeshArena&) = delete;
    MeshArena& operator=(const MeshArena&) = delete;

    /// Sends a mesh with faces: its vertices, then its opaque faces' indices
    /// and its translucent ones'.
    [[nodiscard]] Place put(const ChunkMesh& mesh);
    /// Gives its place back (once the GPU no longer draws it).
    void free(const Place& place);
    /// After the commands of a frame (before those of the next).
    void end_frame();

    /// Where a chunk drawn in part is cut (shaders/deep.vert's cut*); all 0,
    /// it is whole.
    struct Cut {
        std::array<std::array<float, 3>, 4> inward{};  ///< the normals of four planes, facing in
        std::array<float, 4> away{};  ///< how far within each the eye is (m)
        /// Between these heights over the sea level (m), if `high` is over `low`;
        /// if it is under it, only the ground, without what grows on it.
        float low = 0.0f, high = 0.0f;
    };
    /// What the shader takes of each chunk in a list (shaders/deep.vert's
    /// chunkOffset, chunkCells, chunkAcross, chunkAlong, chunkFold and chunkCut*).
    struct Chunk {
        std::array<float, 3> offset{};  ///< its origin less the eye (m)
        float cell_m = 0.0f;            ///< its cells' thickness (m; 0: none)
        float ground_over = 0.0f;       ///< ChunkMesh::ground_over_m
        std::array<float, 4> across{}, along{};  ///< its CellGrid: with its seed, and with its layer
        std::array<float, 4> fold{};             ///< and with its `off`
        Cut cut;
    };
    /// Are the meshes drawn as lists (start() decides, with the first mesh)?
    [[nodiscard]] bool lists() const noexcept { return list_commands_ != 0; }
    /// The ranges added next are of this chunk.
    void add_chunk(const Chunk& chunk);
    /// A range of `count` indices of a mesh, from its index `first`.
    void add_range(const Place& place, std::size_t first, int count);
    /// Draws the ranges added, with the program in use and the vertex array
    /// bound, and empties the list.
    void draw_list();

    /// The vertex array over the buffers (0 before the first mesh).
    [[nodiscard]] unsigned int array() const noexcept { return array_; }
    /// Bytes of the GPU the buffers take.
    [[nodiscard]] std::size_t bytes() const noexcept;

private:
    static constexpr std::size_t kFrames = 3;
    struct Frame {
        GpuFence fence;
        std::vector<Place> freed;  ///< given back in it
        std::size_t staged = 0;    ///< bytes of its part of the mapped buffer used
    };
    /// A buffer of units of `unit` bytes and the ranges of it handed out.
    struct Buffer {
        GpuBuffer id;
        std::size_t unit = 0;
        RangeAllocator ranges;
    };

    void start();
    /// A range of `count` units of a buffer, which grows for it if need be.
    std::size_t take(Buffer& buffer, std::size_t count);
    void grow(Buffer& buffer, std::size_t units);
    /// Puts `bytes` at `offset` of a buffer: staged and copied, or sent.
    void write(const Buffer& buffer, std::size_t offset, const void* data, std::size_t bytes);
    /// The vertex array's attributes, on the buffers as they are now.
    void bind();

    Buffer vertices_, indices_;
    GpuVertexArray array_;
    GpuBuffer staging_;
    std::byte* staged_ = nullptr;  ///< the mapped buffer's memory, which goes with it (none: sent)
    std::size_t staging_part_ = 0;  ///< bytes of it for each frame
    std::array<Frame, kFrames> frames_{};
    std::size_t frame_ = 0;  ///< of frames_, the one under way
    // The list: its draws and chunks, and the buffers they are sent to.
    std::vector<DrawCommand> commands_;
    std::vector<Chunk> chunks_;
    GpuBuffer list_commands_, list_chunks_;
};

}  // namespace sphorex::viewer
