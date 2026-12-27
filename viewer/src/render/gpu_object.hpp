// Sphorex Viewer — the objects of OpenGL that something owns: each is deleted
// with its owner, and nothing else with it (a framebuffer leaves the textures
// attached to it to theirs). All go before the window does.
#pragma once

#include "render/gl_calls.hpp"

#include <raylib.h>  // before rlgl.h, which defines its types otherwise
#include <rlgl.h>

#include <utility>

namespace sphorex::viewer {

/// An object named by an `Id` (Id{}: none), which `Delete` deletes. It is
/// given as its name to the calls that take one.
template <class Id, void (*Delete)(Id)>
class GpuObject {
public:
    GpuObject() = default;
    /// Owns it from now on.
    explicit GpuObject(Id id) noexcept : id_(id) {}
    ~GpuObject() {
        if (id_ != Id{}) Delete(id_);
    }
    GpuObject(GpuObject&& other) noexcept : id_(std::exchange(other.id_, Id{})) {}
    /// Deletes the one it had.
    GpuObject& operator=(GpuObject&& other) noexcept {
        GpuObject old(std::move(*this));
        id_ = std::exchange(other.id_, Id{});
        return *this;
    }
    GpuObject(const GpuObject&) = delete;
    GpuObject& operator=(const GpuObject&) = delete;

    operator Id() const& noexcept { return id_; }  // NOLINT: reads as its name
    operator Id() const&& = delete;  // it would be deleted by then

private:
    Id id_{};
};

using GpuTexture = GpuObject<unsigned int, rlUnloadTexture>;  ///< or an array of them
using GpuFramebuffer = GpuObject<unsigned int, delete_framebuffer>;
using GpuBuffer = GpuObject<unsigned int, delete_buffer>;
using GpuVertexArray = GpuObject<unsigned int, rlUnloadVertexArray>;
using GpuFence = GpuObject<Fence, delete_fence>;

}  // namespace sphorex::viewer
