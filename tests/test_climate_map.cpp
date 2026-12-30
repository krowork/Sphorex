// Tests of the climate of the land and the sea.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::star;
using namespace sphorex_test;

namespace {

/// Mean seasonal range (max − min) of the mid-latitude cells that are almost
/// all land (or all sea).
double mid_latitude_range(const ClimateMap& m, bool land) {
    double sum = 0.0;
    int count = 0;
    for (const MeshCellIndex i : m.cells()) {
        const double lat = std::abs(m.cell_latitude(i)) * 180.0 / kPi;
        const double f = m.land_fraction(i);
        if (lat < 25.0 || lat > 55.0 || (land ? f < 0.9 : f > 0.1)) continue;
        sum += m.cell_annual_max(i) - m.cell_annual_min(i);
        ++count;
    }
    return count > 0 ? sum / count : 0.0;
}

}  // namespace

TEST_CASE(climate_map_land_and_sea) {
    const ColumnPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    const ClimateMap m(planet, earth, test_climate_params());
    CHECK(m.converged());
    CHECK(m.mesh_depth() == 6 && m.cell_count() == 24u * 64u);
    // The heat capacities are fixed: the periodic state balances, with the
    // ocean's heat under the sea ice, as closely as the default tolerance_k
    // lets it converge (the tests of the balance itself ask for a finer one).
    CHECK_NEAR(m.absorbed_wm2() + m.deep_ocean_wm2(), m.emitted_wm2(), 0.05);
    CHECK(m.deep_ocean_wm2() > 0.0 && m.deep_ocean_wm2() < 3.0);
    CHECK_NEAR(m.land_area(), 1.0 - planet.ocean_fraction(), 1e-9);
    double area = 0.0;
    for (const MeshCellIndex i : m.cells()) area += m.cell_area(i);
    CHECK_NEAR(area, 1.0, 1e-9);
    const double t = m.global_annual_mean_temperature();
    CHECK(t > 5.0 && t < 20.0);
    // Continentality: land has stronger seasons than the sea.
    const double land = mid_latitude_range(m, true);
    const double sea = mid_latitude_range(m, false);
    CHECK(land > 0.0 && sea > 0.0);
    CHECK(land > 1.4 * sea);

    // Columns read the mesh; land is cooled by its height, the sea is not.
    bool saw_land = false;
    bool saw_sea = false;
    for (ColumnIndex c{0}; c < planet.columns().size(); ++c) {
        const Column& col = planet.columns()[c];
        CHECK(m.column_is_land(c) == (!planet.is_sea(col)));
        CHECK(m.column_cell(c) < m.cell_count());
        const double height = std::max(0.0, col.terrain.elevation_km - planet.sea_level_km());
        if (m.column_is_land(c)) {
            saw_land = true;
            CHECK_NEAR(m.surface_temperature(40.0, c), m.temperature(40.0, c) - 6.5 * height, 1e-9);
        } else {
            saw_sea = true;
            CHECK(m.surface_temperature(40.0, c) == m.temperature(40.0, c));
        }
        if (c % 97 == 0) {
            const ClimateMap::ColumnYear y = m.column_year(c);
            CHECK(y.min <= y.mean && y.mean <= y.max);
            CHECK(y.ice_season >= 0.0 && y.ice_season <= 1.0);
            CHECK_NEAR(m.temperature(m.year_days() * 2.0, c), m.temperature(0.0, c), 1e-9);
        }
    }
    CHECK(saw_land && saw_sea);

    // Restarting from this climate converges at once to the same one.
    const ClimateMap again(planet, earth, test_climate_params(), {.warm_start = &m});
    CHECK(again.spinup_years() < m.spinup_years());
    CHECK_NEAR(again.global_annual_mean_temperature(), t, 0.01);
}

TEST_CASE(climate_map_columns_have_no_seams) {
    // With cells much larger than the columns, neighbouring columns differ
    // as little across the edges of the cells as within them.
    const ColumnPlanet planet = climate_test_planet(0.7);
    ClimateParams p = test_climate_params();
    p.grid_depth = 3;
    const ClimateMap m(planet, StarSystem(fixed_star_system()), p);
    std::vector<double> field(m.cell_count());
    for (MeshCellIndex i{0}; i < field.size(); ++i) field[i] = m.cell_annual_mean(i);
    auto seam = [&](auto&& value) {  // mean step across the edges over that within the cells
        double step[2] = {0.0, 0.0};
        double count[2] = {0.0, 0.0};
        for (ColumnIndex c{0}; c < planet.columns().size(); ++c) {
            for (const std::uint32_t n : planet.columns()[c].neighbors) {
                const ColumnIndex d{n};
                if (m.column_is_land(c) != m.column_is_land(d)) continue;
                const int across = m.column_cell(c) == m.column_cell(d) ? 0 : 1;
                step[across] += std::abs(value(c) - value(d));
                count[across] += 1.0;
            }
        }
        return step[1] / count[1] / (step[0] / count[0]);
    };
    CHECK(seam([&](ColumnIndex c) { return m.temperature(40.0, c); }) < 1.5);
    CHECK(seam([&](ColumnIndex c) { return m.column_field(c, field); }) < 1.5);
    const std::vector<double> flat(m.cell_count(), 2.5);
    for (ColumnIndex c{0}; c < planet.columns().size(); c += 31) CHECK_NEAR(m.column_field(c, flat), 2.5, 1e-12);
    // The same from a field taken to the vertices beforehand.
    const VertexField<double> at_vertices = m.mesh().at_vertices(field);
    for (ColumnIndex c{0}; c < planet.columns().size(); c += 31) {
        CHECK(m.column_vertex_field(c, at_vertices) == m.column_field(c, field));
    }
}

TEST_CASE(climate_map_aquaplanet_matches_the_zonal_model) {
    // The highest column always keeps one dry cell: an all-sea planet up to
    // a few columns.
    const ColumnPlanet planet = climate_test_planet(1.0);
    const StarSystem earth(fixed_star_system());
    // Without the ice–albedo feedback (whose ice edge is sensitive to the
    // resolution) the mesh and the latitude bands carry the same heat. The
    // zonal model has no sea ice, so neither the ocean's heat under it.
    // The zonal model has no departures from its zonal means to even out,
    // and the mesh's own (of the shapes of its cells, a kelvin or two at
    // depth 5) are evened out as fully as it evens out the latitudes.
    ClimateParams p = test_climate_params();
    p.albedo_ice = p.albedo_ocean;
    p.ocean_ice_flux_wm2 = 0.0;
    p.grid_depth = 5;
    p.anomaly_diffusion = 1.0;
    const ClimateMap m(planet, earth, p);
    const ZonalClimate z(earth, p);
    CHECK(m.land_area() < 0.01);
    CHECK_NEAR(m.global_annual_mean_temperature(), z.global_annual_mean_temperature(), 0.1);
    for (MeshCellIndex i{0}; i < m.cell_count(); i += 5) {
        const double lat = m.cell_latitude(i);
        const int band = std::clamp(static_cast<int>((lat + 0.5 * kPi) / kPi * z.bands()), 0, z.bands() - 1);
        CHECK(std::abs(m.cell_annual_mean(i) - z.annual_mean(band)) < 1.5);
    }
}

TEST_CASE(climate_map_branches_and_parameters) {
    const ColumnPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    // With bright ice the star allows a warm planet and a snowball, whose
    // sea ice stops at its maximum thickness: the deep ocean then warms it.
    ClimateParams bright = test_climate_params();
    bright.albedo_ice = 0.65;
    bright.grid_depth = 6;  // coarser, a cell at the edge of the ice may swing by mK for ever
    bright.tolerance_k = 1e-3;  // finer than the default, for the energy balance
    ClimateParams cold = bright;
    cold.initial_temperature_c = -50.0;
    const ClimateMap warm(planet, earth, bright);
    const ClimateMap snowball(planet, earth, cold);
    CHECK(warm.converged() && snowball.converged());
    CHECK(warm.permanent_ice_area() < 0.2);
    CHECK(snowball.permanent_ice_area() > 0.9);  // all but some high, dry land
    CHECK(snowball.global_annual_mean_temperature() < warm.global_annual_mean_temperature() - 30.0);
    CHECK(snowball.deep_ocean_wm2() > 0.0);
    CHECK_NEAR(snowball.absorbed_wm2() + snowball.deep_ocean_wm2(), snowball.emitted_wm2(), 0.01);
    for (MeshCellIndex i{0}; i < snowball.cell_count(); i += 7) {
        if (snowball.land_fraction(i) < 1.0) CHECK(snowball.sea_ice().sample(0, i) <= cold.sea_ice_max_m + 1e-9);
    }

    // The mesh never gets finer than the planet.
    ClimateParams fine = test_climate_params();
    fine.grid_depth = 9;
    CHECK(ClimateMap(planet, earth, fine).mesh_depth() == 7);

    ClimateParams bad = test_climate_params();
    bad.land_heat_capacity_m = 0.0;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    bad.grid_depth = 12;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    bad.albedo_land = -0.1;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    bad.thin_ice_m = 0.0;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    bad.sea_ice_max_m = 0.5;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    bad.anomaly_diffusion = 1.1;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad.anomaly_diffusion = -0.1;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    const std::vector<double> wrong_ice(3, 100.0);
    CHECK_THROWS(ClimateMap(planet, earth, bad, {.land_ice_m = wrong_ice}));
}

TEST_CASE(climate_map_continents_keep_their_seasons) {
    // The diffusion carries heat from warm latitudes to cold ones in full,
    // but evens out a continent against the seas of its latitudes only in
    // part: inland, the seasons are stronger than if it evened them out in
    // full, while the latitudes' heat is about the same.
    const ColumnPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    ClimateParams evened = test_climate_params();
    evened.anomaly_diffusion = 1.0;
    const ClimateMap apart(planet, earth, test_climate_params());
    const ClimateMap even(planet, earth, evened);
    auto inland_swing = [](const ClimateMap& m) {
        double sum = 0.0, weight = 0.0;
        for (const MeshCellIndex i : m.cells()) {
            const double lat = std::abs(m.cell_latitude(i)) * 180.0 / kPi;
            if (m.land_fraction(i) < 0.9 || lat < 25.0 || lat > 60.0) continue;
            double low = 1e9, high = -1e9;
            for (int k = 0; k < m.samples_per_year(); ++k) {
                low = std::min(low, m.land().sample(k, i));
                high = std::max(high, m.land().sample(k, i));
            }
            sum += m.cell_area(i) * (high - low);
            weight += m.cell_area(i);
        }
        return sum / weight;
    };
    std::printf("    inland 25-60 degrees: %.1f K over the year, against %.1f\n", inland_swing(apart), inland_swing(even));
    CHECK(inland_swing(apart) > 1.3 * inland_swing(even));
    CHECK_NEAR(apart.global_annual_mean_temperature(), even.global_annual_mean_temperature(), 1.0);
}

TEST_CASE(climate_map_clouds) {
    const ColumnPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    ClimateParams p = test_climate_params();
    p.grid_depth = 5;
    p.tolerance_k = 1e-3;  // finer than the default, for the energy balance
    const ClimateMap clear_sky(planet, earth, p);
    CHECK(!clear_sky.has_clouds() && clear_sky.cloud_shade_wm2() == 0.0);
    CHECK(clear_sky.cloud_cover_sample(3, MeshCellIndex{2}) == p.cloud_reference_cover);
    // The same in every snapshot and cell.
    auto everywhere = [&](double value) {
        return YearlyField<double>(p.steps_per_year, clear_sky.cell_count(), clear_sky.year_days(), SampleKind::Mean,
                                   value);
    };
    auto uniform = [&](const ClimateParams& params, double cover) {
        const YearlyField<double> clouds = everywhere(cover);
        return ClimateMap(planet, earth, params, {.warm_start = &clear_sky, .cloud_cover = &clouds});
    };

    // The reference cover changes nothing.
    const ClimateMap reference = uniform(p, p.cloud_reference_cover);
    CHECK(reference.has_clouds());
    CHECK_NEAR(reference.global_annual_mean_temperature(), clear_sky.global_annual_mean_temperature(), 0.01);
    CHECK_NEAR(reference.cloud_shade_wm2(), 0.0, 1e-9);
    CHECK_NEAR(reference.cloud_greenhouse_wm2(), 0.0, 1e-9);

    // Shade alone cools, greenhouse alone warms; together a full deck cools
    // (as Earth's clouds do) and a clear sky warms. Energy stays balanced.
    ClimateParams shade_only = p;
    shade_only.cloud_greenhouse_wm2 = 0.0;
    ClimateParams greenhouse_only = p;
    greenhouse_only.cloud_albedo = 0.0;
    const double t0 = clear_sky.global_annual_mean_temperature();
    const ClimateMap shaded = uniform(shade_only, 1.0);
    const ClimateMap blanketed = uniform(greenhouse_only, 1.0);
    const ClimateMap overcast = uniform(p, 1.0);
    const ClimateMap cloudless = uniform(p, 0.0);
    CHECK(shaded.global_annual_mean_temperature() < t0 - 3.0);
    CHECK(shaded.cloud_shade_wm2() > 10.0 && shaded.cloud_greenhouse_wm2() == 0.0);
    CHECK(blanketed.global_annual_mean_temperature() > t0 + 3.0);
    CHECK_NEAR(blanketed.cloud_greenhouse_wm2(), p.cloud_greenhouse_wm2 * (1.0 - p.cloud_reference_cover), 1e-9);
    CHECK(overcast.global_annual_mean_temperature() < t0 - 1.0);
    CHECK(cloudless.global_annual_mean_temperature() > t0 + 1.0);
    for (const ClimateMap* m : {&shaded, &blanketed, &overcast, &cloudless}) {
        CHECK(m->converged());
        CHECK_NEAR(m->absorbed_wm2() + m->deep_ocean_wm2(), m->emitted_wm2(), 0.01);
    }
    ClimateParams bad = p;
    bad.cloud_albedo = 1.0;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = p;
    bad.cloud_reference_cover = 1.5;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    const YearlyField<double> too_few(p.steps_per_year, 5, clear_sky.year_days(), SampleKind::Mean, 0.5);
    CHECK_THROWS(ClimateMap(planet, earth, p, {.cloud_cover = &too_few}));

    // The clouds' kinds: as many mean decks of shade or of greenhouse as the
    // cover changes nothing; brighter clouds cool, colder-topped ones warm.
    const YearlyField<double> half = everywhere(0.5), brighter = everywhere(0.8), dimmer = everywhere(0.2);
    auto kinds = [&](const YearlyField<double>& shade, const YearlyField<double>& greenhouse) {
        return ClimateMap(planet, earth, p,
                          {.warm_start = &clear_sky, .cloud_cover = &half, .cloud_shade = &shade, .cloud_greenhouse = &greenhouse});
    };
    const double t_half = uniform(p, 0.5).global_annual_mean_temperature();
    CHECK_NEAR(kinds(half, half).global_annual_mean_temperature(), t_half, 1e-9);
    CHECK(kinds(brighter, half).global_annual_mean_temperature() < t_half - 1.0);
    CHECK(kinds(half, brighter).global_annual_mean_temperature() > t_half + 1.0);
    CHECK(kinds(dimmer, brighter).global_annual_mean_temperature() > kinds(brighter, dimmer).global_annual_mean_temperature() + 3.0);
    CHECK_THROWS(ClimateMap(planet, earth, p, {.cloud_cover = &half, .cloud_shade = &half}));  // both, or neither
    CHECK_THROWS(ClimateMap(planet, earth, p, {.cloud_shade = &half, .cloud_greenhouse = &half}));  // with a cover
}

TEST_CASE(climate_map_sea_ice) {
    const ColumnPlanet planet = climate_test_planet(0.7);
    StarSystemParams sp = fixed_star_system();
    sp.eccentricity = 0.0;
    const StarSystem earth(sp);
    ClimateParams p = test_climate_params();
    p.grid_depth = 5;
    const ClimateMap m(planet, earth, p);
    CHECK(m.converged());
    // Sea ice grows in each hemisphere's winter and melts in its summer.
    const int steps = m.samples_per_year();
    double north_lo = 1.0, north_hi = 0.0;
    double thickest = 0.0;
    for (int k = 0; k < steps; ++k) {
        double north = 0.0;
        for (const MeshCellIndex i : m.cells()) {
            const double h = m.sea_ice().sample(k, i);
            thickest = std::max(thickest, h);
            if (m.cell_latitude(i) > 0.0) north += m.cell_area(i) * (1.0 - m.land_fraction(i)) * m.sea_ice_cover(h);
            // Ice keeps its sea at or below freezing; thin ice tends to the
            // water's freezing point (no jump as it melts out).
            if (h > 0.0) CHECK(m.sea().sample(k, i) <= 0.0);
            if (h > 0.0 && h < 0.02) CHECK(std::abs(m.sea().sample(k, i) - p.sea_freezing_c) < 1.0);
            if (h == 0.0 && m.land_fraction(i) < 1.0) CHECK(m.sea().sample(k, i) >= p.sea_freezing_c - 1e-9);
        }
        north_lo = std::min(north_lo, north);
        north_hi = std::max(north_hi, north);
    }
    CHECK(north_hi > 1.5 * north_lo + 0.005);
    CHECK(thickest > 0.3 && thickest < p.sea_ice_max_m);
    // The ocean's heat under the ice thins it and keeps it from spreading:
    // without it there is more ice, and less heat from below.
    ClimateParams no_heat = p;
    no_heat.ocean_ice_flux_wm2 = 0.0;
    const ClimateMap without(planet, earth, no_heat, {.warm_start = &m});
    double ice = 0.0;
    double ice_without = 0.0;
    for (int k = 0; k < steps; ++k) {
        ice += m.sea_ice_area(k * m.year_days() / steps);
        ice_without += without.sea_ice_area(k * m.year_days() / steps);
    }
    CHECK(ice_without > 1.2 * ice);
    CHECK(without.deep_ocean_wm2() < m.deep_ocean_wm2());
    no_heat.ocean_ice_flux_wm2 = -1.0;
    CHECK_THROWS(ClimateMap(planet, earth, no_heat));
    CHECK(m.sea_ice_area(0.0) > 0.0 && m.sea_ice_area(0.0) <= m.ice_area(0.0));
    // Columns: sea ice only at sea, and its cover counts as ice.
    for (ColumnIndex c{0}; c < planet.columns().size(); c += 3) {
        const double t = 0.1 * m.year_days();
        if (m.column_is_land(c)) {
            CHECK(m.sea_ice_thickness(t, c) == 0.0);
        } else if (m.sea_ice_thickness(t, c) > 1.0) {
            CHECK(m.ice(t, c) > 0.9);
        }
    }
    // Ice sheets on land whiten it and cool its surface by their height.
    std::vector<double> sheet(m.cell_count(), 0.0);
    MeshCellIndex land_cell{0};
    for (const MeshCellIndex i : m.cells()) {
        if (m.land_fraction(i) > m.land_fraction(land_cell)) land_cell = i;
    }
    sheet[land_cell] = 2000.0;
    const ClimateMap iced(planet, earth, p, {.warm_start = &m, .land_ice_m = sheet});
    CHECK(iced.land_ice_m(land_cell) == 2000.0);
    CHECK(iced.land_surface_sample(0, land_cell) < iced.land().sample(0, land_cell) - 6.5 * 2.0 + 1e-9);
    CHECK(iced.global_annual_mean_temperature() < m.global_annual_mean_temperature());
}

TEST_CASE(climate_map_ocean_currents) {
    const ColumnPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    const ClimateParams p = test_climate_params();
    ClimateParams still = p;
    still.ocean_currents = 0.0;
    still.upwelling = 0.0;
    const ClimateMap m(planet, earth, p);
    const ClimateMap calm(planet, earth, still);
    CHECK(m.converged());
    CHECK_NEAR(m.absorbed_wm2() + m.deep_ocean_wm2(), m.emitted_wm2(), 0.05);
    const SurfaceMesh& mesh = m.mesh();
    const int steps = m.samples_per_year();
    auto upwelling = [&](const ClimateMap& map, MeshCellIndex i) {
        double sum = 0.0;
        for (int k = 0; k < steps; ++k) sum += map.upwelling().sample(k, i);
        return sum / steps;
    };
    // The gyres of the northern subtropics turn clockwise: polewards along
    // the western sides of the seas, back towards the equator across them.
    double fastest = 0.0, west = 0.0, west_area = 0.0, open = 0.0, open_area = 0.0;
    double cooled = 0.0, cooled_calm = 0.0, rising = 0.0;
    for (const MeshCellIndex i : m.cells()) {
        CHECK(calm.ocean_current(i).length() == 0.0 && upwelling(calm, i) == 0.0);
        const double speed = m.ocean_current(i).length();
        fastest = std::max(fastest, speed);
        const bool dry = m.land_fraction(i) > 0.5;
        bool coast = false, land_west = false;
        const TangentFrame frame = tangent_frame(mesh.centroid(i));
        for (const MeshCellIndex j : m.cell_neighbors(i)) {
            if (m.land_fraction(j) <= 0.5) continue;
            coast = true;
            land_west = land_west || dot(mesh.centroid(j) - mesh.centroid(i), frame.east) < 0.0;
        }
        if (dry) CHECK(speed == 0.0 && upwelling(m, i) == 0.0);
        // Water rises only at the coasts, where it is colder for it.
        if (!coast) CHECK(upwelling(m, i) == 0.0);
        if (upwelling(m, i) > 1e-6) {
            rising += 1.0;
            cooled += m.cell_annual_mean(i);
            cooled_calm += calm.cell_annual_mean(i);
        }
        const double lat = m.cell_latitude(i) * 180.0 / kPi;
        if (dry || lat < 15.0 || lat > 40.0) continue;
        const double north = dot(m.ocean_current(i), frame.north) * m.cell_area(i);
        if (land_west) {
            west += north;
            west_area += m.cell_area(i);
        } else if (!coast) {
            open += north;
            open_area += m.cell_area(i);
        }
    }
    CHECK(fastest > 0.005 && fastest < 1.0);
    CHECK(west_area > 0.0 && open_area > 0.0 && west / west_area > 0.0 && open / open_area < 0.0);
    CHECK(rising > 0.0 && cooled < cooled_calm - 0.2 * rising);
    // Without wind, no currents.
    const YearlyField<Vec3> no_wind(steps, m.cell_count(), m.year_days(), SampleKind::State);
    const ClimateMap windless(planet, earth, p, {.wind = &no_wind});
    for (const MeshCellIndex i : m.cells()) CHECK(windless.ocean_current(i).length() == 0.0 && upwelling(windless, i) == 0.0);
    const YearlyField<Vec3> wrong(steps, 3, m.year_days(), SampleKind::State);
    CHECK_THROWS(ClimateMap(planet, earth, p, {.wind = &wrong}));
    ClimateParams bad = test_climate_params();
    bad.ocean_currents = -1.0;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    bad.upwelling = -1.0;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
}
