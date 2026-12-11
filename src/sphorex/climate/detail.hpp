// Sphorex climate — small helpers shared by the climate sources (not part of
// the public headers).
#pragma once

#include "../detail.hpp"

#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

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

/// Uniform in [-1, 1) from a hash.
inline double unit(std::uint64_t h) { return static_cast<double>(h >> 11) * 0x1.0p-52 - 1.0; }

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

}  // namespace sphorex::climate::detail
