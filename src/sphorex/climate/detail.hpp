// Sphorex climate — small helpers shared by the climate sources (not part of
// the public headers).
#pragma once

#include "../detail.hpp"

#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::climate {
struct ClimateParams;
}

namespace sphorex::climate::detail {

// The helpers of every module, as detail:: too.
using namespace sphorex::detail;

/// Checks the parameters that ZonalClimate and ClimateMap share (climate.cpp).
void check_climate_params(const Require& require, const ClimateParams& p);

constexpr double kIceToWater = 0.917;  ///< density of ice / density of water
constexpr double kWaterHeatCapacity = 4.0e6;  ///< volumetric, J/(m³·K)
constexpr double kSecondsPerDay = 86400.0;

/// A time of the year between two of its samples: their indices and the
/// weight of the second. Calling it with a function of the sample index
/// gives that function interpolated linearly, periodic in the year.
struct Moment {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;

    /// Between samples that are states at k·year/samples.
    static Moment between_states(double t_days, double year_days, int samples) {
        return at(fraction(t_days / year_days) * samples, samples);
    }
    /// Between samples that are means over the intervals starting there: each
    /// stands for the middle of its interval.
    static Moment between_intervals(double t_days, double year_days, int samples) {
        const double x = fraction(t_days / year_days) * samples - 0.5;
        return at(x < 0.0 ? x + samples : x, samples);
    }

    template <class Sample>
    auto operator()(Sample&& sample) const {
        return sample(k0) * (1.0 - w) + sample(k1) * w;
    }

private:
    /// x: position in samples, in [0, samples].
    static Moment at(double x, int samples) {
        const int k = std::min(static_cast<int>(x), samples - 1);
        return {k, (k + 1) % samples, x - k};
    }
};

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

}  // namespace sphorex::climate::detail
