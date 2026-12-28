// Tests of the seasons of each place, by its temperature (seasons.hpp).
#include "scene/seasons.hpp"
#include "scene/theme.hpp"
#include "test_framework.hpp"

#include <sphorex/deep_mesh.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <numbers>
#include <string>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kLapse = 6.5;

/// At this share of the year since the warmest time.
SeasonShares after_warmest(double mean_c, double half_c, double share, double elevation_m = 0.0) {
    return season_shares({mean_c, half_c, 0.0}, elevation_m, kLapse, year_turn(share, 1.0));
}
double sum(const SeasonShares& s) { return s.spring + s.summer + s.autumn + s.winter + s.none; }

}  // namespace

TEST_CASE(seasons_follow_one_another_in_a_temperate_place) {
    CHECK_NEAR(after_warmest(10.0, 10.0, 0.0).summer, 1.0, 1e-9);
    CHECK(after_warmest(10.0, 10.0, 0.27).autumn > 0.95);
    CHECK_NEAR(after_warmest(10.0, 10.0, 0.5).winter, 1.0, 1e-9);
    CHECK(after_warmest(10.0, 10.0, 0.73).spring > 0.95);
}

TEST_CASE(seasons_change_little_by_little_and_are_one_in_all) {
    for (const double mean : {-25.0, -5.0, 3.0, 10.0, 18.0, 27.0}) {
        for (const double half : {0.0, 1.0, 2.5, 6.0, 12.0, 25.0}) {
            SeasonShares before = after_warmest(mean, half, 0.0);
            for (int day = 1; day <= 365; ++day) {
                const SeasonShares now = after_warmest(mean, half, day / 365.0);
                CHECK_NEAR(sum(now), 1.0, 1e-9);
                for (const auto part : {&SeasonShares::spring, &SeasonShares::summer, &SeasonShares::autumn,
                                        &SeasonShares::winter, &SeasonShares::none}) {
                    CHECK(now.*part > -1e-9 && std::abs(now.*part - before.*part) < 0.12);
                }
                before = now;
            }
        }
    }
}

TEST_CASE(seasons_are_not_where_it_is_always_warm_or_always_the_same) {
    for (int i = 0; i < 12; ++i) {
        CHECK_NEAR(after_warmest(26.0, 6.0, i / 12.0).summer, 1.0, 1e-9);
        CHECK_NEAR(after_warmest(10.0, 1.0, i / 12.0).none, 1.0, 1e-9);
    }
    // A cold place has a summer too.
    CHECK_NEAR(after_warmest(-5.0, 14.0, 0.0).summer, 1.0, 1e-9);
}

TEST_CASE(autumn_comes_first_to_the_heights) {
    // The day the autumn has half of the colour, or more.
    const auto turned = [](double elevation_m) {
        int day = 0;
        while (day < 365 && after_warmest(12.0, 10.0, day / 365.0, elevation_m).autumn < 0.5) ++day;
        return day;
    };
    CHECK(turned(1000.0) < turned(500.0) && turned(500.0) < turned(0.0));
    CHECK(turned(0.0) - turned(1000.0) > 20 && turned(0.0) < 182);
    // Under the sea level it is as at it.
    CHECK(after_warmest(12.0, 10.0, 0.25, -500.0).autumn == after_warmest(12.0, 10.0, 0.25).autumn);
}

TEST_CASE(snow_piles_up_and_melts_as_a_year_day_by_day) {
    // Against the same rule taken in steps, over years enough to settle.
    const climate::SnowParams rule;
    constexpr double kYear = 365.0;
    constexpr int kSteps = 20;  // a day
    for (const double mean : {-3.0, 2.0, 6.0, 9.0}) {
        const SeasonWave wave{mean, 6.0, 8.0, 2.5};  // 10 K either way
        double pack = 0.0;
        for (int year = 0; year < 3; ++year) {
            for (int i = 0; i < 365 * kSteps; ++i) {
                const double t = (i + 0.5) / kSteps;
                const auto turn = year_turn(t, kYear);
                const double c = mean + wave.cosine * turn[0] + wave.sine * turn[1];
                pack = rule.snows(c) ? pack + wave.rain_mm_day / kSteps
                                     : std::max(0.0, pack - rule.melt_mm(c, 1.0 / kSteps));
                if (year == 2 && i % (10 * kSteps) == 0) {
                    CHECK_NEAR(snowpack_mm(wave, 0.0, kLapse, rule, kYear, turn), pack, 1.0);
                }
            }
        }
    }
}

TEST_CASE(snow_lies_by_the_season_and_the_height) {
    const climate::SnowParams rule;
    const auto cover = [&](double mean, double rain, double share, double elevation_m) {
        return snow_cover(snowpack_mm({mean, 10.0, 0.0, rain}, elevation_m, kLapse, rule, 365.0, year_turn(share, 1.0)));
    };
    // A winter's, gone in summer; more in the heights; none in a desert, nor
    // where it never freezes.
    CHECK(cover(5.0, 2.0, 0.55, 0.0) > 0.99 && cover(5.0, 2.0, 0.0, 0.0) == 0.0);
    CHECK(cover(12.0, 2.0, 0.5, 0.0) == 0.0 && cover(12.0, 2.0, 0.55, 1500.0) > 0.99);
    CHECK(cover(5.0, 0.0, 0.55, 0.0) == 0.0);
    // Where it never thaws it lies all the year.
    for (int i = 0; i < 12; ++i) CHECK(cover(-15.0, 1.0, i / 12.0, 0.0) == 1.0);
    // It comes and goes little by little, round the year too.
    for (const double mean : {-20.0, -8.0, 0.0, 5.0, 9.0}) {
        double before = cover(mean, 2.0, 0.0, 0.0);
        for (int i = 1; i <= 3650; ++i) {
            const double now = cover(mean, 2.0, i / 3650.0, 0.0);
            CHECK(std::isfinite(now) && std::abs(now - before) < 0.2);
            before = now;
        }
    }
}

TEST_CASE(sea_ice_is_the_climates_through_the_year) {
    procgen::PlanetConfig config;
    config.columns.depth = 5;
    config.climate.grid_depth = 3;
    const procgen::PlanetModels models = procgen::build_planet_models(config);
    const climate::ClimateMap& climate = models.climate.map();
    const SeasonMap map = make_season_map(models, procgen::DeepClimate(models));
    const std::size_t texels = std::size_t{1} * SeasonMap::kWidth * SeasonMap::kHeight;
    CHECK(map.ice.size() == texels * SeasonMap::kIceTimes);
    // As much of the sea under it, time by time, as the climate has.
    double least = 1.0, most = 0.0;
    for (int k = 0; k < SeasonMap::kIceTimes; ++k) {
        const double share = static_cast<double>(k) / SeasonMap::kIceTimes;
        double area = 0.0;
        for (int j = 0; j < SeasonMap::kHeight; ++j) {
            for (int i = 0; i < SeasonMap::kWidth; ++i) area += map.ice_at(i, j, share);
        }
        area /= static_cast<double>(texels);
        const double seas = climate.sea_ice_area(share * map.year_days);
        CHECK(area >= 0.8 * seas);  // over the land's texels too: no less
        CHECK(area < seas + climate.land_area());
        least = std::min(least, seas);
        most = std::max(most, seas);
    }
    CHECK(most > least);  // it comes and goes
    // None at the equator, and the year goes round without a jump.
    for (int i = 0; i < SeasonMap::kWidth; i += 16) CHECK(map.ice_at(i, SeasonMap::kHeight / 2, 0.3) == 0.0);
    for (int j = 0; j < SeasonMap::kHeight; j += 7) CHECK_NEAR(map.ice_at(9, j, 0.99999), map.ice_at(9, j, 0.0), 1e-3);
    CHECK_NEAR(year_share(-90.0, 360.0), 0.75, 1e-12);
    // In a direction, as at the texel there.
    CHECK_NEAR(map.ice_cover(SeasonMap::direction(40, 5), 0.6), map.ice_at(40, 5, 0.6), 1e-9);
}

TEST_CASE(season_heights_do_not_step_with_the_cells) {
    // Tops snapped to cells of 4 km, in two chunks half a cell apart: where
    // the relief is known the height is the ground's, whichever the chunk.
    for (double ground = 0.0; ground < 9000.0; ground += 370.0) {
        for (const double base : {0.0, 2000.0}) {
            const double top = base + 4000.0 * std::round((ground - base) / 4000.0);
            CHECK_NEAR(height_in_cell(top, 4000.0, ground), ground, 1e-9);
        }
    }
    // A peak the relief lacks keeps its height, to half a cell.
    CHECK(height_in_cell(8000.0, 1000.0, 500.0) == 7500.0);
}

TEST_CASE(season_map_has_the_years_of_the_climate) {
    procgen::PlanetConfig config;
    config.columns.depth = 5;
    config.climate.grid_depth = 3;  // a coarse climate keeps it quick
    const procgen::PlanetModels models = procgen::build_planet_models(config);
    const procgen::DeepClimate climate(models);
    const SeasonMap map = make_season_map(models, climate);
    CHECK(map.texels.size() == std::size_t{4} * SeasonMap::kWidth * SeasonMap::kHeight);
    CHECK(map.heights.size() == std::size_t{1} * SeasonMap::kWidth * SeasonMap::kHeight);
    CHECK(map.year_days == models.climate.map().year_days());
    // In the middle latitudes, the north is warm when the south is cold.
    const auto solstice = year_turn(models.star_system->day_of_season(0.0) + map.year_days / 12.0, map.year_days);
    int seasonal = 0, right = 0;
    for (int j = 0; j < SeasonMap::kHeight; j += 5) {
        for (int i = 0; i < SeasonMap::kWidth; i += 5) {
            const Vec3 dir = SeasonMap::direction(i, j);
            const SeasonWave wave = map.at(i, j);
            CHECK(wave.rain_mm_day >= 0.0 && wave.rain_mm_day < 100.0);
            CHECK(std::isfinite(wave.mean_c) && std::hypot(wave.cosine, wave.sine) < 60.0);
            if (std::abs(dir.z) < 0.6 || std::abs(dir.z) > 0.9 || std::hypot(wave.cosine, wave.sine) < 2.0) continue;
            ++seasonal;
            const double over = wave.cosine * solstice[0] + wave.sine * solstice[1];
            if ((over > 0.0) == (dir.z > 0.0)) ++right;
            // As far from its mean as the climate has it, about.
            CHECK(std::hypot(wave.cosine, wave.sine) < 1.5 * climate.half_range_c().at(dir) + 1.0);
        }
    }
    // Between the texels, what is between theirs; round the turn too.
    for (const auto [i, j] : {std::pair{0, 40}, {SeasonMap::kWidth - 1, 200}, {300, 128}}) {
        CHECK_NEAR(map.at(SeasonMap::direction(i, j)).mean_c, map.at(i, j).mean_c, 1e-6);
    }
    const Vec3 seam = SeasonMap::direction(0, 90) + SeasonMap::direction(SeasonMap::kWidth - 1, 90);
    CHECK_NEAR(map.at(seam).mean_c, 0.5 * (map.at(0, 90).mean_c + map.at(SeasonMap::kWidth - 1, 90).mean_c), 1e-2);
    CHECK(seasonal > 100 && right > 0.97 * seasonal);
}

TEST_CASE(the_shader_has_the_seasons_alike) {
    std::ifstream in(SPHOREX_SHADERS "/deep.frag");
    const std::string frag{std::istreambuf_iterator<char>(in), {}};
    const auto has = [&](const std::string& name, double value) {
        const std::size_t at = frag.find(name + " = ");
        CHECK(at != std::string::npos);
        CHECK_NEAR(std::stod(frag.substr(at + name.size() + 3)), value, 1e-9);
    };
    has("SUMMER_C", kSummerC);
    has("WINTER_C", kWinterC);
    has("SUMMER_SWING", kSummerSwing);
    has("WINTER_SWING", kWinterSwing);
    has("NO_SEASONS_C", kNoSeasonsC);
    has(", SEASONS_C", kSeasonsC);
    has("FIRN_YEARS", kFirnYears);
    has("BARE_MM", kBareMm);
    has("WHOLE_MM", kWholeMm);
    has("kShelteredMark", kShelteredMark);
    has("kSeaIce", static_cast<double>(terrain::DeepMaterial::SeaIce));
    has("kSnow", static_cast<double>(terrain::DeepMaterial::Snow));
}
