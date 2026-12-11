// On its own: the headers of OpenGL (and, on Windows, of the system) clash
// with raylib's names.
#include "gl_calls.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#endif

namespace sphorex::viewer {

namespace {

// Of OpenGL 3.0, which the headers of Windows do not reach.
constexpr unsigned int kRenderbuffer = 0x8D41;  // GL_RENDERBUFFER
constexpr unsigned int kColorFormat = 0x8058;   // GL_RGBA8
constexpr unsigned int kDepthFormat = 0x81A6;   // GL_DEPTH_COMPONENT24
constexpr unsigned int kCompareMode = 0x884C;   // GL_TEXTURE_COMPARE_MODE
constexpr int kCompareToDepth = 0x884E;         // GL_COMPARE_REF_TO_TEXTURE
constexpr unsigned int kCompareFunction = 0x884D;  // GL_TEXTURE_COMPARE_FUNC

#if defined(_WIN32)
// The system's library only has OpenGL 1.1: the driver gives the rest.
using GenRenderbuffers = void(APIENTRY*)(int, unsigned int*);
using BindRenderbuffer = void(APIENTRY*)(unsigned int, unsigned int);
using DeleteRenderbuffers = void(APIENTRY*)(int, const unsigned int*);
using StorageMultisample = void(APIENTRY*)(unsigned int, int, unsigned int, int, int);

template <class Function>
Function driver_function(const char* name) {
    return reinterpret_cast<Function>(reinterpret_cast<void*>(wglGetProcAddress(name)));
}
#endif

}  // namespace

void draw_line_array(int first, int count) { glDrawArrays(GL_LINES, first, count); }

unsigned int load_renderbuffer(int width, int height, int samples, RenderbufferFormat format) {
#if defined(_WIN32)
    const auto glGenRenderbuffers = driver_function<GenRenderbuffers>("glGenRenderbuffers");
    const auto glBindRenderbuffer = driver_function<BindRenderbuffer>("glBindRenderbuffer");
    const auto glRenderbufferStorageMultisample =
        driver_function<StorageMultisample>("glRenderbufferStorageMultisample");
    if (!glGenRenderbuffers || !glBindRenderbuffer || !glRenderbufferStorageMultisample) return 0;
#endif
    unsigned int id = 0;
    glGenRenderbuffers(1, &id);
    glBindRenderbuffer(kRenderbuffer, id);
    glRenderbufferStorageMultisample(kRenderbuffer, samples,
                                     format == RenderbufferFormat::Color ? kColorFormat : kDepthFormat, width, height);
    glBindRenderbuffer(kRenderbuffer, 0);
    return id;
}

void unload_renderbuffer(unsigned int id) {
    if (id == 0) return;
#if defined(_WIN32)
    const auto glDeleteRenderbuffers = driver_function<DeleteRenderbuffers>("glDeleteRenderbuffers");
    if (!glDeleteRenderbuffers) return;
#endif
    glDeleteRenderbuffers(1, &id);
}

void compare_depths(unsigned int texture) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, kCompareMode, kCompareToDepth);
    glTexParameteri(GL_TEXTURE_2D, kCompareFunction, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void draw_only_depths() {
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
}

}  // namespace sphorex::viewer
