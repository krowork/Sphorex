// Tests of the winds, the water cycle and the climate under its clouds.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::clouds;
using namespace sphorex::star;
using namespace sphorex_test;

TEST_CASE(precipitation_conserves_the_water) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    CHECK(pr.samples_per_year() == m.samples_per_year());

    // Water is conserved: what evaporates rains (the vapour barely changes
    // over the periodic year). An Earth-like amount, over land and over sea
    // (which gets more depends on where the land lies: on the Earth the sea).
    CHECK_NEAR(pr.global_precipitation_m(), pr.global_evaporation_m(), 0.02 * pr.global_evaporation_m());
    CHECK(pr.global_precipitation_m() > 0.6 && pr.global_precipitation_m() < 1.5);
    CHECK(pr.land_precipitation_m() > 0.4 && pr.sea_precipitation_m() > 0.4);
}

TEST_CASE(precipitation_sample_at_is_periodic) {
    const Precipitation& pr = test_world().climate.precipitation();
    const int samples = pr.samples_per_year();
    const double step = pr.year_days() / samples;
    CHECK(pr.sample_at(0.0) == 0);
    CHECK(pr.sample_at(2.5 * step) == 2);
    CHECK(pr.sample_at(pr.year_days() - 0.5 * step) == samples - 1);
    CHECK(pr.sample_at(pr.year_days() + 2.5 * step) == 2);
    CHECK(pr.sample_at(-0.5 * step) == samples - 1);
}

TEST_CASE(precipitation_thermal_equator_follows_the_seasons) {
    const Precipitation& pr = test_world().climate.precipitation();
    // The thermal equator follows the seasons: over the year it crosses the
    // equator and goes a few degrees (how far each way depends on the land).
    double south = 1.0;
    double north = -1.0;
    for (int k = 0; k < pr.samples_per_year(); ++k) {
        south = std::min(south, pr.thermal_equator(k));
        north = std::max(north, pr.thermal_equator(k));
    }
    CHECK(south < -1.0 * kPi / 180.0 && north > 1.0 * kPi / 180.0 && north - south > 3.0 * kPi / 180.0);
}

TEST_CASE(precipitation_falls_in_belts) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // Wet tropics, dry subtropics, wetter mid-latitudes.
    auto annual = [&](std::size_t i) { return pr.annual_precipitation_m(i); };
    const double tropics = band_mean(m, 0.0, 10.0, annual);
    const double subtropics = band_mean(m, 25.0, 38.0, annual);
    const double mid = band_mean(m, 48.0, 65.0, annual);
    CHECK(tropics > 2.5 * subtropics);
    CHECK(mid > 1.3 * subtropics);
}

TEST_CASE(precipitation_belts_that_move_less_leave_drier_subtropics) {
    const ClimateMap& m = test_world().climate.map();
    const StarSystem& earth = test_world().star;
    auto with_shift = [&](double shift) {
        PrecipitationParams p;
        p.belt_shift = shift;
        return Precipitation(m, earth, p);
    };
    const Precipitation still = with_shift(0.0);
    const Precipitation moving = with_shift(1.0);
    for (int k = 0; k < still.samples_per_year(); ++k) CHECK(still.thermal_equator(k) == 0.0);
    auto subtropics = [&](const Precipitation& pr) {
        return band_mean(m, 18.0, 32.0, [&](std::size_t i) { return pr.annual_precipitation_m(i); });
    };
    // (The monsoons bring the subtropics some rain however far the belts move.)
    CHECK(subtropics(test_world().climate.precipitation()) < 0.9 * subtropics(moving));
    CHECK(subtropics(still) < subtropics(test_world().climate.precipitation()));
    CHECK_THROWS(with_shift(1.1));
    CHECK_THROWS(with_shift(-0.1));
}

TEST_CASE(precipitation_trade_winds_and_westerlies) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // Trade winds blow from the east, the westerlies from the west.
    const std::vector<SurfaceCell> cells = surface_cells(m.mesh_depth());
    auto eastward = [&](std::size_t i) {
        const Vec3 east = tangent_frame(cells[i].quad.centroid()).east;
        double sum = 0.0;
        for (int k = 0; k < pr.samples_per_year(); ++k) sum += dot(pr.wind().sample(k, i), east);
        return sum / pr.samples_per_year();
    };
    CHECK(band_mean(m, 8.0, 22.0, eastward) < -1.0);
    CHECK(band_mean(m, 38.0, 55.0, eastward) > 1.0);
}

TEST_CASE(precipitation_stays_physical) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // Rates and states stay physical; snow is part of the precipitation.
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        CHECK(pr.annual_precipitation_m(i) >= 0.0);
        CHECK(pr.annual_snowfall_m(i) <= pr.annual_precipitation_m(i) + 1e-12);
        for (int k = 0; k < pr.samples_per_year(); k += 7) {
            CHECK(pr.vapor().sample(k, i) >= 0.0);
            CHECK(pr.cloud_water().sample(k, i) >= 0.0);
            CHECK(pr.cloud_cover().sample(k, i) >= 0.0 && pr.cloud_cover().sample(k, i) <= 1.0);
            CHECK(pr.soil().sample(k, i) >= 0.0 && pr.soil().sample(k, i) <= 1.0);
            CHECK(std::abs(dot(pr.wind().sample(k, i), pr.wind().sample(k, i))) <= 4.0 * 8.0 * 8.0 + 1e-9);
        }
    }
    auto annual = [&](std::size_t i) { return pr.annual_precipitation_m(i); };
    CHECK(band_mean(m, 80.0, 90.1, [&](std::size_t i) { return pr.annual_snowfall_m(i); }) > 0.0 ||
          band_mean(m, 80.0, 90.1, annual) < 0.05);
    CHECK_NEAR(pr.precipitation().at(pr.year_days() * 3.0 + 1.0, 5), pr.precipitation().at(1.0, 5), 1e-12);
}

TEST_CASE(precipitation_cloud_cover) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // Clouds: overcast under the thermal equator and the storm tracks, clearer
    // under the subtropical highs.
    auto cover = [&](std::size_t i) { return pr.annual_cloud_cover(i); };
    CHECK(pr.global_cloud_cover() > 0.35 && pr.global_cloud_cover() < 0.8);
    CHECK(band_mean(m, 0.0, 10.0, cover) > band_mean(m, 25.0, 38.0, cover) + 0.15);
    CHECK(band_mean(m, 48.0, 65.0, cover) > band_mean(m, 25.0, 38.0, cover) + 0.1);
    CHECK_NEAR(pr.cloud_cover_of(PrecipitationParams{}.cloud_cover_mm), 1.0 - std::exp(-1.0), 1e-12);
    CHECK(pr.cloud_cover_of(0.0) == 0.0);
    CHECK(pr.cloud_cover().field(3.0).size() == m.cell_count());
    CHECK_NEAR(pr.cloud_cover().at(pr.year_days() + 2.0, 9), pr.cloud_cover().at(2.0, 9), 1e-12);
}

TEST_CASE(precipitation_winds_aloft) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // The clouds are carried by a faster wind than the vapour.
    const PrecipitationParams defaults;
    const Vec3 carried = pr.cloud_wind_sample(10, 7) - pr.wind().sample(10, 7) * defaults.cloud_wind_scale -
                         pr.wind_shear_sample(10, 7) * Precipitation::kCloudLevelKm;
    CHECK(carried.length() < 1e-12);
    // The wind aloft: westerlies that grow with height in the mid-latitudes
    // to a jet, and next to no shear on the equator.
    auto aloft = [&](double height_km) {
        return [&pr, &m, height_km](std::size_t i) {
            const Vec3 east = tangent_frame(m.mesh().centroid(i)).east;
            double sum = 0.0;
            for (int k = 0; k < pr.samples_per_year(); ++k) sum += dot(pr.wind_aloft_sample(k, i, height_km), east);
            return sum / pr.samples_per_year();
        };
    };
    const double jet = band_mean(m, 30.0, 55.0, aloft(10.0));
    CHECK(jet > 15.0 && jet < 45.0);
    CHECK(jet > band_mean(m, 30.0, 55.0, aloft(1.0)) + 8.0);
    CHECK(std::abs(band_mean(m, 0.0, 6.0, aloft(10.0)) - band_mean(m, 0.0, 6.0, aloft(0.0))) < 5.0);
    CHECK_THROWS(pr.wind_aloft_field(3.0, std::vector<double>(3, 1.0)));
}

TEST_CASE(precipitation_read_at_the_columns) {
    const ColumnPlanet& planet = *test_world().planet;
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // Columns read the cells' field, within its neighbourhood's range.
    for (ColumnIndex c{0}; c < planet.columns().size(); c += 101) {
        const double v = m.column_field(c, pr.annual_precipitation_m());
        CHECK(v >= 0.0);
    }
    CHECK_THROWS(m.column_field(ColumnIndex{0}, std::vector<double>(3, 1.0)));
}

TEST_CASE(precipitation_warm_start) {
    const ClimateMap& m = test_world().climate.map();
    const StarSystem& earth = test_world().star;
    const Precipitation& pr = test_world().climate.precipitation();
    // A warm start gives the same year.
    const Precipitation again(m, earth, PrecipitationParams{}, &pr);
    CHECK_NEAR(again.global_precipitation_m(), pr.global_precipitation_m(), 0.02 * pr.global_precipitation_m());
}

TEST_CASE(precipitation_autoconversion) {
    const ClimateMap& m = test_world().climate.map();
    const StarSystem& earth = test_world().star;
    const Precipitation& pr = test_world().climate.precipitation();
    // Clouds that hold more water before they rain are thicker and wider,
    // and the water still balances.
    PrecipitationParams heavy;
    heavy.autoconversion_mm = 0.6;
    const Precipitation thick(m, earth, heavy, &pr);
    CHECK(thick.global_cloud_cover() > pr.global_cloud_cover() + 0.05);
    CHECK_NEAR(thick.global_precipitation_m(), thick.global_evaporation_m(), 0.03 * thick.global_evaporation_m());
}

TEST_CASE(precipitation_steep_vapour_stays_finite) {
    // Air that holds next to nothing in the cold and a flood in the heat.
    PrecipitationParams p;
    p.vapor_per_k = 5.0;
    const Precipitation pr(test_world().climate.map(), test_world().star, p);
    for (int k = 0; k < pr.samples_per_year(); ++k) {
        for (std::size_t i = 0; i < pr.cell_count(); ++i) {
            CHECK(std::isfinite(pr.precipitation().sample(k, i)) && std::isfinite(pr.vapor().sample(k, i)));
            CHECK(pr.cloud_cover().sample(k, i) >= 0.0 && pr.cloud_cover().sample(k, i) <= 1.0);
        }
    }
}

TEST_CASE(precipitation_polar_highs_fade_in_summer) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // The air sinks over the north pole in its winter more than in its
    // summer, and the polar skies stay about half clouded.
    auto north = [&](int k, const auto& field) {
        return band_mean(m, 75.0, 90.0, [&](MeshCellIndex i) { return m.cell_latitude(i) > 0.0 ? field.sample(k, i) : 0.0; });
    };
    auto cap = [&](int k, const auto& field) {
        return band_mean(m, 75.0, 90.0, [&](MeshCellIndex i) { return field.sample(k, i); });
    };
    int summer = 0, winter = 0;
    for (int k = 0; k < pr.samples_per_year(); ++k) {
        if (pr.thermal_equator(k) > pr.thermal_equator(summer)) summer = k;
        if (pr.thermal_equator(k) < pr.thermal_equator(winter)) winter = k;
    }
    CHECK(north(winter, pr.ascent()) < north(summer, pr.ascent()));
    double cover = 0.0;
    for (int k = 0; k < pr.samples_per_year(); ++k) cover += cap(k, pr.cloud_cover()) / pr.samples_per_year();
    CHECK(cover > 0.35);
    // A full high all year sinks more and dries the cap's sky.
    PrecipitationParams full = pr.params();
    full.polar_high = 1.0;
    const Precipitation dry(m, test_world().star, full);
    double dry_cover = 0.0;
    for (int k = 0; k < dry.samples_per_year(); ++k) dry_cover += cap(k, dry.cloud_cover()) / dry.samples_per_year();
    CHECK(dry_cover < cover);
}

TEST_CASE(precipitation_rejects_invalid_parameters) {
    const ClimateMap& m = test_world().climate.map();
    const StarSystem& earth = test_world().star;
    PrecipitationParams bad;
    bad.condensation_humidity = 1.5;
    CHECK_THROWS(Precipitation(m, earth, bad));
    bad = PrecipitationParams{};
    bad.polar_high = 1.5;
    CHECK_THROWS(Precipitation(m, earth, bad));
    bad = PrecipitationParams{};
    bad.evaporation_days = 0.0;
    CHECK_THROWS(Precipitation(m, earth, bad));
    bad = PrecipitationParams{};
    bad.precipitation_hours = 0.0;
    CHECK_THROWS(Precipitation(m, earth, bad));
    bad = PrecipitationParams{};
    bad.cloud_cover_mm = 0.0;
    CHECK_THROWS(Precipitation(m, earth, bad));
    bad = PrecipitationParams{};
    bad.mixing_m2_per_s = 1.01e7;
    CHECK_THROWS(Precipitation(m, earth, bad));
    bad = PrecipitationParams{};
    bad.storm_ascent_mm_s = -1.0;
    CHECK_THROWS(Precipitation(m, earth, bad));
}

TEST_CASE(precipitation_surface_humidity) {
    const ClimateMap& m = test_world().climate.map();
    const Precipitation& pr = test_world().climate.precipitation();
    // Near the ground the air is at least as damp as the column; over open
    // sea it is about kSurfaceHumidity, over dry land as dry as the column.
    double open_sea = 0.0, sea_cells = 0.0;
    for (int k = 0; k < pr.samples_per_year(); k += 7) {
        for (const MeshCellIndex i : m.cells()) {
            const double column = pr.humidity().sample(k, i);
            const double surface = pr.surface_humidity().sample(k, i);
            CHECK(surface >= column - 1e-12 && surface <= std::max(column, Precipitation::kSurfaceHumidity) + 1e-12);
            if (m.land_fraction(i) == 1.0 && pr.soil().sample(k, i) == 0.0) CHECK_NEAR(surface, column, 1e-12);
            if (m.land_fraction(i) == 0.0 && m.sea_ice().sample(k, i) == 0.0) {
                open_sea += surface;
                sea_cells += 1.0;
            }
        }
    }
    CHECK(sea_cells > 0.0 && open_sea / sea_cells > 0.75);
}

TEST_CASE(precipitation_storms_rain_past_the_hadley_cells) {
    const ClimateMap& m = test_world().climate.map();
    const StarSystem& earth = test_world().star;
    const Precipitation& pr = test_world().climate.precipitation();
    // The storms lift the air of the mid-latitudes, never within the Hadley
    // cells; without them the storm tracks are drier and the deserts not.
    const double hadley = pr.hadley_edge_deg() * kPi / 180.0;
    for (int k = 0; k < pr.samples_per_year(); k += 5) {
        for (const MeshCellIndex i : m.cells()) {
            const double from_equator = std::abs(m.cell_latitude(i) - pr.thermal_equator(k));
            CHECK(pr.storm_ascent_sample(k, i) >= 0.0);
            if (from_equator < hadley - 5.0 * kPi / 180.0) CHECK(pr.storm_ascent_sample(k, i) == 0.0);
        }
    }
    auto storms = [&](std::size_t i) {
        double sum = 0.0;
        for (int k = 0; k < pr.samples_per_year(); ++k) sum += pr.storm_ascent_sample(k, i);
        return sum;
    };
    CHECK(band_mean(m, 40.0, 60.0, storms) > 0.0);
    PrecipitationParams calm;
    calm.storm_ascent_mm_s = 0.0;
    const Precipitation still(m, earth, calm);
    auto annual = [](const Precipitation& p) { return [&p](std::size_t i) { return p.annual_precipitation_m(i); }; };
    CHECK(band_mean(m, 40.0, 60.0, annual(pr)) > 1.15 * band_mean(m, 40.0, 60.0, annual(still)));
    CHECK(band_mean(m, 15.0, 25.0, annual(pr)) < 1.3 * band_mean(m, 15.0, 25.0, annual(still)));
}

TEST_CASE(precipitation_strongest_mixing_conserves_the_water) {
    PrecipitationParams p;
    p.mixing_m2_per_s = 1e7;  // the most it takes
    const Precipitation pr(test_world().climate.map(), test_world().star, p);
    CHECK_NEAR(pr.global_precipitation_m(), pr.global_evaporation_m(), 0.02 * pr.global_evaporation_m());
}

TEST_CASE(precipitation_thick_clouds_conserve_the_water) {
    // Clouds that hold far more water than the air, and dissolve in less than
    // a sub-step: they give it no more than they have.
    auto balances = [](double dissipation_hours, double precipitation_hours, double autoconversion_mm) {
        PrecipitationParams p;
        p.cloud_dissipation_hours = dissipation_hours;
        p.precipitation_hours = precipitation_hours;
        p.autoconversion_mm = autoconversion_mm;
        const Precipitation pr(test_world().climate.map(), test_world().star, p);
        CHECK_NEAR(pr.global_precipitation_m(), pr.global_evaporation_m(), 0.002 * pr.global_evaporation_m());
    };
    balances(1.0, 6.0, 0.15);
    balances(1.0, 24.0, 1.0);
    balances(12.0, 240.0, 0.15);
    balances(12.0, 3.0, 100.0);
}

TEST_CASE(climate_under_its_own_clouds) {
    const ColumnPlanet& planet = *test_world().planet;
    const StarSystem& earth = test_world().star;
    const ClimateMap& m = test_world().climate.map();
    // The climate under its own clouds: the overcast storm tracks cool, the
    // clear subtropics warm (the deep towers of the tropics shade about as
    // much as they hold back, as on the Earth), and the water cycle is that
    // of the climate returned.
    PrecipitationParams none;
    none.feedback_passes = 0;
    const climate::SurfaceClimate plain = solve_cloudy_climate(planet, earth, test_climate_params(), none);
    CHECK(!plain.map().has_clouds());
    const climate::SurfaceClimate cloudy = solve_cloudy_climate(planet, earth, test_climate_params(), PrecipitationParams{});
    CHECK(cloudy.map().has_clouds());
    CHECK(cloudy.precipitation().cell_count() == cloudy.map().cell_count());
    auto mean_t = [](const ClimateMap& c) { return [&c](MeshCellIndex i) { return c.cell_annual_mean(i); }; };
    CHECK(band_mean(m, 45.0, 65.0, mean_t(cloudy.map())) < band_mean(m, 45.0, 65.0, mean_t(plain.map())) - 0.5);
    CHECK(band_mean(m, 10.0, 30.0, mean_t(cloudy.map())) > band_mean(m, 10.0, 30.0, mean_t(plain.map())) + 0.3);
    CHECK_NEAR(cloudy.map().global_annual_mean_temperature(), plain.map().global_annual_mean_temperature(), 3.0);
    CHECK_NEAR(cloudy.precipitation().global_precipitation_m(), cloudy.precipitation().global_evaporation_m(),
               0.03 * cloudy.precipitation().global_evaporation_m());
    // Going on from it starts under its clouds: one pass, the same climate.
    const climate::SurfaceClimate again_cloudy = solve_cloudy_climate(planet, earth, test_climate_params(), PrecipitationParams{}, cloudy);
    CHECK(again_cloudy.map().has_clouds());
    CHECK_NEAR(again_cloudy.map().global_annual_mean_temperature(), cloudy.map().global_annual_mean_temperature(), 0.5);
}

TEST_CASE(cloudy_climate_holds_models_that_match) {
    const TestWorld& world = test_world();
    CHECK(!climate::SurfaceClimate{} && climate::SurfaceClimate{}.shared_map() == nullptr);
    CHECK(world.climate && world.climate != climate::SurfaceClimate{});
    CHECK(world.climate == climate::SurfaceClimate(world.climate.shared_map(), world.climate.shared_precipitation()));
    CHECK_THROWS(climate::SurfaceClimate(world.climate.shared_map(), nullptr));
    CHECK_THROWS(climate::SurfaceClimate(nullptr, world.climate.shared_precipitation()));
    // On another mesh, or with other samples of the year.
    ClimateParams coarser = test_climate_params();
    --coarser.grid_depth;
    CHECK_THROWS(climate::SurfaceClimate(std::make_shared<const ClimateMap>(*world.planet, world.star, coarser),
                               world.climate.shared_precipitation()));
    ClimateParams fewer = test_climate_params();
    fewer.steps_per_year /= 2;
    CHECK_THROWS(climate::SurfaceClimate(std::make_shared<const ClimateMap>(*world.planet, world.star, fewer),
                               world.climate.shared_precipitation()));
}

TEST_CASE(yearly_field_between_its_samples) {
    // Four samples of a year of 40 days: states at 0, 10, 20 and 30, or means
    // that stand for 5, 15, 25 and 35.
    for (const SampleKind kind : {SampleKind::State, SampleKind::Mean}) {
        YearlyField<double> f(4, 2, 40.0, kind);
        CHECK(f.samples().size() == 8u && f.at(13.0, 1) == 0.0);
        for (int k = 0; k < 4; ++k) f.sample(k, 1) = k;
        const double first = kind == SampleKind::State ? 0.0 : 5.0;
        for (int k = 0; k < 4; ++k) CHECK_NEAR(f.at(first + 10.0 * k, 1), k, 1e-12);
        CHECK_NEAR(f.at(first + 12.5, 1), 1.25, 1e-12);
        CHECK_NEAR(f.at(first + 35.0, 1), 1.5, 1e-12);  // from the last to the first
        CHECK_NEAR(f.at(first + 12.5 - 80.0, 1), 1.25, 1e-12);
        const std::vector<double> all = f.field(first + 12.5);
        CHECK(all.size() == 2u && all[0] == 0.0 && all[1] == f.at(first + 12.5, 1));
        CHECK(f.samples()[3] == 1.0);  // sample 1 of cell 1
    }
    CHECK(YearlyField<Vec3>{}.field(3.0).empty());
}
