// Sphorex Viewer — the air of the planet as the surface camera sees it: the
// colours of its sky and how it dims what is far. Free of any windowing
// dependency, like scene.hpp.
#pragma once

#include <sphorex/types.hpp>

namespace sphorex::viewer {

/// What can be changed of the air.
struct AirLook {
    double haze = 3.0;          ///< optical depth from the lowest ground to the horizon of the highest
    double twilight_deg = 9.0;  ///< the sky is dark with the star this far under the horizon
    double sunset = 1.0;        ///< strength of the red glow around the star as it rises and sets
    double skylight = 1.0;      ///< strength of the sky's light on what the star does not reach
};

/// Colours of the sky (r, g, b from 0 to 1) around someone on the surface.
struct SkyColors {
    Vec3 zenith;
    Vec3 horizon;
    Vec3 glow;  ///< added near the horizon, towards the star
};

/// With the star at this height over the horizon, as a difference of sines:
/// blue by day, red towards the star as it rises and sets, dark by night.
[[nodiscard]] SkyColors sky_colors(double star_height, const AirLook& look = {});

/// Those of the deep planet's sky, with the sun at this height over the
/// horizon (a sine), under clouds that cover this share of it (0 … 1): day
/// with the sun from 2° over the horizon, so the sky keeps its light until it
/// sets, and dark when it is 6° under, the end of the civil twilight; red
/// towards it around its setting, grey under the clouds.
[[nodiscard]] SkyColors deep_sky_colors(double sun_height, double overcast);

/// The share of daylight of deep_sky_colors(): 0 at night, 1 by day.
[[nodiscard]] double deep_daylight(double sun_height);

/// The mean over a day, for a latitude and a declination of the star given by
/// their sines. `flux_scale`: the star's flux over that at its mean distance.
/// Blue wherever the star rises well over the horizon, dark in the polar night.
[[nodiscard]] SkyColors daily_mean_sky_colors(double sin_latitude, double sin_declination, double flux_scale);

/// Air that thins out with the height, exponentially. Distances as the planet's.
struct Atmosphere {
    double floor = 0.0;       ///< radius where `extinction` is measured
    double thickness = 1.0;   ///< it is e times thinner this much higher
    double extinction = 0.0;  ///< per unit of distance

    /// That of a planet whose ground goes from the `lowest` radius to the
    /// `highest`. `haze`: see AirLook.
    [[nodiscard]] static Atmosphere over(double lowest, double highest, double haze = AirLook{}.haze);

    /// How far under the horizontal the horizon is seen from this radius, as
    /// the sine of the angle: a lot, on so small a planet. Up to kMaxDip, for who flies.
    [[nodiscard]] double horizon_dip(double radius) const;
    static constexpr double kMaxDip = 0.3;

    /// Optical depth between two points: the light that is left is exp(-depth).
    /// The shaders work out the same.
    [[nodiscard]] double depth(const Vec3& from, const Vec3& to) const;
};

}  // namespace sphorex::viewer
