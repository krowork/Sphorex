// Sphorex clouds — the parameters of the clouds (clouds.hpp), apart so that
// their genera (cloud_genera.hpp) and the climate solved with them
// (cloudy_climate.hpp) can take them.
#pragma once

namespace sphorex::clouds {

struct CloudParams {
    double scale_km = 1200.0;      ///< size of the largest cloud systems (> 0)
    int octaves = 6;               ///< layers of finer detail (1 … 12)
    double lifetime_hours = 120.0; ///< a pattern forms and dissolves in this (> 0)
    double softness = 0.3;         ///< width of the clouds' edges, share of the noise's spread (> 0, ≤ 1)
    double water_content_g_m3 = 0.2;  ///< water in a cloud (g/m³ = mm per km of depth, > 0)
    double lowest_base_km = 1.0;      ///< base of the lowest clouds, over the ground around them (≥ 0)
    double base_relief_km = 1.5;      ///< the bases of the single clouds lie up to this much lower or higher (≥ 0)
    double cloud_km = 300.0;          ///< size of the single clouds within the systems (≥ 0; 0 = whole systems)
    double tropopause_km = 12.0;      ///< no cloud rises above this, over the sea level (> 0)
    double rain_from_mm_day = 5.0;    ///< rain (or snow) falls where there is at least this much (mm per day, ≥ 0)
    int storms = 8;                   ///< travelling lows in each hemisphere (0 … 40; 0 = none)
    double storm_radius_km = 900.0;   ///< from a low's centre to its strongest winds (> 0)
    double storm_wind_ms = 18.0;      ///< those winds at its peak (≥ 0)
    double storm_days = 6.0;          ///< a low forms, travels and fades in this (> 0)
    double storm_air_hours = 12.0;    ///< its winds bring air from this far away (≥ 0; 0 = no warm and cold air)
    double high_depth_km = 1.0;       ///< of the high ice clouds over the others, at their mean (≥ 0; 0 = none)
    /// How much the genera change the climate, each its own way (0 … 1; 0 =
    /// every cloud as the mean deck, as the cover alone says).
    double genus_feedback = 1.0;

    friend bool operator==(const CloudParams&, const CloudParams&) = default;
};

}  // namespace sphorex::clouds
