// Tests of the viewer's clock (no window or GPU required).
#include "clock.hpp"
#include "test_framework.hpp"

using namespace sphorex::viewer;

namespace {

/// The slowest position at which the weather no longer moves.
double too_fast_for_the_weather() {
    double position = 0.0;
    while (TimeSpeed::days_per_second(position) <= kWeatherDaysPerSecond) position += 1.0;
    return position;
}

}  // namespace

TEST_CASE(time_speed_is_logarithmic) {
    CHECK(TimeSpeed::days_per_second(0.0) == 0.0);
    CHECK_NEAR(TimeSpeed::days_per_second(1.0), 1.0 / 1440.0, 1e-12);
    CHECK_NEAR(TimeSpeed::days_per_second(TimeSpeed::kMaxPosition), 100.0, 1e-9);
    const double ratio = TimeSpeed::days_per_second(11.0) / TimeSpeed::days_per_second(10.0);
    CHECK(ratio > 1.0);
    CHECK_NEAR(TimeSpeed::days_per_second(81.0) / TimeSpeed::days_per_second(80.0), ratio, 1e-9);
    CHECK(TimeSpeed::format(0.0) == "stopped");
    CHECK(TimeSpeed::format(1.0) == "1.0 min/s");
    CHECK(TimeSpeed::format(TimeSpeed::kDefaultPosition).find("h/s") != std::string::npos);
    CHECK(TimeSpeed::format(TimeSpeed::kMaxPosition) == "100.0 days/s");
}

TEST_CASE(clock_runs_at_its_speed) {
    SimClock clock(40.0);
    CHECK(clock.days() == 40.0 && clock.weather_days() == 40.0);
    CHECK(clock.speed() == TimeSpeed::kDefaultPosition);
    clock.advance(2.0);
    CHECK_NEAR(clock.days(), 40.0 + 2.0 * TimeSpeed::days_per_second(clock.speed()), 1e-12);
    CHECK(clock.weather_days() == clock.days());
    clock.set_speed(0.0);
    const double stopped = clock.days();
    clock.advance(100.0);
    CHECK(clock.days() == stopped && clock.weather_days() == stopped);
}

TEST_CASE(clock_pauses_and_goes_on) {
    SimClock clock(0.0, 70.0);
    clock.toggle_pause();
    CHECK(clock.speed() == 0.0);
    clock.toggle_pause();
    CHECK(clock.speed() == 70.0);
    // It goes on at the last speed it was paused at, not at the first.
    clock.set_speed(30.0);
    clock.toggle_pause();
    clock.toggle_pause();
    CHECK(clock.speed() == 30.0);
    // Stopped from the start, there is no speed to go back to.
    SimClock still(0.0, 0.0);
    still.toggle_pause();
    CHECK(still.speed() == TimeSpeed::kDefaultPosition);
}

TEST_CASE(clock_holds_the_weather_when_the_days_fly_by) {
    const double fast = too_fast_for_the_weather();
    SimClock clock(10.0, fast);
    CHECK(!clock.storm_days());
    const long long no_storms = clock.storm_hour();
    clock.advance(5.0);
    CHECK(clock.days() > 20.0 && clock.weather_days() == 10.0);
    CHECK(clock.storm_hour() == no_storms);
    // Slower, the weather goes on from where it was held.
    clock.set_speed(fast - 1.0);
    CHECK(clock.storm_days() == 10.0);
    CHECK(clock.storm_hour() == 240 && clock.storm_hour() != no_storms);
    const double days = clock.days();
    clock.advance(1.0);
    CHECK(clock.weather_days() > 10.0);
    CHECK_NEAR(clock.weather_days() - 10.0, clock.days() - days, 1e-9);
    // Its storms show while the time is stopped too.
    clock.set_speed(0.0);
    CHECK(clock.storm_days() == clock.weather_days());
}

TEST_CASE(clock_tells_the_hour_of_the_storms) {
    CHECK(SimClock(1.0).storm_hour() == 24);
    CHECK(SimClock(1.0 + 0.9 / 24.0).storm_hour() == 24);
    CHECK(SimClock(1.0 + 1.1 / 24.0).storm_hour() == 25);
    CHECK(SimClock(-0.5 / 24.0).storm_hour() == -1);
}
