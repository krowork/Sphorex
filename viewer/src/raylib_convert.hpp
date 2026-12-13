// Sphorex viewer — vectors between the scene (sphorex::Vec3, doubles) and
// raylib (Vector3, floats).
#pragma once

#include "sphorex/math_geo.hpp"

#include <raylib.h>

namespace sphorex::viewer {

[[nodiscard]] inline Vec3 from_rl(const Vector3& v) { return {v.x, v.y, v.z}; }

[[nodiscard]] inline Vector3 to_rl(const Vec3& v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

}  // namespace sphorex::viewer
