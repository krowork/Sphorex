// Sphorex — basic types (vectors and shared enumerations).
//
// This header depends on nothing but the standard library. The types are
// deliberately simple (POD) so they can be converted at no cost to any
// engine's types (Unreal's FVector, glm::dvec3, etc.).
#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>

namespace sphorex {

inline constexpr double kPi = std::numbers::pi;

/// 2D texture coordinate.
struct Vec2 {
    double u = 0.0;
    double v = 0.0;

    friend constexpr bool operator==(const Vec2&, const Vec2&) = default;
};

/// Double-precision 3D vector.
struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr Vec3() = default;
    constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

    /// Access by axis index (0 = x, 1 = y, 2 = z).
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

    /// Unit vector in the same direction. Returns the zero vector if the
    /// length is zero (never produces NaN from a division by zero).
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

/// Scalar triple product a·(b×c) = det[a b c]. Positive when (a, b, c) wind
/// counter-clockwise as seen from outside the sphere.
[[nodiscard]] constexpr double triple(const Vec3& a, const Vec3& b, const Vec3& c) {
    return a.dot(b.cross(c));
}

/// Distribution of the radii of the concentric shells.
enum class RadialMode : std::uint8_t {
    Linear,          ///< r_k = r_min + k/M (r_max - r_min)
    ConstantVolume,  ///< r_k = cbrt(r_min³ + k/M (r_max³ - r_min³)): every shell has the same volume
};

}  // namespace sphorex
