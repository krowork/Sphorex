// Sphorex — small helpers shared by the library's sources (not part of the
// public headers).
#pragma once

#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace sphorex::detail {

/// Checks an input: `require(ok, "what must hold")` throws
/// std::invalid_argument("<where>: what must hold") unless ok (only the
/// text when `where` is empty). Each source keeps one, named after itself.
struct Require {
    const char* where;

    void operator()(bool ok, const char* what) const {
        if (ok) return;
        throw std::invalid_argument(*where ? std::string(where) + ": " + what : std::string(what));
    }
};

/// Checks an input where each check names its own place:
/// `require(ok, "where", "what must hold")` throws
/// std::invalid_argument("where: what must hold") unless ok.
inline void require(bool ok, const char* where, const char* what) { Require{where}(ok, what); }

/// FNV-1a over bytes: of numbers as they lie in memory, so a hash is for the
/// machine that made it (the names of waters and the keys of caches are
/// made of these: their bytes must stay the same).
class Fnv1a {
public:
    void add(const void* data, std::size_t size) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i) {
            h_ ^= bytes[i];
            h_ *= 0x100000001b3ull;
        }
    }
    template <class T>
        requires std::is_arithmetic_v<T>
    void add(T v) {
        add(&v, sizeof v);
    }
    void add(const Vec3& v) {
        add(v.x);
        add(v.y);
        add(v.z);
    }
    [[nodiscard]] std::uint64_t value() const { return h_; }

private:
    std::uint64_t h_ = 0xcbf29ce484222325ull;
};

/// triple(u, v, p) on differences: u·((v − u)×(p − u)). The same value, but
/// with the digits of the small vectors kept: right for the triangles of a
/// deep ball, 1e-8 rad across, where the triple product of their unit
/// corners loses them.
inline double fine_triple(const Vec3& u, const Vec3& v, const Vec3& p) { return dot(u, cross(v - u, p - u)); }

constexpr double kDeg = kPi / 180.0;  ///< one degree, in radians
constexpr double kSecondsPerDay = 86400.0;

/// Uniform in [-1, 1) from a hash.
inline double unit(std::uint64_t h) { return static_cast<double>(h >> 11) * 0x1.0p-52 - 1.0; }

/// Fractional part in [0, 1).
inline double fraction(double x) {
    const double f = x - std::floor(x);
    return f < 1.0 ? f : 0.0;
}

/// Directions spread evenly over the sphere (a Fibonacci lattice). Keys of
/// caches are made of the ground at them: they must stay the same to the bit.
inline std::vector<Vec3> fibonacci_directions(int count) {
    std::vector<Vec3> out;
    out.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / count;
        const double r = std::sqrt(1.0 - z * z);
        const double a = 2.399963229728653 * i;
        out.push_back({r * std::cos(a), r * std::sin(a), z});
    }
    return out;
}

/// Hermite step: 0 below a, 1 above b, smooth in between.
inline double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

}  // namespace sphorex::detail
