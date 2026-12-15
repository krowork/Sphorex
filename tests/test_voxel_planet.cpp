// Tests of the planet built of cells.
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;

TEST_CASE(voxel_planet_columns_and_materials) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelTerrainParams vp;
    SeaLevel sea_level;
    vp.grid.depth = 5;
    vp.grid.num_shells = 24;
    sea_level = SeaLevel::at_elevation(0.0);
    const VoxelPlanet planet(tectonics, vp, sea_level);

    CHECK(planet.columns().size() == 48u * 32u);
    const double sea_r = planet.sea_radius();
    for (std::size_t i = 0; i < planet.columns().size(); ++i) {
        const Column& c = planet.columns()[i];
        CHECK(c.rock_shells >= 1 && c.rock_shells <= 24);
        CHECK(c.rock_shells + planet.water_shells(c) <= 24);
        CHECK(*planet.column_index(c.surface.id.with_shell(5)) == i);
        // Water exactly fills the gap between the rock and the sea surface.
        if (planet.water_shells(c) > 0) CHECK(c.rock_shells + planet.water_shells(c) == planet.sea_shells());
        for (std::uint32_t s = 0; s < 24; ++s) {
            const Material m = planet.material(c.surface.id.with_shell(s));
            const auto [ri, ro] = planet.grid().layers().shell_interval(s);
            if (m == Material::Water) CHECK(ro <= sea_r + 1e-12);
            if (s + 1 < c.rock_shells) CHECK(m == Material::Rock);
        }
        for (const std::uint32_t n : c.neighbors) CHECK(n < planet.columns().size() && n != i);
    }
    CHECK(planet.ocean_fraction() > 0.0 && planet.ocean_fraction() < 1.0);
    CHECK_THROWS(planet.material(CellId::make(0, 0, 5, 0, 24)));
    CHECK(!planet.column_index(CellId::make(0, 0, 4, 0, 0)));
}

TEST_CASE(voxel_planet_samples_every_column) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelTerrainParams vp;
    SeaLevel sea_level;
    vp.grid.depth = 8;  // enough columns for several threads
    const VoxelPlanet planet(tectonics, vp, sea_level);
    bool right = true;
    double continental = 0.0;
    double total = 0.0;
    for (const Column& c : planet.columns()) {
        const TerrainSample s = tectonics.sample(c.surface.tri.centroid());
        right = right && c.terrain.elevation_km == s.elevation_km && c.terrain.plate == s.plate;
        const double area = c.surface.tri.area(1.0);
        total += area;
        if (s.crust == CrustType::Continental) continental += area;
    }
    CHECK(right);
    CHECK_NEAR(planet.terrain().continental_fraction(), continental / total, 1e-12);
}

TEST_CASE(voxel_planet_ocean_fraction_mode) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelTerrainParams vp;
    SeaLevel sea_level;
    vp.grid.depth = 5;
    // The ocean floor is mostly flat, so not every fraction is reachable: the
    // sea level must be the shell boundary whose flooded fraction is closest.
    for (const double target : {0.3, 0.5, 0.7}) {
        sea_level = SeaLevel::ocean_fraction(target);
        const VoxelPlanet planet(tectonics, vp, sea_level);
        CHECK_NEAR(planet.terrain().radius_of(planet.sea_level_km()), planet.sea_radius(), 1e-12);
        const double err = std::abs(planet.ocean_fraction() - target);
        for (const int delta : {-1, 1}) {
            const auto other = static_cast<int>(planet.sea_shells()) + delta;
            if (other < 0 || other > static_cast<int>(vp.grid.num_shells)) continue;
            const SeaLevel fixed = SeaLevel::at_elevation(planet.terrain().elevation_of(
                planet.grid().layers().boundary(static_cast<std::uint32_t>(other))) + 1e-9);
            const VoxelPlanet alt(tectonics, vp, fixed);
            CHECK(alt.sea_shells() == static_cast<std::uint32_t>(other));
            CHECK(std::abs(alt.ocean_fraction() - target) >= err);
        }
    }
    // The undulating base levels spread the elevations, so any fraction is
    // reachable to within a few percent.
    for (int i = 1; i < 20; ++i) {
        const double target = 0.05 * i;
        sea_level = SeaLevel::ocean_fraction(target);
        CHECK(std::abs(VoxelPlanet(tectonics, vp, sea_level).ocean_fraction() - target) < 0.04);
    }
    sea_level = SeaLevel::ocean_fraction(0.0);
    CHECK_NEAR(VoxelPlanet(tectonics, vp, sea_level).ocean_fraction(), 0.0, 1e-12);
    sea_level = SeaLevel::ocean_fraction(1.0);
    CHECK(VoxelPlanet(tectonics, vp, sea_level).ocean_fraction() > 0.97);

    vp.fit_elevation_range = false;
    vp.min_elevation_km = 5.0;
    vp.max_elevation_km = 5.0;
    CHECK_THROWS(VoxelPlanet(tectonics, vp, sea_level));
}

TEST_CASE(voxel_planet_fits_the_relief_to_the_grid) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelTerrainParams vp;
    SeaLevel sea_level;
    vp.grid.depth = 5;
    vp.grid.num_shells = 30;
    const VoxelPlanet fitted(tectonics, vp, sea_level);
    std::uint32_t lowest = 1000, highest = 0;
    for (const Column& c : fitted.columns()) {
        lowest = std::min(lowest, c.rock_shells);
        highest = std::max(highest, c.rock_shells);
    }
    // The relief starts at the bottom of the grid and its top reaches the
    // sky: sky_km of air above it, at the same scale.
    CHECK(lowest == 1u);
    const RadialLayers& layers = fitted.grid().layers();
    std::uint32_t ground = 0;
    while (ground < 30u && layers.shell_interval(ground).first + layers.shell_interval(ground).second <
                               2.0 * fitted.terrain().ground_radius()) {
        ++ground;
    }
    CHECK(highest == ground && highest < 30u);
    CHECK(fitted.terrain().min_elevation_km() < fitted.terrain().max_elevation_km());
    CHECK_NEAR(fitted.terrain().top_elevation_km(), fitted.terrain().max_elevation_km() + vp.sky_km, 1e-12);
    CHECK_NEAR(fitted.terrain().km_per_shell() * 30.0, fitted.terrain().top_elevation_km() - fitted.terrain().min_elevation_km(), 1e-9);
    CHECK_NEAR(fitted.terrain().radius_of(fitted.terrain().top_elevation_km()), vp.grid.radius, 1e-12);
    const double sky_share = vp.sky_km / (fitted.terrain().top_elevation_km() - fitted.terrain().min_elevation_km());
    CHECK_NEAR(vp.grid.radius - fitted.terrain().ground_radius(), sky_share * (vp.grid.radius - vp.grid.r_min), 1e-12);
    for (const double km : {fitted.terrain().max_elevation_km() + 1.0, fitted.terrain().max_elevation_km() + 7.5}) {
        CHECK_NEAR(fitted.terrain().elevation_of(fitted.terrain().radius_of(km)), km, 1e-9);
    }
    // Without sky the highest column fills the grid.
    VoxelTerrainParams bare = vp;
    bare.sky_km = 0.0;
    const VoxelPlanet no_sky(tectonics, bare, sea_level);
    std::uint32_t bare_highest = 0;
    for (const Column& c : no_sky.columns()) bare_highest = std::max(bare_highest, c.rock_shells);
    CHECK(bare_highest == 30u);
    bare.sky_km = -1.0;
    CHECK_THROWS(VoxelPlanet(tectonics, bare, sea_level));

    // A fixed, wider range uses fewer shells.
    vp.fit_elevation_range = false;
    vp.min_elevation_km = -20.0;
    vp.max_elevation_km = 20.0;
    const VoxelPlanet fixed(tectonics, vp, sea_level);
    CHECK_NEAR(fixed.terrain().min_elevation_km(), -20.0, 0.0);
    std::uint32_t fixed_highest = 0;
    for (const Column& c : fixed.columns()) fixed_highest = std::max(fixed_highest, c.rock_shells);
    CHECK(fixed_highest < 30u);
}

TEST_CASE(voxel_planet_equalization) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelTerrainParams vp;
    SeaLevel sea_level;
    vp.grid.depth = 6;
    vp.grid.num_shells = 40;
    for (const double eq : {0.0, 0.5, 1.0}) {
        vp.equalization = eq;
        sea_level = SeaLevel::at_elevation(0.0);
        const VoxelPlanet planet(tectonics, vp, sea_level);
        // The map stays monotonic and invertible.
        double prev = -1.0;
        for (int i = 0; i <= 100; ++i) {
            const double e = planet.terrain().min_elevation_km() +
                             (planet.terrain().max_elevation_km() - planet.terrain().min_elevation_km()) * i / 100.0;
            const double r = planet.terrain().radius_of(e);
            CHECK(r >= prev);
            prev = r;
            CHECK_NEAR(planet.terrain().radius_of(planet.terrain().elevation_of(r)), r, 1e-9);
        }
        // The table of the shells' elevations follows it.
        const RadialLayers& layers = planet.grid().layers();
        CHECK(planet.terrain().boundary_elevation_km(layers.num_shells()) == planet.terrain().elevation_of(layers.r_max()));
        for (std::uint32_t k = 0; k < layers.num_shells(); ++k) {
            const auto [ri, ro] = layers.shell_interval(k);
            CHECK(planet.terrain().boundary_elevation_km(k) == planet.terrain().elevation_of(ri));
            CHECK(planet.terrain().shell_elevation_km(k) == planet.terrain().elevation_of(0.5 * (ri + ro)));
        }
        // Full equalization lets the sea flood any share of the surface to
        // within about one shell's worth of area.
        if (eq == 1.0) {
            for (int i = 1; i < 40; ++i) {
                sea_level = SeaLevel::ocean_fraction(0.025 * i);
                CHECK(std::abs(VoxelPlanet(tectonics, vp, sea_level).ocean_fraction() - 0.025 * i) < 0.03);
            }
        }
    }
    vp.equalization = 1.5;
    CHECK_THROWS(VoxelPlanet(tectonics, vp, sea_level));
}

TEST_CASE(voxel_planet_moves_the_sea_after_building) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelTerrainParams vp;
    SeaLevel sea_level;
    vp.grid.depth = 6;
    sea_level = SeaLevel::at_elevation(0.0);
    VoxelPlanet planet(tectonics, vp, sea_level);
    const std::vector<Column> before = planet.columns();
    const std::uint32_t shells = planet.grid().layers().num_shells();

    // Every shell count, up and down; the rock never changes and the result
    // matches a planet built with that sea from the start.
    double prev = -1.0;
    for (std::uint32_t k = 0; k <= shells; ++k) {
        planet = planet.with_sea_shells(k);
        CHECK(planet.sea_shells() == k);
        CHECK(planet.ocean_fraction() >= prev);
        CHECK_NEAR(planet.ocean_fraction(), planet.terrain().flooded_fraction(k), 1e-12);
        prev = planet.ocean_fraction();
        for (std::size_t i = 0; i < before.size(); ++i) {
            const Column& c = planet.columns()[i];
            CHECK(c.rock_shells == before[i].rock_shells);
            CHECK(c.rock_shells + planet.water_shells(c) == std::max(c.rock_shells, k));
        }
        // sea() now holds the matching elevation, which rebuilds the same sea.
        CHECK(planet.sea().mode == SeaLevel::Mode::Elevation);
        CHECK(VoxelPlanet(tectonics, vp, planet.sea()).sea_shells() == k);
    }
    CHECK(planet.ocean_fraction() > 0.99);  // only the highest columns fill every shell
    planet = planet.with_sea_shells(shells + 10);  // clamped
    CHECK(planet.sea_shells() == shells);

    planet = planet.with_sea_level(SeaLevel::ocean_fraction(0.6));
    sea_level = SeaLevel::ocean_fraction(0.6);
    CHECK(planet.sea_shells() == VoxelPlanet(tectonics, vp, sea_level).sea_shells());
    CHECK_THROWS(planet.with_sea_level(SeaLevel::ocean_fraction(1.5)));
}

TEST_CASE(voxel_planet_shares_its_terrain) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelTerrainParams vp;
    SeaLevel sea_level;
    vp.grid.depth = 5;
    const VoxelPlanet planet(tectonics, vp, sea_level);
    const std::uint32_t sea = planet.sea_shells();
    // Moving the sea leaves the planet as it was, and copies no terrain.
    const VoxelPlanet deeper = planet.with_sea_shells(sea + 3);
    CHECK(planet.sea_shells() == sea && deeper.sea_shells() == sea + 3);
    CHECK(&deeper.columns() == &planet.columns());
    // The same planet is one with the same terrain and sea, however it got there.
    const VoxelPlanet copy = planet;
    CHECK(copy == planet && deeper != planet && deeper.with_sea_shells(sea) == planet);
    CHECK(VoxelPlanet(tectonics, vp, sea_level) != planet);  // built apart
}

TEST_CASE(voxel_terrain_under_several_seas) {
    TectonicParams tp;
    VoxelTerrainParams vp;
    vp.grid.depth = 5;
    const auto terrain = std::make_shared<const VoxelTerrain>(TectonicPlanet(tp), vp);
    const VoxelPlanet low(terrain, SeaLevel::ocean_fraction(0.3));
    const VoxelPlanet high(terrain, SeaLevel::ocean_fraction(0.8));
    CHECK(&low.terrain() == terrain.get() && low.shared_terrain() == high.shared_terrain());
    CHECK(low.sea() == SeaLevel::ocean_fraction(0.3) && low.sea_shells() < high.sea_shells());
    CHECK(high == low.with_sea_level(SeaLevel::ocean_fraction(0.8)));
    CHECK(low.terrain().shells_below(low.sea_level_km()) == low.sea_shells());
    CHECK_THROWS(VoxelPlanet(nullptr, SeaLevel{}));
    CHECK_THROWS(VoxelPlanet(terrain, SeaLevel::ocean_fraction(-0.1)));
    // The column towards a direction is the one whose triangle holds it.
    for (std::size_t i = 0; i < terrain->columns().size(); i += 7) {
        const Column& c = terrain->columns()[i];
        CHECK(terrain->column_at(c.surface.tri.centroid()) == i);
        CHECK(terrain->column_at(c.surface.tri.centroid() * 3.0) == i);
        CHECK(terrain->column_index(c.surface.id.with_shell(2)) == i);
    }
}

TEST_CASE(voxel_planet_says_the_rock_of_finer_cells) {
    VoxelTerrainParams vp;
    vp.grid.depth = 5;
    const VoxelTerrain terrain(TectonicPlanet(TectonicParams{}), vp);  // the tectonics kept, not referred to
    bool same = true;
    for (const Column& c : terrain.columns()) same = same && terrain.rock_shells_at(c.surface.tri.centroid()) == c.rock_shells;
    CHECK(same);
    // The cells of a finer grid within a column: around its rock, never none.
    const Column& column = terrain.columns()[100];
    std::uint32_t lowest = vp.grid.num_shells, highest = 0;
    for (const CellId half : {column.surface.id.child(0), column.surface.id.child(1)}) {
        for (const CellId quarter : {half.child(0), half.child(1)}) {
            const std::uint32_t rock = terrain.rock_shells_at(surface_triangle(quarter).centroid());
            lowest = std::min(lowest, rock);
            highest = std::max(highest, rock);
        }
    }
    CHECK(lowest >= 1 && highest <= vp.grid.num_shells);
    CHECK(lowest <= column.rock_shells + 2 && highest + 2 >= column.rock_shells);
}
