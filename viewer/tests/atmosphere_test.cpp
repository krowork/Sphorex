// Tests of the air that the surface camera sees (no window or GPU required).
#include "atmosphere.hpp"
#include "test_framework.hpp"

#include <sphorex/math_geo.hpp>

#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

double brightness(const Vec3& color) { return (color.x + color.y + color.z) / 3.0; }

}  // namespace

TEST_CASE(sky_is_blue_by_day_and_dark_by_night) {
    for (const double height : {0.4, 0.7, 1.0}) {
        const SkyColors day = sky_colors(height);
        CHECK(day.zenith.z > 1.5 * day.zenith.y && day.zenith.y > day.zenith.x);
        CHECK(brightness(day.horizon) > brightness(day.zenith));
        CHECK(brightness(day.glow) < 1.0e-3);
    }
    for (const double height : {-0.4, -1.0}) {
        const SkyColors night = sky_colors(height);
        CHECK(brightness(night.zenith) < 0.05 && brightness(night.horizon) < 0.05);
        CHECK(brightness(night.glow) < 1.0e-3);
    }
}

TEST_CASE(sky_darkens_little_by_little_as_the_star_sets) {
    double before = brightness(sky_colors(1.0).zenith);
    for (double height = 0.99; height > -1.0; height -= 0.01) {
        const double now = brightness(sky_colors(height).zenith);
        CHECK(now <= before && before - now < 0.03);
        before = now;
    }
    const SkyColors sunset = sky_colors(0.0);
    CHECK(sunset.glow.x > 2.0 * sunset.glow.y && sunset.glow.y > sunset.glow.z);
}

TEST_CASE(daily_mean_sky_is_dark_only_in_the_polar_night) {
    const double tilt = std::sin(0.4);
    CHECK(brightness(daily_mean_sky_colors(0.0, 0.0, 1.0).zenith) > 0.3);
    CHECK(brightness(daily_mean_sky_colors(1.0, tilt, 1.0).zenith) > 0.3);
    CHECK(brightness(daily_mean_sky_colors(1.0, -tilt, 1.0).zenith) < 0.05);
}

TEST_CASE(air_dims_more_the_farther_and_the_lower) {
    const double lowest = 0.95, highest = 1.0;
    const Atmosphere air = Atmosphere::over(lowest, highest);
    const Vec3 eye{0.0, 0.0, 0.96};
    CHECK(air.depth(eye, eye) == 0.0);
    double before = 0.0;
    for (double x = 0.01; x < 0.3; x += 0.01) {
        const double depth = air.depth(eye, {x, 0.0, 0.96});
        CHECK(depth > before);
        before = depth;
    }
    CHECK(air.depth({0.0, 0.0, 0.99}, {0.1, 0.0, 0.99}) < air.depth(eye, {0.1, 0.0, 0.96}));
    // The same both ways, and no jump where the heights are the same.
    const Vec3 peak{0.1, 0.0, 0.98};
    CHECK(std::abs(air.depth(eye, peak) - air.depth(peak, eye)) < 1.0e-12);
    CHECK(std::abs(air.depth(eye, {0.0, 0.001, 0.96 + 4.9e-5}) - air.depth(eye, {0.0, 0.001, 0.96 + 5.1e-5})) < 1.0e-4);
    // Straight down from orbit the ground is still seen.
    CHECK(air.depth({0.0, 0.0, 3.0}, {0.0, 0.0, lowest}) < 1.0);
}

TEST_CASE(horizon_dips_as_the_eye_rises) {
    const Atmosphere air = Atmosphere::over(0.95, 1.0);
    CHECK(air.horizon_dip(0.95) == 0.0 && air.horizon_dip(0.9) == 0.0);
    const double dip = air.horizon_dip(0.96);
    // The sight line that goes down so much grazes the ball of the floor.
    CHECK(std::abs(0.96 * std::sqrt(1.0 - dip * dip) - 0.95) < 1.0e-12);
    CHECK(air.horizon_dip(0.97) > dip);
    CHECK(air.horizon_dip(3.0) == Atmosphere::kMaxDip);
}

TEST_CASE(air_look_changes_the_twilight_the_glow_and_the_haze) {
    AirLook look;
    look.twilight_deg = 20.0;
    CHECK(brightness(sky_colors(-0.2, look).zenith) > brightness(sky_colors(-0.2).zenith));
    look.sunset = 0.0;
    CHECK(brightness(sky_colors(0.0, look).glow) == 0.0);
    const Vec3 eye{0.0, 0.0, 0.96}, far{0.1, 0.0, 0.96};
    CHECK(Atmosphere::over(0.95, 1.0, 0.0).depth(eye, far) == 0.0);
    CHECK(Atmosphere::over(0.95, 1.0, 6.0).depth(eye, far) > Atmosphere::over(0.95, 1.0).depth(eye, far));
}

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
