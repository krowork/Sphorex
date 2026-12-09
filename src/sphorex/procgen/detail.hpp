// Sphorex procgen — small helpers shared by the procgen sources (not part
// of the public headers).
#pragma once

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sphorex::procgen::detail {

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

constexpr double kIceToWater = 0.917;  ///< density of ice / density of water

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

/// daily_mean_insolation_factor() from the sines and cosines of the latitude
/// and the declination, for callers that reuse them.
inline double insolation_factor(double sin_phi, double cos_phi, double sin_d, double cos_d) {
    // cos h0 = −tan φ tan δ, written without divisions (safe at the poles).
    const double x = -sin_phi * sin_d;
    const double y = cos_phi * cos_d;
    double h0 = 0.0;
    if (x <= -y) h0 = kPi;                 // the star never sets
    else if (x < y) h0 = std::acos(x / y);  // otherwise (x ≥ y) it never rises
    return std::max(0.0, (h0 * sin_phi * sin_d + y * std::sin(h0)) / kPi);
}

}  // namespace sphorex::procgen::detail
