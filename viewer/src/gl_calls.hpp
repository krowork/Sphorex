// Sphorex Viewer — the few OpenGL calls that raylib does not offer.
#pragma once

namespace sphorex::viewer {

/// Draws vertices [first, first + count) of the bound vertex array as separate
/// segments (rlDrawVertexArray() only draws triangles).
void draw_line_array(int first, int count);

enum class RenderbufferFormat { Color, Depth };
/// Storage for a framebuffer with this many samples per pixel (0: a plain one).
/// Returns 0 if it cannot be had.
[[nodiscard]] unsigned int load_renderbuffer(int width, int height, int samples, RenderbufferFormat format);
void unload_renderbuffer(unsigned int id);

/// Makes a texture of depths one for a sampler2DShadow, which tells how much
/// of what is around a point is farther than a depth.
void compare_depths(unsigned int texture);
/// Leaves the bound framebuffer without colours, only with depths.
void draw_only_depths();

}  // namespace sphorex::viewer
