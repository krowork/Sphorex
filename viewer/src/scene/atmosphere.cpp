#include "scene/atmosphere.hpp"

#include "scene/easing.hpp"

#include <sphorex/math_geo.hpp>

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

namespace {

Vec3 mix(const Vec3& a, const Vec3& b, double t) { return a * (1.0 - t) + b * t; }

}  // namespace

double deep_daylight(double sun_height) {
    return smoothstep(-0.105, 0.035, sun_height);  // from 6° under the horizon to 2° over
}

SkyColors deep_sky_colors(double sun_height, double overcast, const SkyPalette& palette) {
    const double day = deep_daylight(sun_height);
    const double cover = std::clamp(overcast, 0.0, 1.0);
    SkyColors sky{mix(palette.night_zenith, palette.day_zenith, day), mix(palette.night_horizon, palette.day_horizon, day), {}};
    // Under clouds a grey as bright as the sky would be.
    const Vec3 grey = mix(palette.night_horizon, palette.overcast, day);
    sky.zenith = mix(sky.zenith, grey, cover);
    sky.horizon = mix(sky.horizon, grey, cover);
    // The red of the setting sun, from some 8° over the horizon to 6° under.
    const double off = (sun_height - 0.01) / 0.07;
    sky.glow = palette.sunset * (std::exp(-off * off) * (1.0 - cover));
    return sky;
}

}  // namespace sphorex::viewer
