// Tests of the snowpack, the runoff, the rivers and the lakes.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::clouds;
using namespace sphorex::surface;
using namespace sphorex::procgen;
using namespace sphorex_test;

namespace {

/// A low threshold (1000 m3/s at this depth) gives the coarse grid a network
/// dense enough to check.
RiverParams dense_params() {
    RiverParams dense;
    dense.river_min_discharge_m3s = 1000.0 / 64.0;
    return dense;
}

/// The rivers of test_world() with other parameters.
Rivers rivers_with(const RiverParams& params) {
    const TestWorld& world = test_world();
    return Rivers(world.planet, world.climate, params);
}

/// Those of dense_params(), shared by the tests.
const std::shared_ptr<const Rivers>& dense_rivers() {
    static const auto rivers = std::make_shared<const Rivers>(rivers_with(dense_params()));
    return rivers;
}

}  // namespace

TEST_CASE(rivers_drain_to_the_sea_or_a_closed_basin) {
    const Rivers& rivers = *dense_rivers();
    const auto& cols = test_world().planet->columns();
    CHECK(rivers.column_count() == cols.size());
    for (std::size_t c = 0; c < cols.size(); ++c) {
        const bool sea = test_world().planet->water_shells(cols[c]) > 0;
        CHECK((rivers.kind(c) == WaterKind::Sea) == sea);
        if (sea) continue;
        // Every land column drains to a neighbour, never uphill of its fill,
        // and its water reaches the sea or the end of a closed basin.
        const std::uint32_t r = rivers.receiver(c);
        if (r != Rivers::kNone) {
            CHECK(std::count(cols[c].neighbors.begin(), cols[c].neighbors.end(), r) == 1);
            CHECK(rivers.water_level_km(r) <= rivers.water_level_km(c) + 1e-12);
        }
        CHECK(rivers.water_level_km(c) >= rivers.surface_km(c));
        // (A closed basin keeps the way over its rim, but no water takes it.)
        std::size_t x = c, steps = 0;
        bool through_basin = false;
        while (x != Rivers::kNone && rivers.kind(x) != WaterKind::Sea && steps <= cols.size()) {
            if (rivers.kind(x) == WaterKind::Lake || rivers.kind(x) == WaterKind::DryLake) through_basin = true;
            x = rivers.receiver(x);
            ++steps;
        }
        CHECK(steps <= cols.size());
        if (!rivers.endorheic(c)) CHECK(x != Rivers::kNone);
        if (rivers.endorheic(c)) CHECK(through_basin || x == Rivers::kNone);
        CHECK(rivers.catchment_km2(c) >= rivers.area_km2(c));
    }
    // Most of the Earth's land drains to the sea; a planet's can be more arid.
    CHECK(rivers.exorheic_land_share() > 0.25 && rivers.exorheic_land_share() <= 1.0);
}

TEST_CASE(rivers_conserve_the_water) {
    const Rivers& rivers = *dense_rivers();
    const double year_seconds = rivers.year_days() * 86400.0;
    double exorheic = 0.0;
    for (std::size_t c = 0; c < rivers.column_count(); ++c) {
        if (rivers.kind(c) == WaterKind::Sea) continue;
        CHECK(rivers.discharge_m3s(c) >= 0.0);
        CHECK(rivers.snowfall_m(c) <= rivers.precipitation_m(c) + 1e-12);
        if (rivers.kind(c) != WaterKind::Lake) {
            CHECK(rivers.runoff_m(c) >= 0.0);
            CHECK(rivers.runoff_m(c) <= rivers.precipitation_m(c) + 1e-12);
        }
        if (!rivers.endorheic(c)) exorheic += rivers.runoff_m(c) * rivers.area_km2(c) * 1e6 / year_seconds;
    }
    // The sea gets the runoff of the land that drains to it.
    CHECK_NEAR(rivers.discharge_to_sea_m3s(), exorheic, 1e-6 * exorheic);
    CHECK(rivers.discharge_to_sea_m3s() > 0.0);
}

TEST_CASE(rivers_get_the_rain_of_the_climate) {
    const Rivers& rivers = *dense_rivers();
    const TestWorld& world = test_world();
    const int samples = world.climate.map().samples_per_year();
    const double dt_days = world.climate.map().year_days() / samples;
    std::vector<double> expected(rivers.column_count(), 0.0);  // m per year
    std::vector<double> field(world.climate.map().cell_count());
    for (int k = 0; k < samples; ++k) {
        for (std::size_t i = 0; i < field.size(); ++i) {
            field[i] = world.climate.precipitation().precipitation().sample(k, i);
        }
        for (std::size_t c = 0; c < expected.size(); ++c) {
            expected[c] += std::max(0.0, world.climate.map().column_field(c, field)) * dt_days / 1000.0;
        }
    }
    for (std::size_t c = 0; c < expected.size(); ++c) {
        if (rivers.kind(c) != WaterKind::Sea) CHECK_NEAR(rivers.precipitation_m(c), expected[c], 1e-12);
    }
}

TEST_CASE(rivers_seasons_average_to_the_year) {
    const Rivers& rivers = *dense_rivers();
    CHECK(rivers.seasons() == RiverParams{}.seasons);
    for (std::size_t c = 0; c < rivers.column_count(); ++c) {
        if (rivers.kind(c) == WaterKind::Sea) continue;
        double mean = 0.0;
        for (int s = 0; s < rivers.seasons(); ++s) mean += rivers.discharge_m3s(s, c) / rivers.seasons();
        CHECK_NEAR(mean, rivers.discharge_m3s(c), 1e-3 * rivers.discharge_m3s(c) + 1e-6);
        CHECK_NEAR(rivers.discharge_at(rivers.year_days() + 10.0, c), rivers.discharge_at(10.0, c),
                   1e-6 * rivers.discharge_m3s(c) + 1e-9);
    }
}

TEST_CASE(rivers_carry_the_least_discharge) {
    const Rivers& rivers = *dense_rivers();
    for (std::size_t c = 0; c < rivers.column_count(); ++c) {
        if (rivers.kind(c) == WaterKind::Sea) continue;
        // Rivers: the threshold, and orders that never fall downstream.
        const std::uint32_t r = rivers.receiver(c);
        CHECK((rivers.kind(c) == WaterKind::River) == (rivers.strahler(c) > 0));
        if (rivers.kind(c) == WaterKind::River) {
            CHECK(rivers.discharge_m3s(c) >= rivers.min_discharge_m3s());
            if (r != Rivers::kNone && rivers.kind(r) == WaterKind::River) CHECK(rivers.strahler(r) >= rivers.strahler(c));
        }
    }
    CHECK(rivers.river_columns() > 0);
    CHECK(rivers.max_discharge_m3s() >= rivers.min_discharge_m3s());
}

TEST_CASE(rivers_least_discharge_scales_with_the_depth) {
    const Rivers& rivers = *dense_rivers();
    // The threshold doubles with each level coarser than n = 12 (this is 6).
    CHECK(test_world().planet->grid().depth() == 6);
    CHECK(rivers.min_discharge_m3s() == 1000.0);
    const Rivers sparse = rivers_with(RiverParams{});
    CHECK(sparse.min_discharge_m3s() == 64.0 * RiverParams{}.river_min_discharge_m3s);
    CHECK(sparse.river_columns() < rivers.river_columns());
    for (std::size_t c = 0; c < rivers.column_count(); ++c) {
        CHECK(sparse.discharge_m3s(c) == rivers.discharge_m3s(c));
        if (sparse.kind(c) == WaterKind::River) CHECK(sparse.discharge_m3s(c) >= sparse.min_discharge_m3s());
    }
}

TEST_CASE(rivers_start_in_a_wide_enough_basin) {
    // A river starts in a basin wide enough and goes on downstream: without
    // that condition there are more rivers, on the same water.
    const Rivers& rivers = *dense_rivers();
    const RiverParams dense = dense_params();
    RiverParams any_width = dense;
    any_width.river_min_basin_width = 0.0;
    const Rivers strips = rivers_with(any_width);
    CHECK(rivers.river_columns() < strips.river_columns());
    std::vector<char> from_river(rivers.column_count(), 0);
    for (std::size_t c = 0; c < rivers.column_count(); ++c) {
        const std::uint32_t r = rivers.receiver(c);
        if (rivers.kind(c) == WaterKind::River && r != Rivers::kNone) from_river[r] = 1;
    }
    for (std::size_t c = 0; c < rivers.column_count(); ++c) {
        CHECK(strips.discharge_m3s(c) == rivers.discharge_m3s(c));
        if (rivers.kind(c) == WaterKind::Sea) continue;
        CHECK(rivers.basin_width(c) >= 1.0);
        const bool flows = strips.kind(c) == WaterKind::River;
        CHECK(flows == ((rivers.kind(c) == WaterKind::River || rivers.kind(c) == WaterKind::Land) &&
                        rivers.discharge_m3s(c) >= rivers.min_discharge_m3s()));
        if (rivers.kind(c) == WaterKind::River) CHECK(flows);
        if (flows && (from_river[c] || rivers.basin_width(c) >= dense.river_min_basin_width)) {
            CHECK(rivers.kind(c) == WaterKind::River);
        }
    }
}

TEST_CASE(rivers_take_over_cells) {
    const std::shared_ptr<const VoxelPlanet>& planet = test_world().planet;
    const Rivers& rivers = *dense_rivers();
    const PlanetCells cells(planet, dense_rivers());
    const auto& cols = planet->columns();
    CHECK(cells.column_count() == cols.size() && cells.cloud_probes().empty());
    for (std::size_t c = 0; c < cols.size(); ++c) {
        if (rivers.kind(c) == WaterKind::Sea) continue;
        // Rivers, lakes and dry lake beds take the top rock cell; a lake also
        // the air cells under its level; the rest keeps its material.
        const std::uint32_t top = cols[c].rock_shells - 1;
        CHECK((rivers.lake_shells(c) > 0) <= (rivers.kind(c) == WaterKind::Lake));
        for (std::uint32_t shell = 0; shell < planet->grid().layers().num_shells(); ++shell) {
            const CellKind kind = cells.kind(c, shell);
            const Material material = planet->material(cols[c], shell);
            const bool lake = rivers.kind(c) == WaterKind::Lake && shell >= top && shell <= top + rivers.lake_shells(c);
            if (lake) {
                CHECK(kind == CellKind::Lake);
            } else if (shell == top && rivers.kind(c) == WaterKind::River) {
                CHECK(kind == CellKind::River);
            } else if (shell == top && rivers.kind(c) == WaterKind::DryLake) {
                CHECK(kind == CellKind::DryLake);
            } else {
                CHECK(kind == (material == Material::Rock    ? CellKind::Rock
                               : material == Material::Water ? CellKind::Sea
                                                             : CellKind::Air));
            }
        }
        if (rivers.kind(c) == WaterKind::Lake) {
            // The lake lies under its fill, and its water no higher than the
            // dry ground around it.
            CHECK(rivers.lake_level_km(c) <= rivers.water_level_km(c) + 1e-12);
            CHECK(rivers.lake_level_km(c) >= rivers.surface_km(c) - 1e-12);
            const std::uint32_t lake_top = top + 1 + rivers.lake_shells(c);
            for (const std::uint32_t nb : cols[c].neighbors) {
                const WaterKind k = rivers.kind(nb);
                if (k == WaterKind::Sea || k == WaterKind::Lake) continue;
                if (planet->material(cols[nb], cols[nb].rock_shells - 1) != Material::Rock) continue;
                if (rivers.surface_km(nb) != cols[nb].terrain.elevation_km) continue;  // under land ice
                CHECK(cols[nb].rock_shells >= lake_top);
            }
        }
    }
}

TEST_CASE(rivers_fed_by_snowmelt) {
    // Snow piles up in the cold and its melt feeds rivers. A planet's cold
    // land may drain in strips one column wide, down coasts or into closed
    // basins, with no river by its basins' width: count those strips too.
    RiverParams any_basin = dense_params();
    any_basin.river_min_basin_width = 1.0;
    const Rivers rivers = rivers_with(any_basin);
    const std::size_t none = rivers.column_count();
    std::size_t snowy = 0;
    std::size_t snow_fed = none;
    for (std::size_t c = 0; c < none; ++c) {
        if (rivers.kind(c) != WaterKind::Sea && rivers.snowmelt_share(c) > 0.5) ++snowy;
        if (rivers.kind(c) == WaterKind::River &&
            (snow_fed == none || rivers.snowmelt_share(c) > rivers.snowmelt_share(snow_fed))) {
            snow_fed = c;
        }
    }
    CHECK(snowy > 0);
    CHECK(snow_fed < none);
    if (snow_fed < none) {
        CHECK(rivers.snowmelt_share(snow_fed) > 0.5);  // 0.75 … 1 by planet
        CHECK(rivers.peak_snowpack_m(snow_fed) > 0.0 || rivers.catchment_km2(snow_fed) > rivers.area_km2(snow_fed));
    }
}

TEST_CASE(rivers_without_snow) {
    // With the threshold far below any temperature nothing melts.
    const TestWorld& world = test_world();
    PrecipitationParams rain_only = world.climate.precipitation().params();
    rain_only.snow.snow_temperature_c = -200.0;
    const Rivers warm(world.planet, {world.climate.shared_map(), std::make_shared<const Precipitation>(
                                                                 world.climate.map(), world.star, rain_only)});
    for (std::size_t c = 0; c < warm.column_count(); c += 7) {
        CHECK(warm.snowfall_m(c) == 0.0);
        CHECK(warm.snowmelt_share(c) == 0.0);
    }
}

TEST_CASE(rivers_flow_evenly_through_the_ground) {
    // All the runoff through the ground: rivers flow evenly all year.
    RiverParams steady;
    steady.baseflow_share = 1.0;
    const Rivers even = rivers_with(steady);
    for (std::size_t c = 0; c < even.column_count(); c += 13) {
        if (even.kind(c) == WaterKind::Sea || even.permanent_snow(c)) continue;
        for (int s = 0; s < even.seasons(); ++s) CHECK_NEAR(even.discharge_m3s(s, c), even.discharge_m3s(c), 1e-3 * even.discharge_m3s(c) + 1e-6);
    }
}

TEST_CASE(rivers_reach_the_coast_of_a_lower_sea) {
    // A lower sea than the climate's (an ice age's): the shelf it uncovers
    // is land, and the water runs over it to the new coast.
    const TestWorld& world = test_world();
    const auto& cols = world.planet->columns();
    const auto lowered =
        std::make_shared<const VoxelPlanet>(world.planet->with_sea_shells(world.planet->sea_shells() - 2));
    const Rivers low(lowered, world.climate);
    const auto& low_cols = lowered->columns();
    std::size_t uncovered = 0;
    for (std::size_t c = 0; c < cols.size(); ++c) {
        CHECK((low.kind(c) == WaterKind::Sea) == (lowered->water_shells(low_cols[c]) > 0));
        if (world.planet->water_shells(cols[c]) == 0 || lowered->water_shells(low_cols[c]) > 0) continue;
        ++uncovered;
        CHECK(low.precipitation_m(c) > 0.0);
        // Down to the sea, unless a basin of the old sea floor closes it.
        std::uint32_t x = static_cast<std::uint32_t>(c);
        std::size_t steps = 0;
        while (x != Rivers::kNone && low.kind(x) != WaterKind::Sea && steps++ <= cols.size()) x = low.receiver(x);
        CHECK(low.endorheic(c) || (x != Rivers::kNone && low.kind(x) == WaterKind::Sea));
    }
    CHECK(uncovered > 0);
    CHECK(low.exorheic_land_share() > 0.0);
}

TEST_CASE(rivers_reject_invalid_parameters) {
    const std::shared_ptr<const VoxelPlanet>& planet = test_world().planet;
    const climate::SurfaceClimate& climate = test_world().climate;
    RiverParams bad;
    bad.budyko_omega = 1.0;
    CHECK_THROWS(Rivers(planet, climate, bad));
    bad = RiverParams{};
    bad.river_min_basin_width = -1.0;
    CHECK_THROWS(Rivers(planet, climate, bad));
    bad = RiverParams{};
    bad.baseflow_share = 1.5;
    CHECK_THROWS(Rivers(planet, climate, bad));
    bad = RiverParams{};
    bad.seasons = 0;
    CHECK_THROWS(Rivers(planet, climate, bad));
}

TEST_CASE(rivers_reject_other_models) {
    const TestWorld& world = test_world();
    CHECK_THROWS(Rivers(world.planet, {}));
    CHECK_THROWS(Rivers(nullptr, world.climate));
    // The climate of a planet with other columns, or of another size.
    VoxelTerrainParams finer = world.planet->terrain().params();
    ++finer.grid.depth;
    CHECK_THROWS(Rivers(std::make_shared<const VoxelPlanet>(TectonicPlanet(TectonicParams{}), finer, world.planet->sea()),
                        world.climate));
    TectonicParams small;
    small.planet_radius_km = 3000.0;
    CHECK_THROWS(Rivers(std::make_shared<const VoxelPlanet>(TectonicPlanet(small), world.planet->terrain().params(),
                                                           world.planet->sea()),
                        world.climate));
}
