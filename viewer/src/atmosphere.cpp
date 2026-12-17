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

SkyColors sky_colors(double star_height, const AirLook& look) {
    // The air over the viewer is still lit a while after the star has set.
    const double dark = std::sin(look.twilight_deg * kPi / 180.0);
    SkyColors sky = between_night_and_day(smoothstep(-dark, 1.4 * dark, star_height));
    const double off = (star_height - 0.06 * dark) / (0.64 * dark);
    sky.glow = kSunset * (look.sunset * std::exp(-off * off));
    return sky;
}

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

SkyColors daily_mean_sky_colors(double sin_latitude, double sin_declination, double flux_scale) {
    auto cosine = [](double sine) { return std::sqrt(std::max(0.0, 1.0 - sine * sine)); };
    const double level = sin_latitude * sin_declination;
    const double swing = cosine(sin_latitude) * cosine(sin_declination);
    // Half the length of the day; the flux is 1 on the equator at an equinox.
    const double half_day = level >= swing ? kPi : level <= -swing ? 0.0 : std::acos(-level / swing);
    const double flux = flux_scale * (half_day * level + swing * std::sin(half_day));
    return between_night_and_day(smoothstep(0.0, 0.3, flux));
}

Atmosphere Atmosphere::over(double lowest, double highest, double haze) {
    Atmosphere air;
    air.floor = lowest;
    air.thickness = std::max(highest - lowest, 1.0e-3 * highest);
    const double top = lowest + air.thickness;
    air.extinction = haze / std::sqrt(top * top - lowest * lowest);
    return air;
}

double Atmosphere::horizon_dip(double radius) const {
    const double level = floor / std::max(radius, floor);
    return std::min(std::sqrt(1.0 - level * level), kMaxDip);
}

double Atmosphere::depth(const Vec3& from, const Vec3& to) const {
    const double h0 = (from.length() - floor) / thickness, h1 = (to.length() - floor) / thickness;
    const double rise = h1 - h0;
    const double density = std::abs(rise) < 1.0e-3 ? std::exp(-h0) : (std::exp(-h0) - std::exp(-h1)) / rise;
    return extinction * density * (to - from).length();
}

}  // namespace sphorex::viewer
