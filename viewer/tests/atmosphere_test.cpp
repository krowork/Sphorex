// Tests of the colours of a deep planet's sky (no window or GPU required).
#include "scene/atmosphere.hpp"
#include "test_framework.hpp"

#include <sphorex/math_geo.hpp>

#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

double brightness(const Vec3& color) { return (color.x + color.y + color.z) / 3.0; }

}  // namespace

TEST_CASE(deep_sky_keeps_its_light_until_the_sun_sets) {
    // As bright as by day with the sun 2° over the horizon, and most of it
    // as it sets.
    const double day = brightness(deep_sky_colors(0.5, 0.0).horizon);
    CHECK(brightness(deep_sky_colors(std::sin(2.0 * kPi / 180.0), 0.0).horizon) > 0.99 * day);
    CHECK(brightness(deep_sky_colors(0.0, 0.0).horizon) > 0.75 * day);
    CHECK(brightness(deep_sky_colors(-0.105, 0.0).zenith) < 0.02);
    double before = brightness(deep_sky_colors(0.5, 0.0).zenith);
    for (double height = 0.49; height > -0.5; height -= 0.01) {
        const double now = brightness(deep_sky_colors(height, 0.0).zenith);
        CHECK(now <= before && before - now < 0.05);
        before = now;
    }
    const SkyColors sunset = deep_sky_colors(0.0, 0.0);
    CHECK(sunset.glow.x > 2.0 * sunset.glow.y && sunset.glow.y > sunset.glow.z);
    CHECK(brightness(deep_sky_colors(0.5, 0.0).glow) < 1.0e-3);
}

TEST_CASE(deep_sky_is_grey_under_clouds) {
    const SkyColors clear = deep_sky_colors(0.5, 0.0), cloudy = deep_sky_colors(0.5, 1.0);
    CHECK(cloudy.zenith.z - cloudy.zenith.x < 0.5 * (clear.zenith.z - clear.zenith.x));
    CHECK(brightness(deep_sky_colors(0.0, 1.0).glow) < 1.0e-6);
}
