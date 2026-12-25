// Tests of the planet in columns and its sea.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;

namespace {

/// The largest share of the surface that one column takes.
double largest_share(const ColumnTerrain& terrain) {
    double largest = 0.0, total = 0.0;
    for (const Column& c : terrain.columns()) {
        const double area = c.surface.tri.area();
        largest = std::max(largest, area);
        total += area;
    }
    return largest / total;
}

/// The share of the surface that is_sea().
double sea_share(const ColumnPlanet& planet) {
    double sea = 0.0, total = 0.0;
    for (const Column& c : planet.columns()) {
        const double area = c.surface.tri.area();
        if (planet.is_sea(c)) sea += area;
        total += area;
    }
    return sea / total;
}

}  // namespace

TEST_CASE(column_planet_samples_every_column) {
    const TectonicPlanet tectonics(TectonicParams{});
    // Enough columns for several threads.
    const ColumnPlanet planet(tectonics, {.depth = 8}, SeaLevel{});
    CHECK(planet.depth() == 8 && planet.columns().size() == 48u * 256u);
    bool right = true;
    double continental = 0.0;
    double total = 0.0;
    for (std::size_t i = 0; i < planet.columns().size(); ++i) {
        const Column& c = planet.columns()[i];
        const TerrainSample s = tectonics.sample(c.surface.tri.centroid());
        right = right && c.terrain.elevation_km == s.elevation_km && c.terrain.plate == s.plate;
        right = right && surface_index(c.surface.id) == i;
        const auto across = edge_neighbors(c.surface.id);
        for (std::size_t e = 0; e < 3; ++e) right = right && c.neighbors[e] == surface_index(across[e]);
        const double area = c.surface.tri.area(1.0);
        total += area;
        if (s.crust == CrustType::Continental) continental += area;
    }
    CHECK(right);
    CHECK_NEAR(planet.terrain().continental_fraction(), continental / total, 1e-12);
}

TEST_CASE(column_planet_sea_stands_where_it_is_asked) {
    const auto terrain = std::make_shared<const ColumnTerrain>(TectonicPlanet(TectonicParams{}), ColumnTerrainParams{.depth = 6});
    double before = 0.0;
    for (const double km : {-5.0, -0.5, -0.1, -0.001, 0.0, 0.001, 0.1, 0.5, 3.0}) {
        const ColumnPlanet planet(terrain, SeaLevel::at_elevation(km));
        CHECK(planet.sea_level_km() == km);  // exactly
        CHECK_NEAR(planet.ocean_fraction(), sea_share(planet), 1e-12);
        CHECK(planet.ocean_fraction() >= before);
        before = planet.ocean_fraction();
        for (const Column& c : planet.columns()) CHECK(planet.is_sea(c) == (c.terrain.elevation_km < km));
    }
    CHECK(ColumnPlanet(terrain, SeaLevel::at_elevation(-100.0)).ocean_fraction() == 0.0);
    CHECK(ColumnPlanet(terrain, SeaLevel::at_elevation(100.0)).ocean_fraction() == 1.0);
}

TEST_CASE(column_planet_floods_the_share_asked) {
    const auto terrain = std::make_shared<const ColumnTerrain>(TectonicPlanet(TectonicParams{}), ColumnTerrainParams{.depth = 6});
    const double column = largest_share(*terrain);
    for (int i = 0; i <= 40; ++i) {
        const double target = 0.025 * i;
        const ColumnPlanet planet(terrain, SeaLevel::ocean_fraction(target));
        CHECK(std::abs(planet.ocean_fraction() - target) <= 0.5 * column + 1e-12);
        CHECK_NEAR(planet.ocean_fraction(), sea_share(planet), 1e-12);
        // The level it gives floods the same.
        CHECK(planet.with_sea_level(SeaLevel::at_elevation(planet.sea_level_km())) == planet);
    }
    CHECK(ColumnPlanet(terrain, SeaLevel::ocean_fraction(0.0)).ocean_fraction() == 0.0);
    CHECK(ColumnPlanet(terrain, SeaLevel::ocean_fraction(1.0)).ocean_fraction() == 1.0);
}

TEST_CASE(column_planet_clamps_the_relief_to_a_fixed_range) {
    const TectonicPlanet tectonics(TectonicParams{});
    const ColumnTerrainParams params{
        .depth = 6, .fit_elevation_range = false, .min_elevation_km = -1.5, .max_elevation_km = 0.8};
    const auto terrain = std::make_shared<const ColumnTerrain>(tectonics, params);
    std::size_t lowest = 0, highest = 0;
    for (const Column& c : terrain->columns()) {
        const double km = tectonics.sample(c.surface.tri.centroid()).elevation_km;
        CHECK(c.terrain.elevation_km == std::clamp(km, -1.5, 0.8));
        lowest += c.terrain.elevation_km == -1.5;
        highest += c.terrain.elevation_km == 0.8;
    }
    CHECK(lowest > 1 && highest > 1);
    // The columns as low as one another flood together: a share within theirs
    // takes all or none, whichever is nearer.
    const double flat = terrain->flooded_fraction(std::nextafter(-1.5, 0.0));
    CHECK(flat > 0.0 && terrain->flooded_fraction(-1.5) == 0.0);
    CHECK(ColumnPlanet(terrain, SeaLevel::ocean_fraction(0.4 * flat)).ocean_fraction() == 0.0);
    CHECK_NEAR(ColumnPlanet(terrain, SeaLevel::ocean_fraction(0.6 * flat)).ocean_fraction(), flat, 1e-12);
    // And so do the highest.
    const double below = terrain->flooded_fraction(0.8);
    CHECK(below < 1.0);
    CHECK_NEAR(ColumnPlanet(terrain, SeaLevel::ocean_fraction(below + 0.4 * (1.0 - below))).ocean_fraction(), below, 1e-12);
    CHECK(ColumnPlanet(terrain, SeaLevel::ocean_fraction(below + 0.6 * (1.0 - below))).ocean_fraction() == 1.0);
}

TEST_CASE(column_planet_rejects_invalid_inputs) {
    const TectonicPlanet tectonics(TectonicParams{});
    const auto terrain = std::make_shared<const ColumnTerrain>(tectonics, ColumnTerrainParams{.depth = 3});
    CHECK_THROWS(ColumnTerrain(tectonics, {.depth = -1}));
    CHECK_THROWS(ColumnTerrain(tectonics, {.depth = 3, .fit_elevation_range = false, .min_elevation_km = 5.0, .max_elevation_km = 5.0}));
    CHECK_THROWS(ColumnPlanet(nullptr, SeaLevel{}));
    CHECK_THROWS(ColumnPlanet(terrain, SeaLevel::ocean_fraction(-0.1)));
    CHECK_THROWS(ColumnPlanet(terrain, SeaLevel::ocean_fraction(std::nan(""))));
    CHECK_THROWS(ColumnPlanet(terrain, SeaLevel::at_elevation(std::numeric_limits<double>::infinity())));
    CHECK_THROWS(ColumnPlanet(terrain, SeaLevel{}).with_sea_level(SeaLevel::ocean_fraction(1.5)));
}

TEST_CASE(column_planet_shares_its_terrain) {
    const TectonicPlanet tectonics(TectonicParams{});
    const ColumnTerrainParams params{.depth = 5};
    const auto terrain = std::make_shared<const ColumnTerrain>(tectonics, params);
    const ColumnPlanet low(terrain, SeaLevel::ocean_fraction(0.3));
    // Moving the sea leaves the planet as it was, and copies no terrain.
    const ColumnPlanet high = low.with_sea_level(SeaLevel::ocean_fraction(0.8));
    CHECK(&low.terrain() == terrain.get() && low.shared_terrain() == high.shared_terrain());
    CHECK(&high.columns() == &low.columns());
    CHECK(low.sea() == SeaLevel::ocean_fraction(0.3) && low.sea_level_km() < high.sea_level_km());
    // The same planet is one with the same terrain and sea, however it got there.
    const ColumnPlanet copy = low;
    CHECK(copy == low && high != low && high.with_sea_level(low.sea()) == low);
    CHECK(high == ColumnPlanet(terrain, SeaLevel::ocean_fraction(0.8)));
    CHECK(ColumnPlanet(tectonics, params, low.sea()) != low);  // built apart
    // The column towards a direction is the one whose triangle holds it.
    for (std::size_t i = 0; i < terrain->columns().size(); i += 7) {
        const Column& c = terrain->columns()[i];
        CHECK(terrain->column_at(c.surface.tri.centroid()) == i);
        CHECK(low.column_at(c.surface.tri.centroid() * 3.0) == i);
    }
}
