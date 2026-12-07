#include "sphorex/math_geo.hpp"

#include <cmath>
#include <stdexcept>

namespace sphorex {

double angle_between(const Vec3& a, const Vec3& b) {
    return std::atan2(cross(a, b).length(), dot(a, b));
}

Vec3 slerp(const Vec3& a, const Vec3& b, double t) {
    const double theta = angle_between(a, b);
    const double sin_theta = std::sin(theta);
    // Para ángulos minúsculos sin(θ) → 0 y la fórmula pierde precisión; ahí la
    // interpolación lineal normalizada es indistinguible del arco.
    if (sin_theta < 1e-9) {
        return ((1.0 - t) * a + t * b).normalized();
    }
    const double wa = std::sin((1.0 - t) * theta) / sin_theta;
    const double wb = std::sin(t * theta) / sin_theta;
    return wa * a + wb * b;
}

Vec3 geodesic_midpoint(const Vec3& a, const Vec3& b) {
    // slerp(a, b, ½) = (a + b) / (2 cos(θ/2)); se re-normaliza para que el
    // resultado sea unitario a precisión de máquina y la recursión no acumule
    // deriva radial.
    return slerp(a, b, 0.5).normalized();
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
    // Ángulo en un vértice v = ángulo entre las tangentes (en v) a los dos
    // arcos que salen de él. La tangente hacia w es w − v (v·w).
    auto angle_at = [](const Vec3& v, const Vec3& w1, const Vec3& w2) {
        const Vec3 t1 = w1 - v * dot(v, w1);
        const Vec3 t2 = w2 - v * dot(v, w2);
        return angle_between(t1, t2);
    };
    return {angle_at(a, b, c), angle_at(b, c, a), angle_at(c, a, b)};
}

Vec3 SphericalTri::vertex_centroid() const { return (a + b + c).normalized(); }

Vec3 SphericalTri::area_moment() const {
    // ½ Σ θ_e n̂_e sobre las aristas (a→b, b→c, c→a), en sentido antihorario.
    auto edge_term = [](const Vec3& u, const Vec3& v) {
        return angle_between(u, v) * cross(u, v).normalized();
    };
    return 0.5 * (edge_term(a, b) + edge_term(b, c) + edge_term(c, a));
}

Vec3 SphericalTri::centroid() const { return area_moment().normalized(); }

bool SphericalTri::contains(const Vec3& dir, double eps) const {
    // Cada triple(u, v, d) es la distancia (escalada por |d|) de d al plano
    // del círculo máximo u–v; es ≥ 0 en el lado interior. Se normaliza d para
    // que eps tenga el mismo significado con cualquier magnitud.
    const Vec3 d = dir.normalized();
    return triple(a, b, d) >= -eps && triple(b, c, d) >= -eps && triple(c, a, d) >= -eps &&
           dot(d, a + b + c) > 0.0;
}

std::pair<SphericalTri, SphericalTri> SphericalTri::bisect() const {
    const Vec3 m = geodesic_midpoint(b, c);
    return {SphericalTri{m, a, b}, SphericalTri{m, c, a}};
}

int SphericalTri::child_containing(const Vec3& dir) const {
    // El plano por el origen, m y a separa los hijos. Para el hijo 0 = (m, a, b)
    // se cumple triple(m, a, b) > 0, así que los puntos del lado de b dan ≥ 0.
    const Vec3 m = geodesic_midpoint(b, c);
    return triple(m, a, dir) >= 0.0 ? 0 : 1;
}

std::vector<SphericalTri> subdivide(const SphericalTri& tri, int depth) {
    if (depth < 0 || depth > 30) {
        throw std::invalid_argument("subdivide: depth fuera de rango [0, 30]");
    }
    std::vector<SphericalTri> current{tri};
    for (int level = 0; level < depth; ++level) {
        std::vector<SphericalTri> next;
        next.reserve(current.size() * 2);
        // Insertar (hijo0, hijo1) en orden mantiene índice == ruta binaria.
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
