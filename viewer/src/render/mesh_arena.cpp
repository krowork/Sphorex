#include "render/mesh_arena.hpp"

#include <raylib.h>
#include <rlgl.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace sphorex::viewer {

namespace {

constexpr int kByte = 0x1400;  // GL_BYTE, which rlgl does not name
/// The buffers at first, and the least they grow by: some 8 million
/// vertices and 24 million indices (the chunks kept are some 400 MB).
constexpr std::size_t kFirstVertices = std::size_t{8} << 20;
constexpr std::size_t kFirstIndices = std::size_t{24} << 20;
/// The mapped buffer: a frame stages up to a third of it, the rest is sent.
constexpr std::size_t kStagingBytes = std::size_t{48} << 20;
/// Where shaders/deep.vert takes a chunk's offset and its cells in a list
/// (past those raylib's shaders give a meaning to).
constexpr unsigned int kChunkOffset = 13, kChunkCells = 14;
/// And where it is cut: four normals, how far the eye is, and the heights.
constexpr unsigned int kChunkCut = 7;
/// And its grid of cells. Nothing here is drawn as a raylib's Mesh, whose second
/// texture coordinates and indices these are.
constexpr unsigned int kChunkAcross = 5, kChunkAlong = 6, kChunkFold = 15;

}  // namespace

void MeshArena::start() {
    vertices_.unit = sizeof(ChunkVertex);
    indices_.unit = sizeof(std::uint32_t);
    vertices_.id = GpuBuffer(make_buffer(kFirstVertices * vertices_.unit));
    indices_.id = GpuBuffer(make_buffer(kFirstIndices * indices_.unit));
    vertices_.ranges.grow(kFirstVertices);
    indices_.ranges.grow(kFirstIndices);
    unsigned int staging = 0;
    staged_ = static_cast<std::byte*>(make_mapped_buffer(kStagingBytes, &staging));
    staging_ = GpuBuffer(staging);
    staging_part_ = kStagingBytes / kFrames;
    if (can_draw_lists()) {
        list_commands_ = GpuBuffer(make_buffer(sizeof(DrawCommand)));
        list_chunks_ = GpuBuffer(make_buffer(sizeof(Chunk)));
        if (list_commands_ == 0 || list_chunks_ == 0) {
            list_commands_ = {};
            list_chunks_ = {};
        }
    }
    array_ = GpuVertexArray(rlLoadVertexArray());
    bind();
    if (lists()) TraceLog(LOG_INFO, "Sphorex: the chunks' meshes are drawn in lists");
    if (staged_ == nullptr) TraceLog(LOG_INFO, "Sphorex: the chunks' meshes are sent unstaged (no buffer storage)");
}

void MeshArena::bind() {
    constexpr int stride = sizeof(ChunkVertex);
    rlEnableVertexArray(array_);
    rlEnableVertexBuffer(vertices_.id);
    rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, 0);
    rlSetVertexAttribute(1, 3, kByte, true, stride, 12);
    rlSetVertexAttribute(2, 1, RL_UNSIGNED_BYTE, false, stride, 15);
    for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
    if (lists()) {
        // A row of chunks_ for each instance: each draw of the list picks its own.
        constexpr int row = sizeof(Chunk);
        rlEnableVertexBuffer(list_chunks_);
        rlSetVertexAttribute(kChunkOffset, 3, RL_FLOAT, false, row, static_cast<int>(offsetof(Chunk, offset)));
        rlSetVertexAttribute(kChunkCells, 2, RL_FLOAT, false, row, static_cast<int>(offsetof(Chunk, cell_m)));
        rlSetVertexAttribute(kChunkAcross, 4, RL_FLOAT, false, row, static_cast<int>(offsetof(Chunk, across)));
        rlSetVertexAttribute(kChunkAlong, 4, RL_FLOAT, false, row, static_cast<int>(offsetof(Chunk, along)));
        rlSetVertexAttribute(kChunkFold, 4, RL_FLOAT, false, row, static_cast<int>(offsetof(Chunk, fold)));
        constexpr int cut = static_cast<int>(offsetof(Chunk, cut));
        constexpr int three = 3 * sizeof(float);
        for (int i = 0; i < 4; ++i) {
            rlSetVertexAttribute(kChunkCut + static_cast<unsigned int>(i), 3, RL_FLOAT, false, row, cut + i * three);
        }
        rlSetVertexAttribute(kChunkCut + 4, 4, RL_FLOAT, false, row, cut + 4 * three);
        rlSetVertexAttribute(kChunkCut + 5, 2, RL_FLOAT, false, row,
                             cut + 4 * three + static_cast<int>(4 * sizeof(float)));
        for (const unsigned int location : {kChunkCut, kChunkCut + 1, kChunkCut + 2, kChunkCut + 3, kChunkCut + 4,
                                            kChunkCut + 5, kChunkOffset, kChunkCells, kChunkAcross, kChunkAlong, kChunkFold}) {
            rlSetVertexAttributeDivisor(location, 1);
            rlEnableVertexAttribute(location);
        }
    }
    rlEnableVertexBufferElement(indices_.id);
    rlDisableVertexArray();
    rlDisableVertexBuffer();
}

MeshArena::Place MeshArena::put(const ChunkMesh& mesh) {
    if (array_ == 0) start();
    Place place;
    place.vertices = mesh.vertices.size();
    place.indices = mesh.opaque.size() + mesh.translucent.size();
    if (place.vertices == 0 || place.indices == 0) return place;
    place.vertex = take(vertices_, place.vertices);
    place.index = take(indices_, place.indices);
    write(vertices_, place.vertex * vertices_.unit, mesh.vertices.data(), place.vertices * vertices_.unit);
    const std::size_t opaque = mesh.opaque.size() * indices_.unit;
    if (opaque > 0) write(indices_, place.index * indices_.unit, mesh.opaque.data(), opaque);
    if (!mesh.translucent.empty()) {
        write(indices_, place.index * indices_.unit + opaque, mesh.translucent.data(),
              mesh.translucent.size() * indices_.unit);
    }
    return place;
}

void MeshArena::free(const Place& place) {
    if (place.vertices == 0 || place.indices == 0) return;
    frames_[frame_].freed.push_back(place);
}

void MeshArena::end_frame() {
    if (array_ == 0) return;
    frames_[frame_].fence = GpuFence(make_fence());
    frame_ = (frame_ + 1) % kFrames;
    // The frame whose part of the staging and whose ranges given back are
    // now this one's: done by the GPU (or waited for, if it is that far
    // behind, which the swaps of the frames seldom let it be).
    Frame& next = frames_[frame_];
    if (next.fence != nullptr) {
        (void)passed(next.fence, true);
        next.fence = {};
    }
    for (const Place& place : next.freed) {
        vertices_.ranges.free(place.vertex, place.vertices);
        indices_.ranges.free(place.index, place.indices);
    }
    next.freed.clear();
    next.staged = 0;
}

void MeshArena::add_chunk(const Chunk& chunk) { chunks_.push_back(chunk); }

void MeshArena::add_range(const Place& place, std::size_t first, int count) {
    if (count <= 0) return;
    commands_.push_back({.count = static_cast<unsigned int>(count),
                         .first = static_cast<unsigned int>(place.index + first),
                         .base = static_cast<int>(place.vertex),
                         .instance = static_cast<unsigned int>(chunks_.size() - 1)});
}

void MeshArena::draw_list() {
    if (!commands_.empty()) {
        send_buffer(list_chunks_, chunks_.data(), chunks_.size() * sizeof(Chunk));
        send_buffer(list_commands_, commands_.data(), commands_.size() * sizeof(DrawCommand));
        draw_triangle_list(list_commands_, commands_.size());
    }
    commands_.clear();
    chunks_.clear();
}

std::size_t MeshArena::bytes() const noexcept {
    return vertices_.ranges.capacity() * vertices_.unit + indices_.ranges.capacity() * indices_.unit;
}

std::size_t MeshArena::take(Buffer& buffer, std::size_t count) {
    if (const auto first = buffer.ranges.allocate(count)) return *first;
    grow(buffer, std::max(buffer.ranges.capacity() / 2, count));
    return *buffer.ranges.allocate(count);
}

void MeshArena::grow(Buffer& buffer, std::size_t units) {
    // A larger buffer, what the old one held copied to it by the GPU; the old
    // one goes once the GPU is done with it (as OpenGL deletes).
    const std::size_t old_units = buffer.ranges.capacity();
    GpuBuffer larger(make_buffer((old_units + units) * buffer.unit));
    copy_buffer(buffer.id, 0, larger, 0, old_units * buffer.unit);
    buffer.id = std::move(larger);
    buffer.ranges.grow(old_units + units);
    bind();
    TraceLog(LOG_INFO, "Sphorex: the chunks' meshes' buffers take %zu MB", bytes() >> 20);
}

void MeshArena::write(const Buffer& buffer, std::size_t offset, const void* data, std::size_t bytes) {
    Frame& frame = frames_[frame_];
    // Copies start at multiples of 16 bytes in the staging, as some drivers
    // copy faster.
    const std::size_t at = (frame.staged + 15) & ~std::size_t{15};
    if (staged_ != nullptr && at + bytes <= staging_part_) {
        const std::size_t from = frame_ * staging_part_ + at;
        std::memcpy(staged_ + from, data, bytes);
        copy_buffer(staging_, from, buffer.id, offset, bytes);
        frame.staged = at + bytes;
        return;
    }
    write_buffer(buffer.id, offset, data, bytes);
}

}  // namespace sphorex::viewer
