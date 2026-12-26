// Tests of the planet's calendar and clock (no window or GPU required).
#include "scene/calendar.hpp"
#include "test_framework.hpp"

#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

star::StarSystem earthlike(double obliquity = 23.44) {
    star::StarSystemParams p;
    p.random = false;
    p.eccentricity = 0.0;
    p.obliquity_deg = obliquity;
    return star::StarSystem(p);
}

Vec3 at(double lat_deg, double lon_deg) {
    const double la = lat_deg * kPi / 180.0;
    const double lo = lon_deg * kPi / 180.0;
    return {std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la)};
}

/// Hours from a to b, forward round the clock.
double hours_after(double a, double b) { return std::fmod(b - a + 48.0, 24.0); }

}  // namespace

TEST_CASE(calendar_counts_years_from_zero) {
    const star::StarSystem star = earthlike();
    const double year = star.year_days();
    CHECK(calendar_date(star, 0.0).year == 0);
    CHECK(calendar_date(star, 0.0).month == 1);
    CHECK(calendar_date(star, 0.0).day == 1);
    CHECK(calendar_date(star, 0.999 * year).year == 0);
    CHECK(calendar_date(star, 0.999 * year).month == 12);
    CHECK(calendar_date(star, 2.55 * year).year == 2);
    CHECK(calendar_date(star, 2.55 * year).month == 7);
    // Days of about a day each: a month of about 30.
    const CalendarDate late = calendar_date(star, year / 12.0 - 0.5);
    CHECK(late.month == 1 && late.day >= 29 && late.day <= 31);
}

TEST_CASE(clock_follows_the_star) {
    const star::StarSystem star = earthlike();
    const double sol = star.solar_day_hours();
    for (const double t : {0.0, 10.3, 200.7}) {
        const CalendarDate here = calendar_date(star, t, at(40.0, 0.0));
        CHECK(here.hour.has_value());
        // Noon where the star is overhead.
        const Vec3 sun = star.star_direction(t);
        CHECK_NEAR(*calendar_date(star, t, sun).hour, 12.0, 1e-6);
        // A quarter turn east is six hours later.
        CHECK_NEAR(hours_after(*calendar_date(star, t, at(0.0, 0.0)).hour, *calendar_date(star, t, at(0.0, 90.0)).hour),
                   6.0, 1e-6);
        // An hour later the clock says nearly an hour more.
        const double later = *calendar_date(star, t + sol / 24.0 / 24.0, at(40.0, 0.0)).hour;
        CHECK_NEAR(hours_after(*here.hour, later), 1.0, 0.02);
    }
    // A tidally locked planet has no hours.
    star::StarSystemParams locked;
    locked.random = false;
    locked.sidereal_day_hours = 24.0 * earthlike().year_days();
    CHECK(!calendar_date(star::StarSystem(locked), 3.0).hour);
}

TEST_CASE(seasons_are_opposite_in_the_south) {
    const star::StarSystem star = earthlike();
    // The northern summer solstice, and a little later.
    const double solstice = star.day_of_season(0.0) + 1.0;
    CHECK(calendar_date(star, solstice, at(45.0, 0.0)).season == Season::Summer);
    CHECK(calendar_date(star, solstice, at(-45.0, 0.0)).season == Season::Winter);
    CHECK(calendar_date(star, solstice, kReferencePlace).season == Season::Summer);
    CHECK(calendar_date(star, solstice, kReferencePlace).north);
    const double equinox = star.day_of_season(0.5 * kPi) + 1.0;
    CHECK(calendar_date(star, equinox, at(45.0, 0.0)).season == Season::Autumn);
    CHECK(calendar_date(star, equinox, at(-45.0, 0.0)).season == Season::Spring);
    const double later = star.day_of_season(1.5 * kPi) + 1.0;
    CHECK(calendar_date(star, later, at(10.0, 0.0)).season == Season::Spring);
    CHECK(format_calendar(calendar_date(star, later, at(-10.0, -20.0))).find("autumn (south)") != std::string::npos);
}
