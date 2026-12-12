// Sphorex Viewer — the planet's calendar and clock: the date counted from
// year 0 (the start of the simulated time), the local solar time of a place
// and the season of its hemisphere. Free of any windowing dependency, like
// scene.hpp.
#pragma once

#include "sphorex/star/star_system.hpp"
#include "sphorex/types.hpp"

#include <optional>
#include <string>

namespace sphorex::viewer {

enum class Season { Spring, Summer, Autumn, Winter };

[[nodiscard]] const char* season_name(Season season);

/// The place the calendar is read at when there is none: latitude 0 on the
/// prime meridian (the grid's +x axis), whose hemisphere is taken as north.
inline const Vec3 kReferencePlace{1.0, 0.0, 0.0};

/// A moment of the planet's calendar, at a place.
struct CalendarDate {
    long long year = 0;  ///< from 0: year 0 starts with the simulated time
    int month = 1;       ///< 1..12: twelve equal parts of the orbit
    int day = 1;         ///< 1..: the planet's solar days since the month began
    /// Local apparent solar time (hours, [0, 24)): 12 when the star crosses
    /// the meridian. None when the star stands still in the sky (tidally locked).
    std::optional<double> hour;
    Season season = Season::Spring;  ///< of the place's hemisphere
    bool north = true;               ///< the place's hemisphere (the equator counts as north)
    double latitude_deg = 0.0;
    double longitude_deg = 0.0;
};

/// The date at `t_days` at `place` (a direction of the body frame, need not be
/// unit). Astronomical seasons: the northern summer starts at its solstice,
/// and the southern hemisphere has the opposite season.
[[nodiscard]] CalendarDate calendar_date(const star::StarSystem& star, double t_days,
                                         const Vec3& place = kReferencePlace);

/// The date on one line, for the bar at the bottom of the window.
[[nodiscard]] std::string format_calendar(const CalendarDate& date);

}  // namespace sphorex::viewer
