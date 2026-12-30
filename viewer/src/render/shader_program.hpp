// Sphorex Viewer — a shading program whose uniforms are set from their C++
// types, as both renderers use them (SceneRenderer, DeepRenderer).
#pragma once

#include <sphorex/sphorex.hpp>

#include <raylib.h>

#include <array>
#include <span>

namespace sphorex::viewer {

/// A shading program, whose uniforms are set from their C++ types. Each
/// set() makes it the program in use, as raylib's SetShaderValue() does.
struct Program {
    Shader shader{};

    Program() = default;
    ~Program() { unload(); }
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;

    /// In place of the one it had, if any.
    void load(const char* vertex_code, const char* fragment_code);
    void unload();
    [[nodiscard]] int location(const char* name) const { return GetShaderLocation(shader, name); }
    [[nodiscard]] int mvp() const { return shader.locs[SHADER_LOC_MATRIX_MVP]; }
    void use() const;

    void set(int location, int value) const;
    void set(int location, const std::array<int, 3>& value) const;
    void set(int location, float value) const;
    void set(int location, double value) const { set(location, static_cast<float>(value)); }
    void set(int location, const Vec3& value) const;
    void set(int location, const Vector2& value) const;
    void set(int location, const Vector3& value) const;
    void set(int location, const Vector4& value) const;
    void set(int location, const Matrix& value) const;
    /// A vec3 array.
    void set(int location, std::span<const Vec3> values) const;
    void set(int location, std::span<const Vector3> values) const;
    /// As set(), for the program in use (after use() or a set()), without
    /// making it so again: for what is set for each mesh drawn, as each
    /// glUseProgram() costs the driver some microseconds.
    void set_in_use(int location, float value) const;
    void set_in_use(int location, const Vec3& value) const;
    void set_in_use(int location, const std::array<float, 4>& value) const;
    /// Where a sampler of this name looks (a texture slot).
    void set_sampler(const char* name, int slot) const { set(location(name), slot); }
};

/// From a matrix by columns, as raylib names its elements.
inline Matrix to_matrix(const std::array<float, 16>& m) {
    return {m[0], m[4], m[8], m[12], m[1], m[5], m[9], m[13], m[2], m[6], m[10], m[14], m[3], m[7], m[11], m[15]};
}

}  // namespace sphorex::viewer
