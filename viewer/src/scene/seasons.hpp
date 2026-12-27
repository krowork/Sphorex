// Sphorex Viewer — the season of each place of a planet, by its temperature,
// for the colours that a theme gives its materials in each (theme.hpp).
//
// Through the year, the temperature of a place goes about its mean as a wave
// (SeasonWave): that of the climate's own year there, so the south is half a
// year off, and the coasts, slow to warm and to cool, some weeks behind. It
// is colder with the height, as the ground's biomes have it. In the warm part
// of the wave it is summer, in the cold one winter, and between the two
// spring, as it rises, or autumn, as it falls: it comes first to the heights
// and the inland, and never where it is always warm, or where the year hardly
// changes. deep.frag works it out at each pixel as season_shares() does, from
// the waves on a map (SeasonMap). Free of any windowing dependency.
#pragma once

#include <sphorex/procgen/deep_climate.hpp>
#include <sphorex/procgen/planet_models.hpp>
#include <sphorex/types.hpp>

#include <array>
#include <vector>

namespace sphorex::viewer {

/// The temperature of a place at the sea level (°C): mean_c + cosine·cos φ +
/// sine·sin φ, for φ the turn of the year (year_turn()).
struct SeasonWave {
    double mean_c = 0.0;
    double cosine = 0.0;
    double sine = 0.0;
};

/// How much of each season a place has, and of none of them (the colour of
/// all the year): 1 in all.
struct SeasonShares {
    double spring = 0.0, summer = 0.0, autumn = 0.0, winter = 0.0;
    double none = 1.0;
};

// Of the temperature (°C), for season_shares() and deep.frag alike.
/// It is summer at most from here up, and winter from here down; in a colder
/// or a warmer place, from these shares of half its swing about its mean.
inline constexpr double kSummerC = 14.0, kWinterC = 4.0;
inline constexpr double kSummerSwing = 0.5, kWinterSwing = 0.6;
/// The seasons come in as half the swing of the year goes from one to the other.
inline constexpr double kNoSeasonsC = 1.5, kSeasonsC = 4.0;

/// The cosine and the sine of the turn of the year at a time (days).
[[nodiscard]] std::array<double, 2> year_turn(double t_days, double year_days);

/// Those of a place at this height over the sea (m; under it as at it).
[[nodiscard]] SeasonShares season_shares(const SeasonWave& wave, double elevation_m, double lapse_k_per_km,
                                         const std::array<double, 2>& turn);

/// The waves of a planet by latitude and longitude: the texel (i, j) is at
/// longitude 2π (i + ½)/kWidth from the +x axis towards +y, and at the sine of
/// the latitude −1 + 2 (j + ½)/kHeight.
struct SeasonMap {
    static constexpr int kWidth = 512, kHeight = 256;
    std::vector<float> texels;  ///< mean_c, cosine and sine of each, row by row
    double lapse_k_per_km = 0.0;
    double year_days = 1.0;

    [[nodiscard]] static Vec3 direction(int i, int j);
    [[nodiscard]] SeasonWave at(int i, int j) const;
    /// In a direction (any length but 0), between the texels around it.
    [[nodiscard]] SeasonWave at(const Vec3& dir) const;
};

/// That of a planet with a climate (procgen::DeepPlanet's).
[[nodiscard]] SeasonMap make_season_map(const procgen::PlanetModels& models, const procgen::DeepClimate& climate);

}  // namespace sphorex::viewer
