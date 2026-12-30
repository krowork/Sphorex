#include "render/shader_program.hpp"

#include <rlgl.h>

#include <vector>

namespace sphorex::viewer {

void Program::load(const char* vertex_code, const char* fragment_code) {
    unload();
    shader = LoadShaderFromMemory(vertex_code, fragment_code);
}

void Program::unload() {
    if (shader.id != 0) UnloadShader(shader);
    shader = {};
}

void Program::use() const { rlEnableShader(shader.id); }

void Program::set(int location, int value) const { SetShaderValue(shader, location, &value, SHADER_UNIFORM_INT); }

void Program::set(int location, const std::array<int, 3>& value) const {
    SetShaderValue(shader, location, value.data(), SHADER_UNIFORM_IVEC3);
}
void Program::set(int location, float value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_FLOAT);
}

void Program::set(int location, const Vec3& value) const {
    const float v[3] = {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
    SetShaderValue(shader, location, v, SHADER_UNIFORM_VEC3);
}

void Program::set(int location, const Vector2& value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_VEC2);
}

void Program::set(int location, const Vector3& value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_VEC3);
}

void Program::set(int location, const Vector4& value) const {
    SetShaderValue(shader, location, &value, SHADER_UNIFORM_VEC4);
}

void Program::set(int location, const Matrix& value) const { SetShaderValueMatrix(shader, location, value); }

void Program::set_in_use(int location, float value) const {
    if (location >= 0) rlSetUniform(location, &value, RL_SHADER_UNIFORM_FLOAT, 1);
}

void Program::set_in_use(int location, const Vec3& value) const {
    const float v[3] = {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
    if (location >= 0) rlSetUniform(location, v, RL_SHADER_UNIFORM_VEC3, 1);
}

void Program::set_in_use(int location, const std::array<float, 4>& value) const {
    if (location >= 0) rlSetUniform(location, value.data(), RL_SHADER_UNIFORM_VEC4, 1);
}

void Program::set(int location, std::span<const Vec3> values) const {
    std::vector<float> v;
    v.reserve(3 * values.size());
    for (const Vec3& x : values) {
        for (const double c : {x.x, x.y, x.z}) v.push_back(static_cast<float>(c));
    }
    SetShaderValueV(shader, location, v.data(), SHADER_UNIFORM_VEC3, static_cast<int>(values.size()));
}

void Program::set(int location, std::span<const Vector3> values) const {
    SetShaderValueV(shader, location, values.data(), SHADER_UNIFORM_VEC3, static_cast<int>(values.size()));
}

}  // namespace sphorex::viewer
