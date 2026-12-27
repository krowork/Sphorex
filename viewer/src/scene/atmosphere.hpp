// Sphorex Viewer — the colours of a deep planet's sky. Free of any windowing
// dependency.
#pragma once

#include <sphorex/types.hpp>

namespace sphorex::viewer {

/// Colours of the sky (r, g, b from 0 to 1) around someone on the surface.
struct SkyColors {
    Vec3 zenith;
    Vec3 horizon;
    Vec3 glow;  ///< added near the horizon, towards the star
};

/// What deep_sky_colors() goes between.
struct SkyPalette {
    Vec3 night_zenith{0.010, 0.014, 0.035}, night_horizon{0.030, 0.038, 0.070};
    Vec3 day_zenith{0.15, 0.35, 0.74}, day_horizon{0.62, 0.77, 0.92};
    Vec3 sunset{0.85, 0.36, 0.08};    ///< the glow towards the setting sun
    Vec3 overcast{0.58, 0.61, 0.66};  ///< by day, under clouds
};

/// Those of the deep planet's sky, with the sun at this height over the
/// horizon (a sine), under clouds that cover this share of it (0 … 1): day
/// with the sun from 2° over the horizon, so the sky keeps its light until it
/// sets, and dark when it is 6° under, the end of the civil twilight; red
/// towards it around its setting, grey under the clouds.
[[nodiscard]] SkyColors deep_sky_colors(double sun_height, double overcast, const SkyPalette& palette = {});

/// The share of daylight of deep_sky_colors(): 0 at night, 1 by day.
[[nodiscard]] double deep_daylight(double sun_height);

}  // namespace sphorex::viewer
