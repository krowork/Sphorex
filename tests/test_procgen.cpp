#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <sstream>

using namespace sphorex;
using namespace sphorex::procgen;

// ---------------------------------------------------------------------------
// Edge neighbours (core)
// ---------------------------------------------------------------------------

TEST_CASE(edge_neighbors_are_symmetric_and_distinct) {
    for (int depth = 0; depth <= 6; ++depth) {
        for (const SurfaceCell& cell : surface_cells(depth)) {
            const CellId id = cell.id.with_shell(3);
            const auto n = edge_neighbors(id);
            CHECK(n[0] != n[1] && n[1] != n[2] && n[0] != n[2]);
            for (const CellId& other : n) {
                CHECK(other != id);
                CHECK(other.depth() == depth);
                CHECK(other.shell() == 3u);
                const auto back = edge_neighbors(other);
                CHECK(std::count(back.begin(), back.end(), id) == 1);
            }
            // The neighbour across edge b–c shares the vertices b and c.
            const SphericalTri t = surface_triangle(id);
            const SphericalTri across = surface_triangle(n[0]);
            int shared = 0;
            for (const Vec3& p : {across.a, across.b, across.c}) {
                if ((p - t.b).length() < 1e-12 || (p - t.c).length() < 1e-12) ++shared;
            }
            CHECK(shared == 2);
        }
    }
}

// ---------------------------------------------------------------------------
// Noise
// ---------------------------------------------------------------------------

TEST_CASE(noise_is_deterministic_and_bounded) {
    const GradientNoise a(42), b(42), c(43);
    double max_abs = 0.0;
    bool differs = false;
    for (int i = 0; i < 2000; ++i) {
        const Vec3 p{0.37 * i - 100.0, 0.11 * i, -0.53 * i + 7.0};
        CHECK(a(p) == b(p));
        if (a(p) != c(p)) differs = true;
        max_abs = std::max(max_abs, std::abs(a(p)));
        CHECK(std::abs(a.fbm(p, 5)) <= 1.5);
    }
    CHECK(differs);
    CHECK(max_abs > 0.2 && max_abs <= 1.5);
    CHECK_NEAR(a(Vec3{3, -2, 5}), 0.0, 1e-15);  // zero at lattice points
}

// ---------------------------------------------------------------------------
// Tectonics
// ---------------------------------------------------------------------------

TEST_CASE(tectonics_is_deterministic) {
    TectonicParams p;
    p.seed = 7;
    const TectonicPlanet a(p), b(p);
    p.seed = 8;
    const TectonicPlanet c(p);
    bool differs = false;
    for (const SurfaceCell& cell : surface_cells(4)) {
        const Vec3 d = cell.tri.centroid();
        const TerrainSample sa = a.sample(d);
        const TerrainSample sb = b.sample(d);
        CHECK(sa.plate == sb.plate && sa.elevation_km == sb.elevation_km);
        if (c.sample(d).elevation_km != sa.elevation_km) differs = true;
    }
    CHECK(differs);
}

TEST_CASE(tectonics_plates_cover_the_sphere) {
    TectonicParams p;
    p.plate_count = 9;
    p.continental_fraction = 0.4;
    const TectonicPlanet planet(p);
    CHECK(planet.plates().size() == 9u);

    double area = 0.0;
    for (const Plate& plate : planet.plates()) {
        CHECK_NEAR(plate.center.length(), 1.0, 1e-12);
        CHECK(plate.area_fraction > 0.0);
        area += plate.area_fraction;
    }
    CHECK_NEAR(area, 1.0, 1e-9);
    CHECK(std::abs(planet.continental_area_fraction() - 0.4) < 0.2);

    std::set<int> seen;
    for (const SurfaceCell& cell : surface_cells(5)) {
        const Vec3 d = cell.tri.centroid();
        const TerrainSample s = planet.sample(d);
        CHECK(s.plate >= 0 && s.plate < 9);
        CHECK(s.neighbor_plate != s.plate);
        CHECK(s.boundary_distance_km >= 0.0);
        CHECK(s.crust == planet.plates()[static_cast<std::size_t>(s.plate)].crust);
        CHECK(std::isfinite(s.elevation_km));
        seen.insert(s.plate);
        // The fictitious motion is tangent to the sphere.
        CHECK_NEAR(dot(planet.plates()[static_cast<std::size_t>(s.plate)].motion_at(d), d), 0.0, 1e-12);
    }
    CHECK(seen.size() == 9u);
}

TEST_CASE(tectonics_continental_fraction_extremes) {
    TectonicParams p;
    p.continental_fraction = 0.0;
    const TectonicPlanet oceans(p);
    for (const Plate& plate : oceans.plates()) CHECK(plate.crust == CrustType::Oceanic);
    p.continental_fraction = 1.0;
    const TectonicPlanet land(p);
    for (const Plate& plate : land.plates()) CHECK(plate.crust == CrustType::Continental);

    // Without boundary features or noise, the elevation is the crust base level.
    p.continental_fraction = 0.0;
    p.roughness_km = 0.0;
    p.relief.oceanic_variation_km = 0.0;
    p.relief.ridge_height_km = 0.0;
    p.relief.transform_height_km = 0.0;
    p.relief.trench_depth_km = 0.0;
    p.relief.island_arc_height_km = 0.0;
    const TectonicPlanet flat(p);
    for (const SurfaceCell& cell : surface_cells(3)) {
        CHECK_NEAR(flat.sample(cell.tri.centroid()).elevation_km, p.relief.oceanic_elevation_km, 1e-12);
    }
}

TEST_CASE(tectonics_boundaries_build_relief) {
    // Over many seeds, convergent boundaries next to continents raise ranges
    // and trenches appear on the oceanic side of subduction zones.
    double max_elevation = -1e9;
    double min_elevation = 1e9;
    int convergent = 0, divergent = 0, transform = 0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        TectonicParams p;
        p.seed = seed;
        const TectonicPlanet planet(p);
        for (const SurfaceCell& cell : surface_cells(6)) {
            const TerrainSample s = planet.sample(cell.tri.centroid());
            max_elevation = std::max(max_elevation, s.elevation_km);
            min_elevation = std::min(min_elevation, s.elevation_km);
            convergent += s.boundary == BoundaryType::Convergent;
            divergent += s.boundary == BoundaryType::Divergent;
            transform += s.boundary == BoundaryType::Transform;
        }
    }
    CHECK(convergent > 0 && divergent > 0 && transform > 0);
    CHECK(max_elevation > 4.0);
    CHECK(min_elevation < -7.0);
}

TEST_CASE(tectonics_rejects_invalid_parameters) {
    TectonicParams p;
    p.plate_count = 1;
    CHECK_THROWS(TectonicPlanet(p));
    p = {};
    p.continental_fraction = 1.5;
    CHECK_THROWS(TectonicPlanet(p));
    p = {};
    p.relief.trench_width_km = 0.0;
    CHECK_THROWS(TectonicPlanet(p));
}

// ---------------------------------------------------------------------------
// Voxel planet
// ---------------------------------------------------------------------------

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
        CHECK(c.rock_shells + c.water_shells <= 24);
        CHECK(*planet.column_index(c.surface.id.with_shell(5)) == i);
        // Water exactly fills the gap between the rock and the sea surface.
        if (c.water_shells > 0) CHECK(c.rock_shells + c.water_shells == planet.sea_shells());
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
    // The relief spans the whole grid: one shell at the bottom, all of them at the top.
    CHECK(lowest == 1u);
    CHECK(highest == 30u);
    CHECK(fitted.min_elevation_km() < fitted.max_elevation_km());
    CHECK_NEAR(fitted.km_per_shell() * 30.0, fitted.max_elevation_km() - fitted.min_elevation_km(), 1e-9);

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
        planet.set_sea_shells(k);
        CHECK(planet.sea_shells() == k);
        CHECK(planet.ocean_fraction() >= prev);
        CHECK_NEAR(planet.ocean_fraction(), planet.flooded_fraction(k), 1e-12);
        prev = planet.ocean_fraction();
        for (std::size_t i = 0; i < before.size(); ++i) {
            const Column& c = planet.columns()[i];
            CHECK(c.rock_shells == before[i].rock_shells);
            CHECK(c.rock_shells + c.water_shells == std::max(c.rock_shells, k));
        }
        // params().sea now holds the matching elevation, which rebuilds the same sea.
        CHECK(planet.params().sea.mode == SeaLevel::Mode::Elevation);
        CHECK(VoxelPlanet(tectonics, planet.params()).sea_shells() == k);
    }
    CHECK(planet.ocean_fraction() > 0.99);  // only the highest columns fill every shell
    planet.set_sea_shells(shells + 10);  // clamped
    CHECK(planet.sea_shells() == shells);

    planet.set_sea_level(SeaLevel::ocean_fraction(0.6));
    vp.sea = SeaLevel::ocean_fraction(0.6);
    CHECK(planet.sea_shells() == VoxelPlanet(tectonics, vp).sea_shells());
    CHECK_THROWS(planet.set_sea_level(SeaLevel::ocean_fraction(1.5)));
}

// ---------------------------------------------------------------------------
// Named parameters
// ---------------------------------------------------------------------------

TEST_CASE(parameters_round_trip) {
    PlanetConfig config;
    set_parameter(config, "seed", "99");
    set_parameter(config, "relief.trench_depth_km = 8.5");
    set_parameter(config, "grid.num_shells=64");
    set_parameter(config, "grid.radial_mode", "constant_volume");
    set_parameter(config, "fit_elevation_range", "false");
    set_parameter(config, "sea.mode", "ocean_fraction");
    set_parameter(config, "sea.value", "0.7");
    CHECK(config.tectonics.seed == 99u);
    CHECK(config.tectonics.relief.trench_depth_km == 8.5);
    CHECK(config.voxels.grid.num_shells == 64u);
    CHECK(config.voxels.grid.radial_mode == RadialMode::ConstantVolume);
    CHECK(!config.voxels.fit_elevation_range);
    CHECK(config.voxels.sea.mode == SeaLevel::Mode::OceanFraction);

    std::stringstream file;
    save_parameters(config, file);
    PlanetConfig loaded;
    load_parameters(loaded, file);
    const auto a = list_parameters(config);
    const auto b = list_parameters(loaded);
    CHECK(a.size() == b.size() && a.size() > 50u);
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) CHECK(a[i].name == b[i].name && a[i].value == b[i].value);

    CHECK_THROWS(set_parameter(config, "no_such_parameter", "1"));
    CHECK_THROWS(set_parameter(config, "plate_count", "twelve"));
    CHECK_THROWS(set_parameter(config, "plate_count", "12abc"));
    CHECK_THROWS(set_parameter(config, "grid.radial_mode", "spiral"));
    CHECK_THROWS(set_parameter(config, "seed 5"));
    std::stringstream bad("# comment\nseed = 3\nplate_count = x\n");
    CHECK_THROWS(load_parameters(config, bad));
}
