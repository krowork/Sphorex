#include "scene/calendar.hpp"

#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace sphorex::viewer {

namespace {

constexpr double kTau = 2.0 * std::numbers::pi;
constexpr double kDeg = 180.0 / std::numbers::pi;

double longitude(const Vec3& v) { return std::atan2(v.y, v.x); }

/// An angle in [0, 2π).
double wrapped(double a) {
    a = std::fmod(a, kTau);
    return a < 0.0 ? a + kTau : a;
}

/// An angle in [−π, π).
double centred(double a) { return wrapped(a + 0.5 * kTau) - 0.5 * kTau; }

}  // namespace

const char* season_name(Season season) {
    switch (season) {
        case Season::Spring: return "spring";
        case Season::Summer: return "summer";
        case Season::Autumn: return "autumn";
        case Season::Winter: return "winter";
    }
    return "";
}

CalendarDate calendar_date(const star::StarSystem& star, double t_days, const Vec3& place) {
    CalendarDate d;
    const double year = star.year_days();
    const double year_index = std::floor(t_days / year);
    d.year = static_cast<long long>(year_index);
    const double in_year = t_days - year_index * year;
    const double month_days = year / 12.0;
    const int month = std::min(11, static_cast<int>(in_year / month_days));
    d.month = month + 1;
    // Days of the planet; of the Earth if it always shows the star the same face.
    const double sol = star.solar_day_hours();
    const double day_days = std::isfinite(sol) ? sol / 24.0 : 1.0;
    d.day = static_cast<int>(std::floor((in_year - month * month_days) / day_days)) + 1;

    d.latitude_deg = latitude(place) * kDeg;
    d.longitude_deg = longitude(place) * kDeg;
    d.north = d.latitude_deg >= 0.0;

    // Local time from the star's hour angle. Which way the star goes over the
    // sky is read from its motion, so a retrograde spin works too.
    if (std::isfinite(sol)) {
        const double subsolar = longitude(star.star_direction(t_days));
        const double step = 1e-3 * day_days;
        const double drift = centred(longitude(star.star_direction(t_days + step)) - subsolar);
        const double past_noon = longitude(place) - subsolar;  // east of the subsolar point: afternoon
        const double angle = drift <= 0.0 ? past_noon : -past_noon;
        d.hour = 24.0 * wrapped(0.5 * kTau + angle) / kTau;
    }

    // season(): from the northern summer solstice; the south is half a year off.
    const double s = wrapped(star.season(t_days) + (d.north ? 0.0 : 0.5 * kTau));
    static constexpr Season kNorthern[] = {Season::Summer, Season::Autumn, Season::Winter, Season::Spring};
    d.season = kNorthern[std::min(3, static_cast<int>(s / (0.25 * kTau)))];
    return d;
}

std::string format_calendar(const CalendarDate& date) {
    char clock[16];
    if (date.hour) {
        const int minutes = static_cast<int>(std::floor(*date.hour * 60.0)) % (24 * 60);
        std::snprintf(clock, sizeof clock, "%02d:%02d", minutes / 60, minutes % 60);
    } else {
        std::snprintf(clock, sizeof clock, "--:--");
    }
    char b[160];
    std::snprintf(b, sizeof b, "year %lld   month %d, day %d   %s   %s (%s)   at %.1f %s, %.1f %s", date.year,
                  date.month, date.day, clock, season_name(date.season), date.north ? "north" : "south",
                  std::abs(date.latitude_deg), date.latitude_deg >= 0.0 ? "N" : "S", std::abs(date.longitude_deg),
                  date.longitude_deg >= 0.0 ? "E" : "W");
    return b;
}

}  // namespace sphorex::viewer
