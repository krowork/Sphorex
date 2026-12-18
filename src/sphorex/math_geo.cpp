#include "sphorex/math_geo.hpp"

#include <cmath>
#include <stdexcept>

namespace sphorex {

double angle_between(const Vec3& a, const Vec3& b) {
    return std::atan2(cross(a, b).length(), dot(a, b));
}

double latitude(const Vec3& dir) {
    return std::atan2(dir.z, std::hypot(dir.x, dir.y));
}

TangentFrame tangent_frame(const Vec3& dir) {
    TangentFrame f;
    f.up = dir.normalized();
    f.east = Vec3{-f.up.y, f.up.x, 0.0}.normalized();
    if (f.east.length_squared() == 0.0) f.east = {1.0, 0.0, 0.0};
    f.north = cross(f.up, f.east);
    return f;
}

Vec3 slerp(const Vec3& a, const Vec3& b, double t) {
    const double theta = angle_between(a, b);
    const double sin_theta = std::sin(theta);
    // For tiny angles sin(θ) → 0 and the formula loses precision; there the
    // normalized linear interpolation is indistinguishable from the arc.
    if (sin_theta < 1e-9) {
        return ((1.0 - t) * a + t * b).normalized();
    }
    const double wa = std::sin((1.0 - t) * theta) / sin_theta;
    const double wb = std::sin(t * theta) / sin_theta;
    return wa * a + wb * b;
}

Vec3 geodesic_midpoint(const Vec3& a, const Vec3& b) {
    // slerp(a, b, ½) = (a + b) / (2 cos(θ/2)): both weights are the same, so
    // the midpoint is along a + b, and normalizing it takes the weight away
    // with no angle or sine to take; it also leaves the result of unit length
    // to machine precision, so recursion accumulates no radial drift. Only
    // near the antipode, where a + b vanishes, is the arc's own way needed.
    const Vec3 sum = a + b;
    if (sum.length_squared() < 1e-18) return slerp(a, b, 0.5).normalized();
    return sum.normalized();
}

double spherical_triangle_area(const Vec3& a, const Vec3& b, const Vec3& c) {
    const double numerator = std::abs(triple(a, b, c));
    const double denominator = 1.0 + dot(a, b) + dot(b, c) + dot(c, a);
    return 2.0 * std::atan2(numerator, denominator);
}

std::array<double, 3> SphericalTri::edge_lengths() const {
    return {angle_between(b, c), angle_between(c, a), angle_between(a, b)};
}

std::array<double, 3> SphericalTri::angles() const {
    // The angle at vertex v is the angle between the tangents (at v) to the
    // two arcs leaving it. The tangent towards w is w − v (v·w).
    auto angle_at = [](const Vec3& v, const Vec3& w1, const Vec3& w2) {
        const Vec3 t1 = w1 - v * dot(v, w1);
        const Vec3 t2 = w2 - v * dot(v, w2);
        return angle_between(t1, t2);
    };
    return {angle_at(a, b, c), angle_at(b, c, a), angle_at(c, a, b)};
}

Vec3 SphericalTri::vertex_centroid() const { return (a + b + c).normalized(); }

Vec3 SphericalTri::area_moment() const {
    // ½ Σ θ_e n̂_e over the edges (a→b, b→c, c→a), counter-clockwise.
    auto edge_term = [](const Vec3& u, const Vec3& v) {
        return angle_between(u, v) * cross(u, v).normalized();
    };
    return 0.5 * (edge_term(a, b) + edge_term(b, c) + edge_term(c, a));
}

Vec3 SphericalTri::centroid() const { return area_moment().normalized(); }

bool SphericalTri::contains(const Vec3& dir, double eps) const {
    // Each triple(u, v, d) is the distance (scaled by |d|) from d to the plane
    // of the u–v great circle; it is ≥ 0 on the inner side. d is normalized so
    // that eps means the same thing for any magnitude.
    const Vec3 d = dir.normalized();
    return triple(a, b, d) >= -eps && triple(b, c, d) >= -eps && triple(c, a, d) >= -eps &&
           dot(d, a + b + c) > 0.0;
}

std::pair<SphericalTri, SphericalTri> SphericalTri::bisect() const {
    const Vec3 m = geodesic_midpoint(b, c);
    return {SphericalTri{m, a, b}, SphericalTri{m, c, a}};
}

int SphericalTri::child_containing(const Vec3& dir) const {
    // The plane through the origin, m and a separates the children. For
    // child 0 = (m, a, b), triple(m, a, b) > 0, so points on b's side give ≥ 0.
    const Vec3 m = geodesic_midpoint(b, c);
    return triple(m, a, dir) >= 0.0 ? 0 : 1;
}

std::vector<SphericalTri> subdivide(const SphericalTri& tri, int depth) {
    if (depth < 0 || depth > 30) {
        throw std::invalid_argument("subdivide: depth out of range [0, 30]");
    }
    std::vector<SphericalTri> current{tri};
    for (int level = 0; level < depth; ++level) {
        std::vector<SphericalTri> next;
        next.reserve(current.size() * 2);
        // Appending (child0, child1) in order keeps index == binary path.
        for (const SphericalTri& t : current) {
            const auto [c0, c1] = t.bisect();
            next.push_back(c0);
            next.push_back(c1);
        }
        current = std::move(next);
    }
    return current;
}

}  // namespace sphorex
