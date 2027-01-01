// Sphorex Viewer — the few OpenGL calls that raylib does not offer.
#pragma once

#include <cstddef>
#include <span>

namespace sphorex::viewer {

/// The name of the GPU the window draws on, as its driver gives it.
[[nodiscard]] const char* gpu_name();

/// Draws vertices [first, first + count) of the bound vertex array as separate
/// segments (rlDrawVertexArray() only draws triangles).
void draw_line_array(int first, int count);
/// Draws `count` indices from index `first` of the bound vertex array's
/// buffer of 32-bit indices as triangles (rlgl's take 16 bits), each index
/// counted from vertex `base` of its buffer.
void draw_triangles(std::size_t first, int count, int base = 0);
/// The most ranges draw_triangle_ranges() draws.
inline constexpr std::size_t kMostRanges = 16;
/// Draws the ranges [firsts[i], firsts[i] + counts[i]) of indices so, in one
/// call (as many as each other).
void draw_triangle_ranges(std::span<const std::size_t> firsts, std::span<const int> counts, int base = 0);

/// Can the GPU draw lists of ranges held in a buffer of its own
/// (draw_triangle_list(): OpenGL 4.3, or ARB_multi_draw_indirect and
/// ARB_base_instance)?
[[nodiscard]] bool can_draw_lists();
/// One draw of such a list: as glDrawElementsInstancedBaseVertexBaseInstance()
/// takes it (once: instances = 1); `instance` picks what its attributes of
/// divisor 1 read.
struct DrawCommand {
    unsigned int count = 0, instances = 1, first = 0;
    int base = 0;
    unsigned int instance = 0;
};
/// Draws, in one call, the `count` draws of the bound vertex array's 32-bit
/// indices that a buffer holds (DrawCommand, from its start).
void draw_triangle_list(unsigned int commands, std::size_t count);

/// Has what is drawn next cut where the vertex shader's gl_ClipDistance (the
/// first six) are under 0, or no longer.
void cut_by_distances(bool on);

enum class RenderbufferFormat { Color, Depth };
/// Storage for a framebuffer with this many samples per pixel (0: a plain one).
/// Returns 0 if it cannot be had.
[[nodiscard]] unsigned int load_renderbuffer(int width, int height, int samples, RenderbufferFormat format);
void unload_renderbuffer(unsigned int id);

/// The memory of a vertex buffer of at least `bytes`, to be written whole
/// (what it held is lost), from any thread, until unmap_buffer(); nullptr if
/// it cannot be had.
[[nodiscard]] void* map_buffer(unsigned int buffer, std::size_t bytes);
/// Gives it back to the GPU. False if what was written was lost meanwhile (as
/// when the screen mode changes), and must be written again.
[[nodiscard]] bool unmap_buffer(unsigned int buffer);

/// A buffer of the GPU of `bytes`, which only the GPU reads, written by
/// write_buffer() and copy_buffer(); 0 if it cannot be had.
[[nodiscard]] unsigned int make_buffer(std::size_t bytes);
void delete_buffer(unsigned int buffer);
/// What the buffer holds becomes `bytes` of `data` (the old memory is let go
/// once the GPU is done with it, as the driver sees fit).
void send_buffer(unsigned int buffer, const void* data, std::size_t bytes);
void write_buffer(unsigned int buffer, std::size_t offset, const void* data, std::size_t bytes);
/// Copies on the GPU, in the order of the other commands.
void copy_buffer(unsigned int from, std::size_t from_offset, unsigned int to, std::size_t to_offset,
                 std::size_t bytes);
/// A buffer of `bytes` whose memory stays written to from here, each write
/// seen by the commands given after it (OpenGL 4.4 or ARB_buffer_storage);
/// its memory, or nullptr if the driver has none such (`*buffer` is then 0).
[[nodiscard]] void* make_mapped_buffer(std::size_t bytes, unsigned int* buffer);

/// A point in the commands given so far: passed() once the GPU has done all
/// those before it.
using Fence = void*;
[[nodiscard]] Fence make_fence();
/// Has the GPU reached it? `wait`: waits until it has.
[[nodiscard]] bool passed(Fence fence, bool wait);
void delete_fence(Fence fence);

/// Times how long the GPU takes for the commands given between begin() and
/// end(), read some frames later, as it is done with them (no waiting).
class GpuTimer {
public:
    GpuTimer() = default;
    ~GpuTimer();
    GpuTimer(const GpuTimer&) = delete;
    GpuTimer& operator=(const GpuTimer&) = delete;
    void begin();
    void end();
    /// Milliseconds of the GPU timed so far, and how many times.
    [[nodiscard]] double total_ms() const noexcept { return total_ms_; }
    [[nodiscard]] std::size_t count() const noexcept { return count_; }

private:
    static constexpr std::size_t kQueries = 4;
    unsigned int queries_[kQueries]{};
    bool pending_[kQueries]{};
    std::size_t next_ = 0;
    bool timing_ = false;  ///< between begin() and end()
    double total_ms_ = 0.0;
    std::size_t count_ = 0;
};

/// Makes a texture of depths one for a sampler2DShadow, which tells how much
/// of what is around a point is farther than a depth.
void compare_depths(unsigned int texture);
/// Deletes a framebuffer alone (rlUnloadFramebuffer() deletes its depths too).
void delete_framebuffer(unsigned int framebuffer);
/// Leaves the bound framebuffer without colours, only with depths.
void draw_only_depths();

/// Binds it to a texture slot (0 to unbind what is there).
void bind_texture(int slot, unsigned int texture, bool three_d);

/// `layers` textures of size × size texels of 4 bytes, one after another, as
/// one array (a sampler2DArray): they repeat, with mipmaps, and stay sharp
/// seen aslant where the driver can. 0 if it cannot be had.
[[nodiscard]] unsigned int load_texture_array(int size, int layers, const void* texels);
/// A 3D texture of size^3 texels of a byte, which repeats, blended between them,
/// for bind_texture(). 0 if it cannot be had.
[[nodiscard]] unsigned int load_volume(int size, const void* texels);
/// Binds one to a texture slot (0 to unbind what is there).
void bind_texture_array(int slot, unsigned int texture);

}  // namespace sphorex::viewer
