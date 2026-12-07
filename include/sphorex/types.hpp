// Sphorex — tipos básicos (vectores y enumeraciones compartidas).
//
// Este archivo no depende de nada más que la librería estándar. Los tipos
// son deliberadamente simples (POD) para que puedan convertirse sin coste a
// los tipos de cualquier motor (FVector de Unreal, glm::dvec3, etc.).
#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>

namespace sphorex {

inline constexpr double kPi = std::numbers::pi;

/// Coordenada de textura 2D.
struct Vec2 {
    double u = 0.0;
    double v = 0.0;

    friend constexpr bool operator==(const Vec2&, const Vec2&) = default;
};

/// Vector 3D en doble precisión.
struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr Vec3() = default;
    constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

    /// Acceso por índice de eje (0 = x, 1 = y, 2 = z).
    [[nodiscard]] constexpr double operator[](int axis) const {
        return axis == 0 ? x : (axis == 1 ? y : z);
    }

    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    constexpr Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    constexpr Vec3& operator*=(double s) { x *= s; y *= s; z *= s; return *this; }
    constexpr Vec3& operator/=(double s) { x /= s; y /= s; z /= s; return *this; }

    [[nodiscard]] constexpr double dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    [[nodiscard]] constexpr Vec3 cross(const Vec3& o) const {
        return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
    }
    [[nodiscard]] constexpr double length_squared() const { return dot(*this); }
    [[nodiscard]] double length() const { return std::sqrt(length_squared()); }

    /// Vector unitario en la misma dirección. Devuelve el vector nulo si la
    /// longitud es cero (nunca produce NaN por división entre cero).
    [[nodiscard]] Vec3 normalized() const {
        const double len = length();
        return len > 0.0 ? Vec3{x / len, y / len, z / len} : Vec3{};
    }

    friend constexpr bool operator==(const Vec3&, const Vec3&) = default;
};

constexpr Vec3 operator+(Vec3 a, const Vec3& b) { return a += b; }
constexpr Vec3 operator-(Vec3 a, const Vec3& b) { return a -= b; }
constexpr Vec3 operator*(Vec3 a, double s) { return a *= s; }
constexpr Vec3 operator*(double s, Vec3 a) { return a *= s; }
constexpr Vec3 operator/(Vec3 a, double s) { return a /= s; }

[[nodiscard]] constexpr double dot(const Vec3& a, const Vec3& b) { return a.dot(b); }
[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b) { return a.cross(b); }
[[nodiscard]] inline double length(const Vec3& v) { return v.length(); }
[[nodiscard]] inline Vec3 normalized(const Vec3& v) { return v.normalized(); }

/// Producto mixto a·(b×c) = det[a b c]. Positivo si (a, b, c) giran en
/// sentido antihorario vistos desde fuera de la esfera.
[[nodiscard]] constexpr double triple(const Vec3& a, const Vec3& b, const Vec3& c) {
    return a.dot(b.cross(c));
}

/// Distribución de los radios de las capas concéntricas.
enum class RadialMode : std::uint8_t {
    Linear,          ///< r_k = r_min + k/M (r_max - r_min)
    ConstantVolume,  ///< r_k = cbrt(r_min³ + k/M (r_max³ - r_min³)): todas las capas con el mismo volumen
};

}  // namespace sphorex
