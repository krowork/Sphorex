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
#pragma once

#include "gl_calls.hpp"
#include "range_allocator.hpp"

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
    ~MeshArena();
    MeshArena(const MeshArena&) = delete;
    MeshArena& operator=(const MeshArena&) = delete;

    /// Sends a mesh with faces: its vertices, then its opaque faces' indices
    /// and its translucent ones'.
    [[nodiscard]] Place put(const ChunkMesh& mesh);
    /// Gives its place back (once the GPU no longer draws it).
    void free(const Place& place);
    /// After the commands of a frame (before those of the next).
    void end_frame();

    /// The vertex array over the buffers (0 before the first mesh).
    [[nodiscard]] unsigned int array() const noexcept { return array_; }
    /// Bytes of the GPU the buffers take.
    [[nodiscard]] std::size_t bytes() const noexcept;

private:
    static constexpr std::size_t kFrames = 3;
    struct Frame {
        Fence fence = nullptr;
        std::vector<Place> freed;  ///< given back in it
        std::size_t staged = 0;    ///< bytes of its part of the mapped buffer used
    };
    /// A buffer of units of `unit` bytes and the ranges of it handed out.
    struct Buffer {
        unsigned int id = 0;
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
    unsigned int array_ = 0;
    unsigned int staging_ = 0;
    std::byte* staged_ = nullptr;  ///< the mapped buffer's memory (none: sent)
    std::size_t staging_part_ = 0;  ///< bytes of it for each frame
    std::array<Frame, kFrames> frames_{};
    std::size_t frame_ = 0;  ///< of frames_, the one under way
};

}  // namespace sphorex::viewer
