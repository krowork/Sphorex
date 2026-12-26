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

/// Those of the deep planet's sky, with the sun at this height over the
/// horizon (a sine), under clouds that cover this share of it (0 … 1): day
/// with the sun from 2° over the horizon, so the sky keeps its light until it
/// sets, and dark when it is 6° under, the end of the civil twilight; red
/// towards it around its setting, grey under the clouds.
[[nodiscard]] SkyColors deep_sky_colors(double sun_height, double overcast);

/// The share of daylight of deep_sky_colors(): 0 at night, 1 by day.
[[nodiscard]] double deep_daylight(double sun_height);

}  // namespace sphorex::viewer
