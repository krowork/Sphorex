// Sphorex viewer — helpers shared by the scene sources (not part of
// scene.hpp).
#pragma once

#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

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

/// Spherical prisms drawn over the planet's columns (clouds, rivers): their
/// caps and walls tessellated as the planet's cells (sphorex/mesh_builder),
/// so that they follow its curve. `emit(p, n)` gets each triangle's three
/// positions and normals, wound counter-clockwise seen from where they face.
using PrismTriangle = std::array<Vec3, 3>;

/// Cap of `tri` at radius r, k segments per edge (k² triangles), facing out
/// from the sphere or, if not `outward`, towards its centre.
template <class Emit>
void spherical_cap(const SphericalTri& tri, double r, int k, bool outward, Emit&& emit) {
    const Vec3 a = tri.a.normalized(), b = tri.b.normalized(), c = tri.c.normalized();
    const double sign = outward ? 1.0 : -1.0;
    // The lattice of mesh_builder: on the edges it lies on the great-circle arcs.
    auto dir = [&](int i, int j) {
        return (static_cast<double>(k - i - j) * a + static_cast<double>(i) * b + static_cast<double>(j) * c)
            .normalized();
    };
    auto triangle = [&](const Vec3& d0, Vec3 d1, Vec3 d2) {
        if (dot(cross(d1 - d0, d2 - d0), d0 + d1 + d2) * sign < 0.0) std::swap(d1, d2);
        emit(PrismTriangle{d0 * r, d1 * r, d2 * r}, PrismTriangle{d0 * sign, d1 * sign, d2 * sign});
    };
    for (int i = 0; i < k; ++i) {
        for (int j = 0; i + j < k; ++j) {
            triangle(dir(i, j), dir(i + 1, j), dir(i, j + 1));
            if (i + j + 1 < k) triangle(dir(i + 1, j), dir(i + 1, j + 1), dir(i, j + 1));
        }
    }
}

/// Wall under the arc from p to q (unit vectors) between radii ri and ro, in
/// the plane of their great circle, facing `n` (2k triangles).
template <class Emit>
void spherical_wall(const Vec3& p, const Vec3& q, double ri, double ro, const Vec3& n, int k, Emit&& emit) {
    auto dir = [&](int s) { return (static_cast<double>(k - s) * p + static_cast<double>(s) * q).normalized(); };
    auto triangle = [&](const Vec3& v0, Vec3 v1, Vec3 v2) {
        if (dot(cross(v1 - v0, v2 - v0), n) < 0.0) std::swap(v1, v2);
        emit(PrismTriangle{v0, v1, v2}, PrismTriangle{n, n, n});
    };
    for (int s = 0; s < k; ++s) {
        const Vec3 d0 = dir(s), d1 = dir(s + 1);
        triangle(d0 * ri, d1 * ri, d1 * ro);
        triangle(d0 * ri, d1 * ro, d0 * ro);
    }
}

/// Outward normal of the wall of a cell centred on `up` under the arc p–q.
inline Vec3 wall_normal(const Vec3& p, const Vec3& q, const Vec3& up) {
    const Vec3 n = cross(p, q).normalized();
    return dot(n, up) > 0.0 ? n * -1.0 : n;
}

/// Prepares the clouds over the planet's columns: where each is sampled and
/// its neighbours (the cells come with update_clouds()). Reuses the previous
/// ones when they lie on the same grid.
void build_cloud_layer(Scene& scene, const Scene* previous);

}  // namespace sphorex::viewer
