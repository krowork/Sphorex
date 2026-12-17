#include "atmosphere.hpp"

#include <sphorex/math_geo.hpp>

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

namespace {

constexpr Vec3 kNightZenith{0.010, 0.014, 0.035}, kNightHorizon{0.030, 0.038, 0.070};
constexpr Vec3 kDayZenith{0.15, 0.35, 0.74}, kDayHorizon{0.62, 0.77, 0.92};
constexpr Vec3 kSunset{0.85, 0.36, 0.08};
constexpr Vec3 kOvercast{0.58, 0.61, 0.66};

double smoothstep(double from, double to, double x) {
    const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

Vec3 mix(const Vec3& a, const Vec3& b, double t) { return a * (1.0 - t) + b * t; }

/// `day`: from 0 = night to 1.
SkyColors between_night_and_day(double day) {
    return {mix(kNightZenith, kDayZenith, day), mix(kNightHorizon, kDayHorizon, day), {}};
}

}  // namespace

double deep_daylight(double sun_height) {
    return smoothstep(-0.105, 0.035, sun_height);  // from 6° under the horizon to 2° over
}

SkyColors deep_sky_colors(double sun_height, double overcast) {
    const double day = deep_daylight(sun_height);
    const double cover = std::clamp(overcast, 0.0, 1.0);
    SkyColors sky = between_night_and_day(day);
    // Under clouds a grey as bright as the sky would be.
    const Vec3 grey = mix(kNightHorizon, kOvercast, day);
    sky.zenith = mix(sky.zenith, grey, cover);
    sky.horizon = mix(sky.horizon, grey, cover);
    // The red of the setting sun, from some 8° over the horizon to 6° under.
    const double off = (sun_height - 0.01) / 0.07;
    sky.glow = kSunset * (std::exp(-off * off) * (1.0 - cover));
    return sky;
}

}  // namespace sphorex::viewer
