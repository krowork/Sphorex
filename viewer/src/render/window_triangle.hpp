// Sphorex Viewer — the triangle over the whole window that the background, the
// shafts of light and the blur are drawn as.
#pragma once

#include "render/gpu_object.hpp"

#include <rlgl.h>

namespace sphorex::viewer {

/// Its corners are the vertex program's own (shaders/deep_sky.vert): it has a
/// vertex array, which OpenGL asks for, without vertices.
class WindowTriangle {
public:
    WindowTriangle() : array_(rlLoadVertexArray()) {}

    /// Draws it with the program in use, over the whole viewport.
    void draw() const {
        rlEnableVertexArray(array_);
        rlDrawVertexArray(0, 3);
        rlDisableVertexArray();
    }

private:
    GpuVertexArray array_;
};

}  // namespace sphorex::viewer
