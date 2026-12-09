// Sphorex viewer — helpers shared by the scene sources (not part of
// scene.hpp).
#pragma once

#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace sphorex::viewer {

// Same tables as the core (grid.cpp): major / middle axis of base triangle t.
constexpr std::array<int, 6> kMajorAxis = {0, 1, 1, 2, 2, 0};
constexpr std::array<int, 6> kMiddleAxis = {1, 0, 2, 1, 0, 2};
constexpr std::array<char, 3> kAxisName = {'x', 'y', 'z'};

/// Latitude (radians) of a point of the planet frame (z = spin axis).
inline double latitude_of(const Vec3& p) {
    const double r = p.length();
    return r > 0.0 ? std::asin(std::clamp(p.z / r, -1.0, 1.0)) : 0.0;
}

/// Builds the cloud deck's geometry over the planet: the surface triangles
/// three levels finer than the planet's columns (the clouds need detail more
/// than the deck needs triangles), at most depth 10. Reuses the previous deck's geometry and
/// probes when it lies on the same mesh.
void build_cloud_layer(Scene& scene, const Scene* previous);

}  // namespace sphorex::viewer
