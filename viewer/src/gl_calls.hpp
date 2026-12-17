// Sphorex Viewer — the few OpenGL calls that raylib does not offer.
#pragma once

#include <cstddef>

namespace sphorex::viewer {

/// The name of the GPU the window draws on, as its driver gives it.
[[nodiscard]] const char* gpu_name();

/// Draws vertices [first, first + count) of the bound vertex array as separate
/// segments (rlDrawVertexArray() only draws triangles).
void draw_line_array(int first, int count);
/// Draws `count` indices from index `first` of the bound vertex array's
/// buffer of 32-bit indices as triangles (rlgl's take 16 bits).
void draw_triangles(std::size_t first, int count);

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

/// Makes a texture of depths one for a sampler2DShadow, which tells how much
/// of what is around a point is farther than a depth.
void compare_depths(unsigned int texture);
/// Leaves the bound framebuffer without colours, only with depths.
void draw_only_depths();

/// A texture of `bytes` (2 or 4) bytes a texel, read as as many numbers
/// from 0 to 1, each texel on its own (no blending between them), in 3D if
/// `depth` > 0 and in 2D otherwise. Returns 0 if it cannot be had.
[[nodiscard]] unsigned int load_byte_texture(int bytes, int width, int height, int depth);
/// Writes a box of its texels (`data`: x the fastest, then y, then z).
void write_byte_texture(unsigned int texture, int bytes, bool three_d, int x, int y, int z, int width, int height,
                        int depth, const void* data);
/// Binds it to a texture slot (0 to unbind what is there).
void bind_texture(int slot, unsigned int texture, bool three_d);
void unload_texture(unsigned int texture);

}  // namespace sphorex::viewer
