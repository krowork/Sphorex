// Sphorex — small helpers shared by the library's sources (not part of the
// public headers).
#pragma once

#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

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

/// triple(u, v, p) on differences: u·((v − u)×(p − u)). The same value, but
/// with the digits of the small vectors kept: right for the triangles of a
/// deep ball, 1e-8 rad across, where the triple product of their unit
/// corners loses them.
inline double fine_triple(const Vec3& u, const Vec3& v, const Vec3& p) { return dot(u, cross(v - u, p - u)); }

constexpr double kDeg = kPi / 180.0;  ///< one degree, in radians

/// Fractional part in [0, 1).
inline double fraction(double x) {
    const double f = x - std::floor(x);
    return f < 1.0 ? f : 0.0;
}

/// Hermite step: 0 below a, 1 above b, smooth in between.
inline double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

}  // namespace sphorex::detail
