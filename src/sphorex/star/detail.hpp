// Sphorex star — small helpers shared with the climate sources (not part of
// the public headers).
#pragma once

#include "../detail.hpp"

#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::star::detail {

// The helpers of every module, as detail:: too.
using namespace sphorex::detail;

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

}  // namespace sphorex::star::detail
