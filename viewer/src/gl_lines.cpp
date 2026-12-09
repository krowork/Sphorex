// On its own: the headers of OpenGL (and, on Windows, of the system) clash
// with raylib's names.
#include "gl_lines.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

namespace sphorex::viewer {

void draw_line_array(int vertex_count) { glDrawArrays(GL_LINES, 0, vertex_count); }

}  // namespace sphorex::viewer
