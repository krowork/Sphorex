// Sphorex viewer — helpers shared by the sources of ViewerApp (not part of
// viewer_app.hpp).
#pragma once

#include "sphorex/math_geo.hpp"

#include <raylib.h>

namespace sphorex::viewer {

inline Vec3 from_rl(const Vector3& v) { return {v.x, v.y, v.z}; }
inline Vector3 to_rl(const Vec3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

}  // namespace sphorex::viewer
