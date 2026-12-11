// Tests of the planet built of cells.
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

TEST_CASE(voxel_planet_columns_and_materials) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 5;
    vp.grid.num_shells = 24;
    vp.sea = SeaLevel::at_elevation(0.0);
    const VoxelPlanet planet(tectonics, vp);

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
    VoxelPlanetParams vp;
    vp.grid.depth = 8;  // enough columns for several threads
    const VoxelPlanet planet(tectonics, vp);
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
    CHECK_NEAR(planet.continental_fraction(), continental / total, 1e-12);
}

TEST_CASE(voxel_planet_ocean_fraction_mode) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 5;
    // The ocean floor is mostly flat, so not every fraction is reachable: the
    // sea level must be the shell boundary whose flooded fraction is closest.
    for (const double target : {0.3, 0.5, 0.7}) {
        vp.sea = SeaLevel::ocean_fraction(target);
        const VoxelPlanet planet(tectonics, vp);
        CHECK_NEAR(planet.radius_of(planet.sea_level_km()), planet.sea_radius(), 1e-12);
        const double err = std::abs(planet.ocean_fraction() - target);
        for (const int delta : {-1, 1}) {
            const auto other = static_cast<int>(planet.sea_shells()) + delta;
            if (other < 0 || other > static_cast<int>(vp.grid.num_shells)) continue;
            VoxelPlanetParams fixed = vp;
            fixed.sea = SeaLevel::at_elevation(planet.elevation_of(
                planet.grid().layers().boundary(static_cast<std::uint32_t>(other))) + 1e-9);
            const VoxelPlanet alt(tectonics, fixed);
            CHECK(alt.sea_shells() == static_cast<std::uint32_t>(other));
            CHECK(std::abs(alt.ocean_fraction() - target) >= err);
        }
    }
    // The undulating base levels spread the elevations, so any fraction is
    // reachable to within a few percent.
    for (int i = 1; i < 20; ++i) {
        const double target = 0.05 * i;
        vp.sea = SeaLevel::ocean_fraction(target);
        CHECK(std::abs(VoxelPlanet(tectonics, vp).ocean_fraction() - target) < 0.04);
    }
    vp.sea = SeaLevel::ocean_fraction(0.0);
    CHECK_NEAR(VoxelPlanet(tectonics, vp).ocean_fraction(), 0.0, 1e-12);
    vp.sea = SeaLevel::ocean_fraction(1.0);
    CHECK(VoxelPlanet(tectonics, vp).ocean_fraction() > 0.97);

    vp.fit_elevation_range = false;
    vp.min_elevation_km = 5.0;
    vp.max_elevation_km = 5.0;
    CHECK_THROWS(VoxelPlanet(tectonics, vp));
}

TEST_CASE(voxel_planet_fits_the_relief_to_the_grid) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 5;
    vp.grid.num_shells = 30;
    const VoxelPlanet fitted(tectonics, vp);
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
                               2.0 * fitted.ground_radius()) {
        ++ground;
    }
    CHECK(highest == ground && highest < 30u);
    CHECK(fitted.min_elevation_km() < fitted.max_elevation_km());
    CHECK_NEAR(fitted.top_elevation_km(), fitted.max_elevation_km() + vp.sky_km, 1e-12);
    CHECK_NEAR(fitted.km_per_shell() * 30.0, fitted.top_elevation_km() - fitted.min_elevation_km(), 1e-9);
    CHECK_NEAR(fitted.radius_of(fitted.top_elevation_km()), vp.grid.radius, 1e-12);
    const double sky_share = vp.sky_km / (fitted.top_elevation_km() - fitted.min_elevation_km());
    CHECK_NEAR(vp.grid.radius - fitted.ground_radius(), sky_share * (vp.grid.radius - vp.grid.r_min), 1e-12);
    for (const double km : {fitted.max_elevation_km() + 1.0, fitted.max_elevation_km() + 7.5}) {
        CHECK_NEAR(fitted.elevation_of(fitted.radius_of(km)), km, 1e-9);
    }
    // Without sky the highest column fills the grid.
    VoxelPlanetParams bare = vp;
    bare.sky_km = 0.0;
    const VoxelPlanet no_sky(tectonics, bare);
    std::uint32_t bare_highest = 0;
    for (const Column& c : no_sky.columns()) bare_highest = std::max(bare_highest, c.rock_shells);
    CHECK(bare_highest == 30u);
    bare.sky_km = -1.0;
    CHECK_THROWS(VoxelPlanet(tectonics, bare));

    // A fixed, wider range uses fewer shells.
    vp.fit_elevation_range = false;
    vp.min_elevation_km = -20.0;
    vp.max_elevation_km = 20.0;
    const VoxelPlanet fixed(tectonics, vp);
    CHECK_NEAR(fixed.min_elevation_km(), -20.0, 0.0);
    std::uint32_t fixed_highest = 0;
    for (const Column& c : fixed.columns()) fixed_highest = std::max(fixed_highest, c.rock_shells);
    CHECK(fixed_highest < 30u);
}

TEST_CASE(voxel_planet_equalization) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 6;
    vp.grid.num_shells = 40;
    for (const double eq : {0.0, 0.5, 1.0}) {
        vp.equalization = eq;
        vp.sea = SeaLevel::at_elevation(0.0);
        const VoxelPlanet planet(tectonics, vp);
        // The map stays monotonic and invertible.
        double prev = -1.0;
        for (int i = 0; i <= 100; ++i) {
            const double e = planet.min_elevation_km() +
                             (planet.max_elevation_km() - planet.min_elevation_km()) * i / 100.0;
            const double r = planet.radius_of(e);
            CHECK(r >= prev);
            prev = r;
            CHECK_NEAR(planet.radius_of(planet.elevation_of(r)), r, 1e-9);
        }
        // The table of the shells' elevations follows it.
        const RadialLayers& layers = planet.grid().layers();
        CHECK(planet.boundary_elevation_km(layers.num_shells()) == planet.elevation_of(layers.r_max()));
        for (std::uint32_t k = 0; k < layers.num_shells(); ++k) {
            const auto [ri, ro] = layers.shell_interval(k);
            CHECK(planet.boundary_elevation_km(k) == planet.elevation_of(ri));
            CHECK(planet.shell_elevation_km(k) == planet.elevation_of(0.5 * (ri + ro)));
        }
        // Full equalization lets the sea flood any share of the surface to
        // within about one shell's worth of area.
        if (eq == 1.0) {
            for (int i = 1; i < 40; ++i) {
                vp.sea = SeaLevel::ocean_fraction(0.025 * i);
                CHECK(std::abs(VoxelPlanet(tectonics, vp).ocean_fraction() - 0.025 * i) < 0.03);
            }
        }
    }
    vp.equalization = 1.5;
    CHECK_THROWS(VoxelPlanet(tectonics, vp));
}

TEST_CASE(voxel_planet_moves_the_sea_after_building) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 6;
    vp.sea = SeaLevel::at_elevation(0.0);
    VoxelPlanet planet(tectonics, vp);
    const std::vector<Column> before = planet.columns();
    const std::uint32_t shells = planet.grid().layers().num_shells();

    // Every shell count, up and down; the rock never changes and the result
    // matches a planet built with that sea from the start.
    double prev = -1.0;
    for (std::uint32_t k = 0; k <= shells; ++k) {
        planet = planet.with_sea_shells(k);
        CHECK(planet.sea_shells() == k);
        CHECK(planet.ocean_fraction() >= prev);
        CHECK_NEAR(planet.ocean_fraction(), planet.flooded_fraction(k), 1e-12);
        prev = planet.ocean_fraction();
        for (std::size_t i = 0; i < before.size(); ++i) {
            const Column& c = planet.columns()[i];
            CHECK(c.rock_shells == before[i].rock_shells);
            CHECK(c.rock_shells + planet.water_shells(c) == std::max(c.rock_shells, k));
        }
        // params().sea now holds the matching elevation, which rebuilds the same sea.
        CHECK(planet.params().sea.mode == SeaLevel::Mode::Elevation);
        CHECK(VoxelPlanet(tectonics, planet.params()).sea_shells() == k);
    }
    CHECK(planet.ocean_fraction() > 0.99);  // only the highest columns fill every shell
    planet = planet.with_sea_shells(shells + 10);  // clamped
    CHECK(planet.sea_shells() == shells);

    planet = planet.with_sea_level(SeaLevel::ocean_fraction(0.6));
    vp.sea = SeaLevel::ocean_fraction(0.6);
    CHECK(planet.sea_shells() == VoxelPlanet(tectonics, vp).sea_shells());
    CHECK_THROWS(planet.with_sea_level(SeaLevel::ocean_fraction(1.5)));
}

TEST_CASE(voxel_planet_shares_its_terrain) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 5;
    const VoxelPlanet planet(tectonics, vp);
    const std::uint32_t sea = planet.sea_shells();
    // Moving the sea leaves the planet as it was, and copies no terrain.
    const VoxelPlanet deeper = planet.with_sea_shells(sea + 3);
    CHECK(planet.sea_shells() == sea && deeper.sea_shells() == sea + 3);
    CHECK(&deeper.columns() == &planet.columns());
    // The same planet is one with the same terrain and sea, however it got there.
    const VoxelPlanet copy = planet;
    CHECK(copy == planet && deeper != planet && deeper.with_sea_shells(sea) == planet);
    CHECK(VoxelPlanet(tectonics, vp) != planet);  // built apart
}
