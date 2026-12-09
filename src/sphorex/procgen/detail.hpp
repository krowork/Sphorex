// Sphorex procgen — small helpers shared by the procgen sources (not part
// of the public headers).
#pragma once

#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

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

/// Weights (summing to 1) to interpolate a field of the climate mesh at
/// direction `at` from a cell and its three neighbours, `cell` = {own,
/// across each edge}, whose centres are `centre`: inverse squared distance,
/// softened by a fraction of the cell spacing so the own cell's centre gets
/// no infinite weight.
template <class Index>
std::array<double, 4> neighbour_weights(const Vec3& at, const std::array<Index, 4>& cell,
                                        const std::vector<Vec3>& centre) {
    const Vec3& own = centre[static_cast<std::size_t>(cell[0])];
    double spacing = 0.0;
    for (std::size_t e = 1; e < 4; ++e) spacing += angle_between(own, centre[static_cast<std::size_t>(cell[e])]) / 3.0;
    const double soft = 0.3 * spacing;
    std::array<double, 4> weight{};
    double sum = 0.0;
    for (std::size_t e = 0; e < 4; ++e) {
        const double d = angle_between(at, centre[static_cast<std::size_t>(cell[e])]);
        weight[e] = 1.0 / (d * d + soft * soft);
        sum += weight[e];
    }
    for (double& w : weight) w /= sum;
    return weight;
}

}  // namespace sphorex::procgen::detail
