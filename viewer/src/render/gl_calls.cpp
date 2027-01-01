// On its own: the headers of OpenGL (and, on Windows, of the system) clash
// with raylib's names.
#include "render/gl_calls.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <string_view>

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
constexpr unsigned int kClipDistance0 = 0x3000;  // GL_CLIP_DISTANCE0
constexpr unsigned int kCompareMode = 0x884C;   // GL_TEXTURE_COMPARE_MODE
constexpr int kCompareToDepth = 0x884E;         // GL_COMPARE_REF_TO_TEXTURE
constexpr unsigned int kCompareFunction = 0x884D;  // GL_TEXTURE_COMPARE_FUNC
constexpr unsigned int kArrayBuffer = 0x8892;      // GL_ARRAY_BUFFER
constexpr unsigned int kMapWrite = 0x0002;         // GL_MAP_WRITE_BIT
constexpr unsigned int kMapInvalidate = 0x0008;    // GL_MAP_INVALIDATE_BUFFER_BIT
constexpr unsigned int kTexture3D = 0x806F;        // GL_TEXTURE_3D
constexpr unsigned int kTextureArray = 0x8C1A;     // GL_TEXTURE_2D_ARRAY
constexpr unsigned int kAnisotropy = 0x84FE;       // GL_TEXTURE_MAX_ANISOTROPY
constexpr unsigned int kMostAnisotropy = 0x84FF;   // GL_MAX_TEXTURE_MAX_ANISOTROPY
constexpr unsigned int kTexture0 = 0x84C0;         // GL_TEXTURE0
constexpr unsigned int kCopyRead = 0x8F36;         // GL_COPY_READ_BUFFER
constexpr unsigned int kCopyWrite = 0x8F37;        // GL_COPY_WRITE_BUFFER
constexpr unsigned int kStaticDraw = 0x88E4;       // GL_STATIC_DRAW
constexpr unsigned int kStreamDraw = 0x88E0;       // GL_STREAM_DRAW
constexpr unsigned int kDrawIndirect = 0x8F3F;     // GL_DRAW_INDIRECT_BUFFER
constexpr unsigned int kTimeElapsed = 0x88BF;      // GL_TIME_ELAPSED
constexpr unsigned int kQueryResult = 0x8866;      // GL_QUERY_RESULT
constexpr unsigned int kQueryAvailable = 0x8867;   // GL_QUERY_RESULT_AVAILABLE
constexpr unsigned int kMapPersistent = 0x0040;    // GL_MAP_PERSISTENT_BIT
constexpr unsigned int kMapCoherent = 0x0080;      // GL_MAP_COHERENT_BIT
constexpr unsigned int kMajorVersion = 0x821B;     // GL_MAJOR_VERSION
constexpr unsigned int kMinorVersion = 0x821C;     // GL_MINOR_VERSION
constexpr unsigned int kExtensionCount = 0x821D;   // GL_NUM_EXTENSIONS
constexpr unsigned int kSyncGpuCommandsComplete = 0x9117;  // GL_SYNC_GPU_COMMANDS_COMPLETE
constexpr unsigned int kSyncFlushCommands = 0x00000001;    // GL_SYNC_FLUSH_COMMANDS_BIT
constexpr unsigned int kAlreadySignaled = 0x911A;          // GL_ALREADY_SIGNALED
constexpr unsigned int kConditionSatisfied = 0x911C;       // GL_CONDITION_SATISFIED

#if defined(_WIN32)
// The system's library only has OpenGL 1.1: the driver gives the rest.
using GenRenderbuffers = void(APIENTRY*)(int, unsigned int*);
using BindRenderbuffer = void(APIENTRY*)(unsigned int, unsigned int);
using DeleteRenderbuffers = void(APIENTRY*)(int, const unsigned int*);
using StorageMultisample = void(APIENTRY*)(unsigned int, int, unsigned int, int, int);
using BindBuffer = void(APIENTRY*)(unsigned int, unsigned int);
using MapBufferRange = void*(APIENTRY*)(unsigned int, std::ptrdiff_t, std::ptrdiff_t, unsigned int);
using UnmapBuffer = unsigned char(APIENTRY*)(unsigned int);
using ActiveTexture = void(APIENTRY*)(unsigned int);
using TexImage3D = void(APIENTRY*)(unsigned int, int, int, int, int, int, int, unsigned int, unsigned int, const void*);
using GenerateMipmap = void(APIENTRY*)(unsigned int);
using MultiDrawElements = void(APIENTRY*)(unsigned int, const int*, unsigned int, const void* const*, int);
using DrawElementsBaseVertex = void(APIENTRY*)(unsigned int, int, unsigned int, const void*, int);
using MultiDrawElementsBaseVertex = void(APIENTRY*)(unsigned int, const int*, unsigned int, const void* const*, int,
                                                    const int*);
using GenBuffers = void(APIENTRY*)(int, unsigned int*);
using DeleteFramebuffers = void(APIENTRY*)(int, const unsigned int*);
using DeleteBuffers = void(APIENTRY*)(int, const unsigned int*);
using BufferData = void(APIENTRY*)(unsigned int, std::ptrdiff_t, const void*, unsigned int);
using BufferSubData = void(APIENTRY*)(unsigned int, std::ptrdiff_t, std::ptrdiff_t, const void*);
using CopyBufferSubData = void(APIENTRY*)(unsigned int, unsigned int, std::ptrdiff_t, std::ptrdiff_t, std::ptrdiff_t);
using BufferStorage = void(APIENTRY*)(unsigned int, std::ptrdiff_t, const void*, unsigned int);
using MultiDrawElementsIndirect = void(APIENTRY*)(unsigned int, unsigned int, const void*, int, int);
using GenQueries = void(APIENTRY*)(int, unsigned int*);
using DeleteQueries = void(APIENTRY*)(int, const unsigned int*);
using BeginQuery = void(APIENTRY*)(unsigned int, unsigned int);
using EndQuery = void(APIENTRY*)(unsigned int);
using GetQueryObjectuiv = void(APIENTRY*)(unsigned int, unsigned int, unsigned int*);
using GetQueryObjectui64v = void(APIENTRY*)(unsigned int, unsigned int, unsigned long long*);
using GetStringi = const unsigned char*(APIENTRY*)(unsigned int, unsigned int);
using FenceSync = void*(APIENTRY*)(unsigned int, unsigned int);
using ClientWaitSync = unsigned int(APIENTRY*)(void*, unsigned int, unsigned long long);
using DeleteSync = void(APIENTRY*)(void*);

template <class Function>
Function driver_function(const char* name) {
    return reinterpret_cast<Function>(reinterpret_cast<void*>(wglGetProcAddress(name)));
}
#endif

#if !defined(__APPLE__)
/// Has the driver OpenGL major.minor, or else all of these extensions?
bool has(int least_major, int least_minor, std::initializer_list<std::string_view> extensions) {
#if defined(_WIN32)
    static const auto glGetStringi = driver_function<GetStringi>("glGetStringi");
    if (!glGetStringi) return false;
#endif
    int major = 0, minor = 0, count = 0;
    glGetIntegerv(kMajorVersion, &major);
    glGetIntegerv(kMinorVersion, &minor);
    if (major > least_major || (major == least_major && minor >= least_minor)) return true;
    glGetIntegerv(kExtensionCount, &count);
    std::size_t found = 0;
    for (int i = 0; i < count; ++i) {
        const auto* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<unsigned int>(i)));
        if (name != nullptr && std::find(extensions.begin(), extensions.end(), std::string_view(name)) !=
                                   extensions.end()) {
            ++found;
        }
    }
    return found == extensions.size();
}
#endif

#if defined(_WIN32)
using Sync = void*;
using Uint64 = unsigned long long;
#else
using Sync = GLsync;
using Uint64 = GLuint64;
#endif

}  // namespace

const char* gpu_name() {
    const auto* name = glGetString(GL_RENDERER);
    return name != nullptr ? reinterpret_cast<const char*>(name) : "unknown";
}

void draw_line_array(int first, int count) { glDrawArrays(GL_LINES, first, count); }

void draw_triangles(std::size_t first, int count, int base) {
    // An offset in the buffer.
    const auto* offset = reinterpret_cast<const void*>(first * sizeof(unsigned int));
    if (base == 0) {
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, offset);
        return;
    }
#if defined(_WIN32)
    static const auto glDrawElementsBaseVertex = driver_function<DrawElementsBaseVertex>("glDrawElementsBaseVertex");
#endif
    glDrawElementsBaseVertex(GL_TRIANGLES, count, GL_UNSIGNED_INT, offset, base);
}

void draw_triangle_ranges(std::span<const std::size_t> firsts, std::span<const int> counts, int base) {
#if defined(_WIN32)
    static const auto glMultiDrawElements = driver_function<MultiDrawElements>("glMultiDrawElements");
    static const auto glMultiDrawElementsBaseVertex =
        driver_function<MultiDrawElementsBaseVertex>("glMultiDrawElementsBaseVertex");
    if (!glMultiDrawElements || !glMultiDrawElementsBaseVertex) {
        for (std::size_t i = 0; i < firsts.size(); ++i) draw_triangles(firsts[i], counts[i], base);
        return;
    }
#endif
    // Offsets in the buffer, as glDrawElements() takes them.
    std::array<const void*, kMostRanges> offsets{};
    const std::size_t n = std::min(firsts.size(), offsets.size());
    for (std::size_t i = 0; i < n; ++i) {
        offsets[i] = reinterpret_cast<const void*>(firsts[i] * sizeof(unsigned int));
    }
    if (base == 0) {
        glMultiDrawElements(GL_TRIANGLES, counts.data(), GL_UNSIGNED_INT, offsets.data(), static_cast<int>(n));
        return;
    }
    std::array<int, kMostRanges> bases{};
    bases.fill(base);
    glMultiDrawElementsBaseVertex(GL_TRIANGLES, counts.data(), GL_UNSIGNED_INT, offsets.data(), static_cast<int>(n),
                                  bases.data());
}

bool can_draw_lists() {
#if defined(__APPLE__)
    return false;  // OpenGL 4.1 at most
#else
#if defined(_WIN32)
    if (!driver_function<MultiDrawElementsIndirect>("glMultiDrawElementsIndirect")) return false;
#endif
    return has(4, 3, {"GL_ARB_multi_draw_indirect", "GL_ARB_base_instance", "GL_ARB_draw_indirect"});
#endif
}

void draw_triangle_list(unsigned int commands, std::size_t count) {
#if defined(__APPLE__)
    (void)commands;
    (void)count;
#else
#if defined(_WIN32)
    static const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    static const auto glMultiDrawElementsIndirect =
        driver_function<MultiDrawElementsIndirect>("glMultiDrawElementsIndirect");
    if (!glBindBuffer || !glMultiDrawElementsIndirect) return;
#endif
    static_assert(sizeof(DrawCommand) == 20);
    glBindBuffer(kDrawIndirect, commands);
    glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr, static_cast<int>(count), 0);
    glBindBuffer(kDrawIndirect, 0);
#endif
}

void send_buffer(unsigned int buffer, const void* data, std::size_t bytes) {
#if defined(_WIN32)
    static const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    static const auto glBufferData = driver_function<BufferData>("glBufferData");
    if (!glBindBuffer || !glBufferData) return;
#endif
    glBindBuffer(kCopyWrite, buffer);
    glBufferData(kCopyWrite, static_cast<std::ptrdiff_t>(bytes), data, kStreamDraw);
    glBindBuffer(kCopyWrite, 0);
}

unsigned int make_buffer(std::size_t bytes) {
#if defined(_WIN32)
    static const auto glGenBuffers = driver_function<GenBuffers>("glGenBuffers");
    static const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    static const auto glBufferData = driver_function<BufferData>("glBufferData");
    if (!glGenBuffers || !glBindBuffer || !glBufferData) return 0;
#endif
    unsigned int buffer = 0;
    glGenBuffers(1, &buffer);
    glBindBuffer(kCopyWrite, buffer);
    glBufferData(kCopyWrite, static_cast<std::ptrdiff_t>(bytes), nullptr, kStaticDraw);
    glBindBuffer(kCopyWrite, 0);
    return buffer;
}

void delete_buffer(unsigned int buffer) {
    if (buffer == 0) return;
#if defined(_WIN32)
    static const auto glDeleteBuffers = driver_function<DeleteBuffers>("glDeleteBuffers");
    if (!glDeleteBuffers) return;
#endif
    glDeleteBuffers(1, &buffer);
}

void write_buffer(unsigned int buffer, std::size_t offset, const void* data, std::size_t bytes) {
#if defined(_WIN32)
    static const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    static const auto glBufferSubData = driver_function<BufferSubData>("glBufferSubData");
    if (!glBindBuffer || !glBufferSubData) return;
#endif
    glBindBuffer(kCopyWrite, buffer);
    glBufferSubData(kCopyWrite, static_cast<std::ptrdiff_t>(offset), static_cast<std::ptrdiff_t>(bytes), data);
    glBindBuffer(kCopyWrite, 0);
}

void copy_buffer(unsigned int from, std::size_t from_offset, unsigned int to, std::size_t to_offset,
                 std::size_t bytes) {
#if defined(_WIN32)
    static const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    static const auto glCopyBufferSubData = driver_function<CopyBufferSubData>("glCopyBufferSubData");
    if (!glBindBuffer || !glCopyBufferSubData) return;
#endif
    glBindBuffer(kCopyRead, from);
    glBindBuffer(kCopyWrite, to);
    glCopyBufferSubData(kCopyRead, kCopyWrite, static_cast<std::ptrdiff_t>(from_offset),
                        static_cast<std::ptrdiff_t>(to_offset), static_cast<std::ptrdiff_t>(bytes));
    glBindBuffer(kCopyRead, 0);
    glBindBuffer(kCopyWrite, 0);
}

void* make_mapped_buffer(std::size_t bytes, unsigned int* buffer) {
    *buffer = 0;
#if defined(__APPLE__)
    (void)bytes;
    return nullptr;  // OpenGL 4.1 at most
#else
#if defined(_WIN32)
    static const auto glGenBuffers = driver_function<GenBuffers>("glGenBuffers");
    static const auto glBindBuffer = driver_function<BindBuffer>("glBindBuffer");
    static const auto glMapBufferRange = driver_function<MapBufferRange>("glMapBufferRange");
    static const auto glBufferStorage = driver_function<BufferStorage>("glBufferStorage");
    if (!glGenBuffers || !glBindBuffer || !glMapBufferRange || !glBufferStorage) return nullptr;
#endif
    const bool storage = has(4, 4, {"GL_ARB_buffer_storage"});
    if (!storage) return nullptr;
    const unsigned int flags = kMapWrite | kMapPersistent | kMapCoherent;
    glGenBuffers(1, buffer);
    glBindBuffer(kCopyRead, *buffer);
    glBufferStorage(kCopyRead, static_cast<std::ptrdiff_t>(bytes), nullptr, flags);
    void* memory = glMapBufferRange(kCopyRead, 0, static_cast<std::ptrdiff_t>(bytes), flags);
    glBindBuffer(kCopyRead, 0);
    if (memory == nullptr) {
        delete_buffer(*buffer);
        *buffer = 0;
    }
    return memory;
#endif
}

Fence make_fence() {
#if defined(_WIN32)
    static const auto glFenceSync = driver_function<FenceSync>("glFenceSync");
    if (!glFenceSync) return nullptr;
#endif
    return glFenceSync(kSyncGpuCommandsComplete, 0);
}

bool passed(Fence fence, bool wait) {
    if (fence == nullptr) return true;
#if defined(_WIN32)
    static const auto glClientWaitSync = driver_function<ClientWaitSync>("glClientWaitSync");
    if (!glClientWaitSync) return true;
#endif
    // A second at most: past it the GPU is taken to be lost, not busy.
    const unsigned long long timeout = wait ? 1'000'000'000ull : 0ull;
    const unsigned int status = glClientWaitSync(static_cast<Sync>(fence), kSyncFlushCommands, timeout);
    return status == kAlreadySignaled || status == kConditionSatisfied;
}

void delete_fence(Fence fence) {
    if (fence == nullptr) return;
#if defined(_WIN32)
    static const auto glDeleteSync = driver_function<DeleteSync>("glDeleteSync");
    if (!glDeleteSync) return;
#endif
    glDeleteSync(static_cast<Sync>(fence));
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

GpuTimer::~GpuTimer() {
    if (queries_[0] == 0) return;
#if defined(_WIN32)
    static const auto glDeleteQueries = driver_function<DeleteQueries>("glDeleteQueries");
    if (!glDeleteQueries) return;
#endif
    glDeleteQueries(static_cast<int>(kQueries), queries_);
}

void GpuTimer::begin() {
#if defined(_WIN32)
    static const auto glGenQueries = driver_function<GenQueries>("glGenQueries");
    static const auto glBeginQuery = driver_function<BeginQuery>("glBeginQuery");
    static const auto glGetQueryObjectuiv = driver_function<GetQueryObjectuiv>("glGetQueryObjectuiv");
    static const auto glGetQueryObjectui64v = driver_function<GetQueryObjectui64v>("glGetQueryObjectui64v");
    if (!glGenQueries || !glBeginQuery || !glGetQueryObjectuiv || !glGetQueryObjectui64v) return;
#endif
    if (queries_[0] == 0) glGenQueries(static_cast<int>(kQueries), queries_);
    // What the GPU is done with, and this frame's query if it is free.
    for (std::size_t i = 0; i < kQueries; ++i) {
        if (!pending_[i]) continue;
        unsigned int available = 0;
        glGetQueryObjectuiv(queries_[i], kQueryAvailable, &available);
        if (available == 0) continue;
        Uint64 ns = 0;
        glGetQueryObjectui64v(queries_[i], kQueryResult, &ns);
        total_ms_ += 1e-6 * static_cast<double>(ns);
        ++count_;
        pending_[i] = false;
    }
    if (pending_[next_]) return;  // the GPU is that far behind: this frame is not timed
    glBeginQuery(kTimeElapsed, queries_[next_]);
    pending_[next_] = true;
    timing_ = true;
}

void GpuTimer::end() {
#if defined(_WIN32)
    static const auto glEndQuery = driver_function<EndQuery>("glEndQuery");
    if (!glEndQuery) return;
#endif
    if (!timing_) return;
    glEndQuery(kTimeElapsed);
    timing_ = false;
    next_ = (next_ + 1) % kQueries;
}

void cut_by_distances(bool on) {
    for (unsigned int i = 0; i < 6; ++i) {
        if (on) {
            glEnable(kClipDistance0 + i);
        } else {
            glDisable(kClipDistance0 + i);
        }
    }
}

void compare_depths(unsigned int texture) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, kCompareMode, kCompareToDepth);
    glTexParameteri(GL_TEXTURE_2D, kCompareFunction, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void delete_framebuffer(unsigned int framebuffer) {
    if (framebuffer == 0) return;
#if defined(_WIN32)
    static const auto glDeleteFramebuffers = driver_function<DeleteFramebuffers>("glDeleteFramebuffers");
    if (!glDeleteFramebuffers) return;
#endif
    glDeleteFramebuffers(1, &framebuffer);
}

void draw_only_depths() {
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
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

unsigned int load_texture_array(int size, int layers, const void* texels) {
#if defined(_WIN32)
    const auto glTexImage3D = driver_function<TexImage3D>("glTexImage3D");
    const auto glGenerateMipmap = driver_function<GenerateMipmap>("glGenerateMipmap");
    if (!glTexImage3D || !glGenerateMipmap) return 0;
#endif
    unsigned int texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0) return 0;
    glBindTexture(kTextureArray, texture);
    glTexImage3D(kTextureArray, 0, static_cast<int>(kColorFormat), size, size, layers, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 texels);
    glGenerateMipmap(kTextureArray);
    glTexParameteri(kTextureArray, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(kTextureArray, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(kTextureArray, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(kTextureArray, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // Where the driver has no anisotropy the call fails and `most` stays 0.
    float most = 0.0f;
    glGetFloatv(kMostAnisotropy, &most);
    if (most > 1.0f) glTexParameterf(kTextureArray, kAnisotropy, std::min(most, 8.0f));
    glBindTexture(kTextureArray, 0);
    return texture;
}

unsigned int load_volume(int size, const void* texels) {
#if defined(_WIN32)
    const auto glTexImage3D = driver_function<TexImage3D>("glTexImage3D");
    if (!glTexImage3D) return 0;
#endif
    constexpr int kRed8 = 0x8229;            // GL_R8
    constexpr unsigned int kWrapR = 0x8072;  // GL_TEXTURE_WRAP_R
    unsigned int texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0) return 0;
    glBindTexture(kTexture3D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage3D(kTexture3D, 0, kRed8, size, size, size, 0, GL_RED, GL_UNSIGNED_BYTE, texels);
    for (const unsigned int way : {unsigned{GL_TEXTURE_WRAP_S}, unsigned{GL_TEXTURE_WRAP_T}, kWrapR}) {
        glTexParameteri(kTexture3D, way, GL_REPEAT);
    }
    glTexParameteri(kTexture3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(kTexture3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(kTexture3D, 0);
    return texture;
}

void bind_texture_array(int slot, unsigned int texture) {
#if defined(_WIN32)
    const auto glActiveTexture = driver_function<ActiveTexture>("glActiveTexture");
    if (!glActiveTexture) return;
#endif
    glActiveTexture(kTexture0 + static_cast<unsigned int>(slot));
    glBindTexture(kTextureArray, texture);
    glActiveTexture(kTexture0);
}

}  // namespace sphorex::viewer
