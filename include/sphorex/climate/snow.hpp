// Sphorex climate — when precipitation is snow, and how fast snow and ice melt.
//
// One rule for the annual snowfall of Precipitation, the ice sheets of
// Glaciation and the snowpack of Rivers: precipitation is snow where the
// surface is colder than snow_temperature_c, and above it snow and ice melt
// melt_mm_per_degree_day of water per degree-day (the degree-day rule).
#pragma once

namespace sphorex::climate {

struct SnowParams {
    /// Precipitation is snow where the surface is colder than this (°C, finite).
    double snow_temperature_c = 0.0;
    /// Snow and ice melted per degree-day above it (mm of water, ≥ 0).
    double melt_mm_per_degree_day = 4.0;

    /// Whether precipitation at this surface temperature is snow.
    [[nodiscard]] bool snows(double temperature_c) const noexcept { return temperature_c < snow_temperature_c; }
    /// Water that snow and ice would melt in `days` at this surface
    /// temperature (mm; 0 where it snows or stays at the threshold).
    [[nodiscard]] double melt_mm(double temperature_c, double days) const noexcept {
        const double above = temperature_c - snow_temperature_c;
        return above > 0.0 ? melt_mm_per_degree_day * above * days : 0.0;
    }

    friend bool operator==(const SnowParams&, const SnowParams&) = default;
};

/// Throws std::invalid_argument for parameters out of range.
void check(const SnowParams& params);

}  // namespace sphorex::climate
