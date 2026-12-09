// Sphorex Viewer — the one OpenGL call that raylib does not offer.
#pragma once

namespace sphorex::viewer {

/// Draws `vertex_count` vertices of the bound vertex array as separate
/// segments (rlDrawVertexArray() only draws triangles).
void draw_line_array(int vertex_count);

}  // namespace sphorex::viewer
