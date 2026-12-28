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
// the waves on a map (SeasonMap).
//
// The snow of the season (snowpack_mm()) comes from the same wave: while it is
// colder than the climate's snow temperature, what falls, the mean of the
// year's, piles up; while it is warmer it melts by the degree-day, as the
// rivers have it (climate::SnowParams). What is left where it never all melts
// is of kFirnYears winters. deep.frag lays it on what looks up to the sky.
//
// The ice on the sea is the climate's own (ClimateMap::sea_ice()): it grows
// slowly and breaks up fast, no wave of the temperature's, so the map has its
// cover at kIceTimes times of the year. Free of any windowing dependency.
#pragma once

#include <sphorex/climate/snow.hpp>
#include <sphorex/procgen/deep_climate.hpp>
#include <sphorex/procgen/planet_models.hpp>
#include <sphorex/types.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace sphorex::viewer {

/// The temperature of a place at the sea level (°C): mean_c + cosine·cos φ +
/// sine·sin φ, for φ the turn of the year (year_turn()).
struct SeasonWave {
    double mean_c = 0.0;
    double cosine = 0.0;
    double sine = 0.0;
    double rain_mm_day = 0.0;  ///< rain and snow, the mean of the year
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

/// The share of the year gone at a time (days): 0 to 1.
[[nodiscard]] double year_share(double t_days, double year_days);
/// The cosine and the sine of the turn of the year at a time (days).
[[nodiscard]] std::array<double, 2> year_turn(double t_days, double year_days);

/// Those of a place at this height over the sea (m; under it as at it).
[[nodiscard]] SeasonShares season_shares(const SeasonWave& wave, double elevation_m, double lapse_k_per_km,
                                         const std::array<double, 2>& turn);

/// Winters' leftovers a snowpack that never all melts is made of.
inline constexpr double kFirnYears = 10.0;
/// The ground shows through a snowpack under kWholeMm of water, and it is
/// bare up to kBareMm.
inline constexpr double kBareMm = 2.0, kWholeMm = 25.0;

/// The snow on the ground of a place at this height over the sea (mm of water).
[[nodiscard]] double snowpack_mm(const SeasonWave& wave, double elevation_m, double lapse_k_per_km,
                                 const climate::SnowParams& snow, double year_days,
                                 const std::array<double, 2>& turn);
/// The share of the ground that a snowpack covers.
[[nodiscard]] double snow_cover(double pack_mm);

/// The height to take the temperature at of a cell whose top is drawn at
/// `top_m`: that of the relief, within the half cell either way that the top
/// may be off the ground. So the seasons do not step with the cells as seen
/// from orbit, nor from one chunk to the next.
[[nodiscard]] double height_in_cell(double top_m, double cell_m, double relief_m);

/// The waves of a planet by latitude and longitude: the texel (i, j) is at
/// longitude 2π (i + ½)/kWidth from the +x axis towards +y, and at the sine of
/// the latitude −1 + 2 (j + ½)/kHeight.
struct SeasonMap {
    static constexpr int kWidth = 512, kHeight = 256;
    std::vector<float> texels;  ///< mean_c, cosine, sine and rain_mm_day of each, row by row
    /// The height of the plates' relief over the sea at each (m; under it, less
    /// than 0), for cells so thick that theirs is of kilometres
    /// (height_in_cell()).
    std::vector<float> heights;
    /// Times of the year the ice is given at, evenly from its start.
    static constexpr int kIceTimes = 12;
    /// The sea ice's cover at each, a map after another: 255 for all of the
    /// sea. On land, that of the seas beside it.
    std::vector<std::uint8_t> ice;
    double lapse_k_per_km = 0.0;
    double year_days = 1.0;
    climate::SnowParams snow;

    [[nodiscard]] static Vec3 direction(int i, int j);
    [[nodiscard]] SeasonWave at(int i, int j) const;
    /// The sea ice's cover (0 to 1) there at a share of the year, between the
    /// times around it.
    [[nodiscard]] double ice_at(int i, int j, double year_share) const;
    /// In a direction (any length but 0), as at().
    [[nodiscard]] double ice_cover(const Vec3& dir, double year_share) const;
    /// In a direction (any length but 0), between the texels around it.
    [[nodiscard]] SeasonWave at(const Vec3& dir) const;
};

/// That of a planet with a climate (procgen::DeepPlanet's).
[[nodiscard]] SeasonMap make_season_map(const procgen::PlanetModels& models, const procgen::DeepClimate& climate);

}  // namespace sphorex::viewer
