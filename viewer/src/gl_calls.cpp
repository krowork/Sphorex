// On its own: the headers of OpenGL (and, on Windows, of the system) clash
// with raylib's names.
#include "gl_calls.hpp"

#include <cstddef>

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
constexpr unsigned int kArrayBuffer = 0x8892;      // GL_ARRAY_BUFFER
constexpr unsigned int kMapWrite = 0x0002;         // GL_MAP_WRITE_BIT
constexpr unsigned int kMapInvalidate = 0x0008;    // GL_MAP_INVALIDATE_BUFFER_BIT
constexpr unsigned int kTexture3D = 0x806F;        // GL_TEXTURE_3D
constexpr unsigned int kWrapR = 0x8072;            // GL_TEXTURE_WRAP_R
constexpr unsigned int kClampToEdge = 0x812F;      // GL_CLAMP_TO_EDGE
constexpr unsigned int kRG = 0x8227;               // GL_RG
constexpr int kRG8 = 0x822B;                       // GL_RG8
constexpr int kRGBA8 = 0x8058;                     // GL_RGBA8
constexpr unsigned int kTexture0 = 0x84C0;         // GL_TEXTURE0

#if defined(_WIN32)
// The system's library only has OpenGL 1.1: the driver gives the rest.
using GenRenderbuffers = void(APIENTRY*)(int, unsigned int*);
using BindRenderbuffer = void(APIENTRY*)(unsigned int, unsigned int);
using DeleteRenderbuffers = void(APIENTRY*)(int, const unsigned int*);
using StorageMultisample = void(APIENTRY*)(unsigned int, int, unsigned int, int, int);
using BindBuffer = void(APIENTRY*)(unsigned int, unsigned int);
using MapBufferRange = void*(APIENTRY*)(unsigned int, std::ptrdiff_t, std::ptrdiff_t, unsigned int);
using UnmapBuffer = unsigned char(APIENTRY*)(unsigned int);
using TexImage3D = void(APIENTRY*)(unsigned int, int, int, int, int, int, int, unsigned int, unsigned int, const void*);
using TexSubImage3D = void(APIENTRY*)(unsigned int, int, int, int, int, int, int, int, unsigned int, unsigned int,
                                      const void*);
using ActiveTexture = void(APIENTRY*)(unsigned int);

template <class Function>
Function driver_function(const char* name) {
    return reinterpret_cast<Function>(reinterpret_cast<void*>(wglGetProcAddress(name)));
}
#endif

}  // namespace

const char* gpu_name() {
    const auto* name = glGetString(GL_RENDERER);
    return name != nullptr ? reinterpret_cast<const char*>(name) : "unknown";
}

void draw_line_array(int first, int count) { glDrawArrays(GL_LINES, first, count); }

void draw_triangles(std::size_t first, int count) {
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT,
                   reinterpret_cast<const void*>(first * sizeof(unsigned int)));  // an offset in the buffer
}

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

void* map_buffer(unsigned int buffer, std::size_t bytes) {
#if defined(_WIN32)
    const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    const auto glMapBufferRange = driver_function<MapBufferRange>("glMapBufferRange");
    if (!glBindBuffer || !glMapBufferRange) return nullptr;
#endif
    glBindBuffer(kArrayBuffer, buffer);
    void* memory = glMapBufferRange(kArrayBuffer, 0, static_cast<std::ptrdiff_t>(bytes), kMapWrite | kMapInvalidate);
    glBindBuffer(kArrayBuffer, 0);
    return memory;
}

bool unmap_buffer(unsigned int buffer) {
#if defined(_WIN32)
    const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    const auto glUnmapBuffer = driver_function<UnmapBuffer>("glUnmapBuffer");
    if (!glBindBuffer || !glUnmapBuffer) return false;
#endif
    glBindBuffer(kArrayBuffer, buffer);
    const bool whole = glUnmapBuffer(kArrayBuffer) != 0;
    glBindBuffer(kArrayBuffer, 0);
    return whole;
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

unsigned int load_byte_texture(int bytes, int width, int height, int depth) {
#if defined(_WIN32)
    const auto glTexImage3D = driver_function<TexImage3D>("glTexImage3D");
    if (!glTexImage3D) return 0;
#endif
    const unsigned int target = depth > 0 ? kTexture3D : GL_TEXTURE_2D;
    unsigned int id = 0;
    glGenTextures(1, &id);
    glBindTexture(target, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const int inside = bytes == 4 ? kRGBA8 : kRG8;
    const unsigned int given = bytes == 4 ? GL_RGBA : kRG;
    if (depth > 0) {
        glTexImage3D(target, 0, inside, width, height, depth, 0, given, GL_UNSIGNED_BYTE, nullptr);
    } else {
        glTexImage2D(target, 0, inside, width, height, 0, given, GL_UNSIGNED_BYTE, nullptr);
    }
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, static_cast<int>(kClampToEdge));
    glTexParameteri(target, GL_TEXTURE_WRAP_T, static_cast<int>(kClampToEdge));
    if (depth > 0) glTexParameteri(target, kWrapR, static_cast<int>(kClampToEdge));
    glBindTexture(target, 0);
    return id;
}

void write_byte_texture(unsigned int texture, int bytes, bool three_d, int x, int y, int z, int width, int height,
                        int depth, const void* data) {
#if defined(_WIN32)
    const auto glTexSubImage3D = driver_function<TexSubImage3D>("glTexSubImage3D");
    if (!glTexSubImage3D) return;
#endif
    const unsigned int target = three_d ? kTexture3D : GL_TEXTURE_2D;
    glBindTexture(target, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const unsigned int given = bytes == 4 ? GL_RGBA : kRG;
    if (three_d) {
        glTexSubImage3D(target, 0, x, y, z, width, height, depth, given, GL_UNSIGNED_BYTE, data);
    } else {
        glTexSubImage2D(target, 0, x, y, width, height, given, GL_UNSIGNED_BYTE, data);
    }
    glBindTexture(target, 0);
}

void bind_texture(int slot, unsigned int texture, bool three_d) {
#if defined(_WIN32)
    const auto glActiveTexture = driver_function<ActiveTexture>("glActiveTexture");
    if (!glActiveTexture) return;
#endif
    glActiveTexture(kTexture0 + static_cast<unsigned int>(slot));
    glBindTexture(three_d ? kTexture3D : GL_TEXTURE_2D, texture);
    glActiveTexture(kTexture0);
}

void unload_texture(unsigned int texture) {
    if (texture != 0) glDeleteTextures(1, &texture);
}

}  // namespace sphorex::viewer
