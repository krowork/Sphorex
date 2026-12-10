#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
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
// Star system
// ---------------------------------------------------------------------------

namespace {

StarSystemParams fixed_star_system() {
    StarSystemParams p;
    p.random = false;
    return p;
}

/// Longitude (radians) of the star in the body frame.
double star_longitude(const StarSystem& s, double t) {
    const Vec3 d = s.star_direction(t);
    return std::atan2(d.y, d.x);
}

double wrap_angle(double a) { return std::remainder(a, 2.0 * kPi); }

}  // namespace

TEST_CASE(kepler_equation_is_solved) {
    for (double e : {0.0, 0.1, 0.5, 0.9, 0.99}) {
        for (int i = -50; i < 50; ++i) {
            const double M = kPi * i / 50.0;
            const double E = solve_kepler(M, e);
            CHECK_NEAR(E - e * std::sin(E), M, 1e-12);
        }
    }
    CHECK_NEAR(solve_kepler(1.234, 0.0), 1.234, 1e-15);
}

TEST_CASE(star_system_third_law) {
    StarSystemParams p = fixed_star_system();
    CHECK_NEAR(StarSystem(p).year_days(), StarSystem::kSiderealYearDays, 1e-9);
    p.semi_major_axis_au = 4.0;  // T ∝ a^1.5
    CHECK_NEAR(StarSystem(p).year_days(), 8.0 * StarSystem::kSiderealYearDays, 1e-6);
    p.star_mass_solar = 4.0;  // T ∝ M^-0.5
    CHECK_NEAR(StarSystem(p).year_days(), 4.0 * StarSystem::kSiderealYearDays, 1e-6);
}

TEST_CASE(star_system_second_law_and_distance) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.4;
    p.periapsis_longitude_deg = 70.0;
    const StarSystem s(p);
    const double T = s.year_days();
    // At periapsis (t = 0) and apoapsis (t = T/2).
    CHECK_NEAR(s.star_distance_au(0.0), 0.6, 1e-12);
    CHECK_NEAR(s.star_distance_au(0.5 * T), 1.4, 1e-12);
    // Equal areas in equal times: area swept in [t, t + dt] (fan of thin triangles).
    auto swept = [&](double t0, double dt) {
        double area = 0.0;
        Vec3 prev = s.planet_position_au(t0);
        for (int i = 1; i <= 2000; ++i) {
            const Vec3 next = s.planet_position_au(t0 + dt * i / 2000.0);
            area += 0.5 * cross(prev, next).length();
            prev = next;
        }
        return area;
    };
    const double dt = 0.05 * T;
    const double a0 = swept(0.0, dt);
    for (double t0 : {0.13 * T, 0.4 * T, 0.47 * T, 0.8 * T}) CHECK_NEAR(swept(t0, dt) / a0, 1.0, 1e-5);
    // A whole orbit sweeps the ellipse: π a b.
    double total = 0.0;
    for (int k = 0; k < 20; ++k) total += swept(k * dt, dt);
    CHECK_NEAR(total, kPi * std::sqrt(1.0 - 0.16), 1e-5);
}

TEST_CASE(star_system_seasons_follow_the_obliquity) {
    for (double obliquity : {0.0, 23.44, 60.0, 120.0}) {
        StarSystemParams p = fixed_star_system();
        p.obliquity_deg = obliquity;
        p.eccentricity = 0.2;
        p.periapsis_longitude_deg = 33.0;
        const StarSystem s(p);
        const double eps = std::min(obliquity, 180.0 - obliquity) * kPi / 180.0;
        double lo = 10.0, hi = -10.0;
        for (int i = 0; i < 20000; ++i) {
            const double t = s.year_days() * i / 20000.0;
            CHECK_NEAR(s.star_direction(t).length(), 1.0, 1e-12);
            const double lat = s.subsolar_latitude(t);
            lo = std::min(lo, lat);
            hi = std::max(hi, lat);
        }
        CHECK_NEAR(hi, eps, 1e-4);
        CHECK_NEAR(lo, -eps, 1e-4);
    }
    // Azimuth 0: northern summer solstice at periapsis.
    StarSystemParams p = fixed_star_system();
    p.obliquity_deg = 30.0;
    const StarSystem s(p);
    CHECK_NEAR(s.subsolar_latitude(0.0), 30.0 * kPi / 180.0, 1e-9);
    CHECK_NEAR(s.subsolar_latitude(0.5 * s.year_days()), -30.0 * kPi / 180.0, 1e-9);
}

TEST_CASE(star_system_solar_day) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    p.obliquity_deg = 0.0;
    p.sidereal_day_hours = 20.0;
    const StarSystem s(p);
    const double sol = s.solar_day_hours();
    CHECK_NEAR(1.0 / sol, 1.0 / 20.0 - 1.0 / (24.0 * s.year_days()), 1e-15);
    // The star comes back to the same longitude after one solar day, and is on
    // the opposite side after half of one; it moves westwards (−longitude).
    for (double t : {0.0, 17.3, 200.0}) {
        CHECK_NEAR(wrap_angle(star_longitude(s, t + sol / 24.0) - star_longitude(s, t)), 0.0, 1e-9);
        CHECK_NEAR(std::abs(wrap_angle(star_longitude(s, t + sol / 48.0) - star_longitude(s, t))), kPi, 1e-9);
        CHECK(wrap_angle(star_longitude(s, t + 0.01) - star_longitude(s, t)) < 0.0);
    }
    // Retrograde spin: the solar day is shorter than the sidereal one.
    p.obliquity_deg = 180.0;
    CHECK(StarSystem(p).solar_day_hours() < 20.0);
}

TEST_CASE(star_system_tidal_lock) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    p.obliquity_deg = 0.0;
    p.sidereal_day_hours = 24.0 * StarSystem(p).year_days();
    const StarSystem s(p);
    CHECK(std::isinf(s.solar_day_hours()));
    const Vec3 d0 = s.star_direction(0.0);
    for (double t : {1.0, 50.0, 123.4, 1000.0}) CHECK_NEAR((s.star_direction(t) - d0).length(), 0.0, 1e-9);
}

TEST_CASE(star_system_irradiance) {
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    const StarSystem s(p);
    const Vec3 d = s.star_direction(3.0);
    CHECK_NEAR(s.irradiance(3.0, d * 5.0), StarSystem::kSolarConstant, 1e-9);
    CHECK(s.irradiance(3.0, -d) == 0.0);
    p.semi_major_axis_au = 2.0;
    p.star_luminosity_solar = 2.0;
    CHECK_NEAR(StarSystem(p).flux(0.0), 0.5 * StarSystem::kSolarConstant, 1e-9);
    // Without a luminosity it comes from the mass; a given one is kept.
    p.semi_major_axis_au = 1.0;
    p.star_mass_solar = 0.8;
    CHECK(StarSystem(p).params().star_luminosity_solar == 2.0);
    p.star_luminosity_solar = 0.0;
    CHECK_NEAR(StarSystem(p).params().star_luminosity_solar, std::pow(0.8, 3.5), 1e-12);
    CHECK_NEAR(StarSystem(p).flux(0.0), std::pow(0.8, 3.5) * StarSystem::kSolarConstant, 1e-9);
    p.star_luminosity_solar = -1.0;
    CHECK_THROWS(StarSystem(p));
}

TEST_CASE(daily_mean_insolation) {
    constexpr double kD = kPi / 180.0;
    // Equinox: 1/π at the equator, nothing at the poles.
    CHECK_NEAR(daily_mean_insolation_factor(0.0, 0.0), 1.0 / kPi, 1e-15);
    CHECK_NEAR(daily_mean_insolation_factor(90.0 * kD, 0.0), 0.0, 1e-12);
    // Solstice: polar day (sin δ at the pole) and polar night.
    CHECK_NEAR(daily_mean_insolation_factor(90.0 * kD, 23.0 * kD), std::sin(23.0 * kD), 1e-12);
    CHECK(daily_mean_insolation_factor(-80.0 * kD, 23.0 * kD) == 0.0);
    CHECK(daily_mean_insolation_factor(80.0 * kD, 23.0 * kD) > daily_mean_insolation_factor(0.0, 23.0 * kD));
    // Energy balance: the area-weighted mean over the sphere is 1/4 for any declination.
    for (double d : {0.0, 10.0, 23.44, 60.0, 90.0}) {
        double sum = 0.0;
        constexpr int kSteps = 4000;
        for (int i = 0; i < kSteps; ++i) {
            const double phi = -0.5 * kPi + kPi * (i + 0.5) / kSteps;
            sum += daily_mean_insolation_factor(phi, d * kD) * std::cos(phi) * (kPi / kSteps);
        }
        CHECK_NEAR(0.5 * sum, 0.25, 1e-6);
    }

    // It matches the instantaneous irradiance averaged over one turn (a very
    // long year keeps the declination fixed during the day).
    StarSystemParams p = fixed_star_system();
    p.semi_major_axis_au = 100.0;
    p.eccentricity = 0.0;
    p.obliquity_deg = 30.0;
    p.mean_anomaly_deg = -60.0;  // declination ≈ 15°
    const StarSystem s(p);
    const double day = s.solar_day_hours() / 24.0;
    for (double lat : {-70.0, -20.0, 0.0, 45.0, 80.0}) {
        const double phi = lat * kD;
        const Vec3 point{std::cos(phi), 0.0, std::sin(phi)};
        double sum = 0.0;
        constexpr int kSamples = 20000;
        for (int i = 0; i < kSamples; ++i) sum += s.irradiance(day * (i + 0.5) / kSamples, point);
        CHECK_NEAR(sum / kSamples, s.daily_mean_irradiance(0.5 * day, phi), 0.05);
    }
}

TEST_CASE(star_system_random_values) {
    StarSystemParams p;  // random by default
    p.max_obliquity_deg = 40.0;
    p.max_eccentricity = 0.3;
    bool differs = false;
    const StarSystemParams first = resolve_star_system(p, 1);
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        const StarSystemParams r = resolve_star_system(p, seed);
        CHECK(!r.random);
        CHECK(r.obliquity_deg >= 0.0 && r.obliquity_deg <= 40.0);
        CHECK(r.eccentricity >= 0.0 && r.eccentricity <= 0.3);
        CHECK(r.axis_azimuth_deg >= 0.0 && r.axis_azimuth_deg < 360.0);
        if (r.obliquity_deg != first.obliquity_deg) differs = true;
    }
    CHECK(differs);
    CHECK(resolve_star_system(p, 7).obliquity_deg == resolve_star_system(p, 7).obliquity_deg);
    CHECK(StarSystem(p, 7).params().obliquity_deg == resolve_star_system(p, 7).obliquity_deg);
    // Fixed parameters are kept as they are.
    const StarSystemParams f = fixed_star_system();
    CHECK(resolve_star_system(f, 7).obliquity_deg == f.obliquity_deg);

    StarSystemParams bad = fixed_star_system();
    bad.eccentricity = 1.0;
    CHECK_THROWS(StarSystem(bad));
    bad = fixed_star_system();
    bad.sidereal_day_hours = 0.0;
    CHECK_THROWS(StarSystem(bad));
}

// ---------------------------------------------------------------------------
// Zonal climate
// ---------------------------------------------------------------------------

namespace {

/// The zonal model has no sea ice (no latent heat), so ice reacts faster:
/// it is tuned with darker ice and a weaker greenhouse than the map.
ClimateParams zonal_params() {
    ClimateParams p;
    p.albedo_ice = 0.62;
    p.olr_a_wm2 = 203.3;
    return p;
}

}  // namespace

TEST_CASE(climate_earth_like) {
    const ZonalClimate z(StarSystem(fixed_star_system()), zonal_params());
    CHECK(z.converged());
    // Energy balance of the periodic state; the transport conserves energy.
    CHECK_NEAR(z.absorbed_wm2(), z.emitted_wm2(), 0.01);
    const double t = z.global_annual_mean_temperature();
    CHECK(t > 8.0 && t < 20.0);
    // Warm tropics, frozen poles, ice caps on a small share of the surface.
    const int n = z.bands();
    CHECK(z.annual_mean(n / 2) > 20.0);
    CHECK(z.ice_season(0) == 1.0 || z.ice_season(0) > 0.99);
    CHECK(z.ice_season(n - 1) > 0.99);
    CHECK(z.ice_season(n / 2) < 1e-6);
    CHECK(z.permanent_ice_area() > 0.01 && z.permanent_ice_area() < 0.2);
    // Areas sum to one; interpolation agrees with the samples.
    double area = 0.0;
    for (int j = 0; j < n; ++j) area += z.band_area(j);
    CHECK_NEAR(area, 1.0, 1e-12);
    CHECK_NEAR(z.temperature(0.0, z.band_latitude(10)), z.sample(0, 10), 1e-12);
    CHECK_NEAR(z.temperature(z.year_days() * 3.0, z.band_latitude(10)), z.sample(0, 10), 1e-9);
    // Lapse rate above the sea only.
    CHECK_NEAR(z.surface_temperature(5.0, 0.3, 2.0), z.temperature(5.0, 0.3) - 13.0, 1e-12);
    CHECK_NEAR(z.surface_temperature(5.0, 0.3, -3.0), z.temperature(5.0, 0.3), 1e-12);
}

TEST_CASE(climate_seasons_follow_the_star) {
    // Circular orbit: the south is the north half a year later.
    StarSystemParams p = fixed_star_system();
    p.eccentricity = 0.0;
    const ZonalClimate z(StarSystem(p), zonal_params());
    const int n = z.bands();
    const int steps = z.samples_per_year();
    for (int k = 0; k < steps; k += 7) {
        for (int j = 0; j < n; j += 5) {
            CHECK_NEAR(z.sample(k, j), z.sample((k + steps / 2) % steps, n - 1 - j), 0.01);
        }
    }
    // Mid-latitudes have seasons; ice caps grow in winter and shrink in summer.
    CHECK(z.annual_max(n / 4) - z.annual_min(n / 4) > 5.0);
    // (Checked on the northern hemisphere: with a circular orbit the global
    // ice area hardly changes, one cap grows as the other shrinks.)
    double lo = 1.0;
    double hi = 0.0;
    for (int k = 0; k < steps; ++k) {
        double ice = 0.0;
        for (int j = n / 2; j < n; ++j) ice += z.band_area(j) * z.ice_cover(z.sample(k, j));
        lo = std::min(lo, ice);
        hi = std::max(hi, ice);
    }
    CHECK(hi > lo + 0.005);

    // Without obliquity nor eccentricity there are no seasons.
    p.obliquity_deg = 0.0;
    const ZonalClimate flat(StarSystem(p), zonal_params());
    for (int j = 0; j < n; ++j) CHECK(flat.annual_max(j) - flat.annual_min(j) < 0.01);

    // A strongly tilted planet is warmer at the poles than at the equator.
    p.obliquity_deg = 80.0;
    const ZonalClimate tilted(StarSystem(p), zonal_params());
    CHECK(tilted.annual_mean(0) > tilted.annual_mean(n / 2));
    CHECK(tilted.annual_mean(n - 1) > tilted.annual_mean(n / 2));
}

TEST_CASE(climate_ice_albedo_hysteresis) {
    const StarSystem earth(fixed_star_system());
    ClimateParams cold = zonal_params();
    cold.initial_temperature_c = -50.0;
    // The same star allows a partly frozen planet and a snowball.
    const ZonalClimate warm(earth, zonal_params());
    const ZonalClimate snowball(earth, cold);
    CHECK(snowball.converged());
    CHECK(snowball.permanent_ice_area() > 0.999);
    CHECK(snowball.global_annual_mean_temperature() < warm.global_annual_mean_temperature() - 30.0);
    CHECK_NEAR(snowball.absorbed_wm2(), snowball.emitted_wm2(), 0.01);

    // A dimmer star freezes the planet, a brighter one melts all the ice.
    StarSystemParams p = fixed_star_system();
    p.star_luminosity_solar = 0.9;
    CHECK(ZonalClimate(StarSystem(p), zonal_params()).permanent_ice_area() > 0.999);
    p.star_luminosity_solar = 1.15;
    CHECK(ZonalClimate(StarSystem(p), zonal_params()).ice_area(0.0) < 1e-3);
    // So does a stronger greenhouse.
    ClimateParams greenhouse = zonal_params();
    greenhouse.olr_a_wm2 = 180.0;
    CHECK(ZonalClimate(earth, greenhouse).ice_area(0.0) < 1e-3);
}

TEST_CASE(climate_rejects_invalid_parameters) {
    const StarSystem earth(fixed_star_system());
    ClimateParams p = zonal_params();
    p.bands = 2;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.steps_per_year = 4;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.olr_b_wm2k = 0.0;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.mixed_layer_depth_m = -1.0;
    CHECK_THROWS(ZonalClimate(earth, p));
    p = zonal_params();
    p.albedo_ice = 1.5;
    CHECK_THROWS(ZonalClimate(earth, p));
}

// ---------------------------------------------------------------------------
// Climate map (land and sea)
// ---------------------------------------------------------------------------

namespace {

/// (With less sea the default planet's continents stand ~3 km above it:
/// high, snowy plateaus.)
VoxelPlanet climate_test_planet(double ocean) {
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 6;
    vp.grid.num_shells = 24;
    vp.sea = SeaLevel::ocean_fraction(ocean);
    return VoxelPlanet(tectonics, vp);
}

/// Mean seasonal range (max − min) of the mid-latitude cells that are almost
/// all land (or all sea).
double mid_latitude_range(const ClimateMap& m, bool land) {
    double sum = 0.0;
    int count = 0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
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
    const VoxelPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    const ClimateMap m(planet, earth, ClimateParams{});
    CHECK(m.converged());
    CHECK(m.mesh_depth() == 5 && m.cell_count() == 48u * 32u);
    // The heat capacities are fixed: the periodic state balances exactly.
    CHECK_NEAR(m.absorbed_wm2(), m.emitted_wm2(), 0.01);
    CHECK(m.deep_ocean_wm2() == 0.0);
    CHECK_NEAR(m.land_area(), 1.0 - planet.ocean_fraction(), 1e-9);
    double area = 0.0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) area += m.cell_area(i);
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
    for (std::size_t c = 0; c < planet.columns().size(); ++c) {
        const Column& col = planet.columns()[c];
        CHECK(m.column_is_land(c) == (col.water_shells == 0));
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
    const ClimateMap again(planet, earth, ClimateParams{}, &m);
    CHECK(again.spinup_years() < m.spinup_years());
    CHECK_NEAR(again.global_annual_mean_temperature(), t, 0.01);
}

TEST_CASE(climate_map_columns_have_no_seams) {
    // With cells much larger than the columns, neighbouring columns differ
    // as little across the edges of the cells as within them.
    const VoxelPlanet planet = climate_test_planet(0.7);
    ClimateParams p;
    p.grid_depth = 2;
    const ClimateMap m(planet, StarSystem(fixed_star_system()), p);
    std::vector<double> field(m.cell_count());
    for (std::size_t i = 0; i < field.size(); ++i) field[i] = m.cell_annual_mean(i);
    auto seam = [&](auto&& value) {  // mean step across the edges over that within the cells
        double step[2] = {0.0, 0.0};
        double count[2] = {0.0, 0.0};
        for (std::size_t c = 0; c < planet.columns().size(); ++c) {
            for (const std::uint32_t d : planet.columns()[c].neighbors) {
                if (m.column_is_land(c) != m.column_is_land(d)) continue;
                const int across = m.column_cell(c) == m.column_cell(d) ? 0 : 1;
                step[across] += std::abs(value(c) - value(d));
                count[across] += 1.0;
            }
        }
        return step[1] / count[1] / (step[0] / count[0]);
    };
    CHECK(seam([&](std::size_t c) { return m.temperature(40.0, c); }) < 1.5);
    CHECK(seam([&](std::size_t c) { return m.column_field(c, field); }) < 1.5);
    const std::vector<double> flat(m.cell_count(), 2.5);
    for (std::size_t c = 0; c < planet.columns().size(); c += 31) CHECK_NEAR(m.column_field(c, flat), 2.5, 1e-12);
}

TEST_CASE(climate_map_aquaplanet_matches_the_zonal_model) {
    // The highest column always keeps one dry cell: an all-sea planet up to
    // a few columns.
    const VoxelPlanet planet = climate_test_planet(1.0);
    const StarSystem earth(fixed_star_system());
    // Without the ice–albedo feedback (whose ice edge is sensitive to the
    // resolution) the mesh and the latitude bands carry the same heat.
    ClimateParams p;
    p.albedo_ice = p.albedo_ocean;
    p.grid_depth = 4;
    const ClimateMap m(planet, earth, p);
    const ZonalClimate z(earth, p);
    CHECK(m.land_area() < 0.01);
    CHECK_NEAR(m.global_annual_mean_temperature(), z.global_annual_mean_temperature(), 0.1);
    for (std::size_t i = 0; i < m.cell_count(); i += 5) {
        const double lat = m.cell_latitude(i);
        const int band = std::clamp(static_cast<int>((lat + 0.5 * kPi) / kPi * z.bands()), 0, z.bands() - 1);
        CHECK(std::abs(m.cell_annual_mean(i) - z.annual_mean(band)) < 1.5);
    }
}

TEST_CASE(climate_map_branches_and_parameters) {
    const VoxelPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    // With bright ice the star allows a warm planet and a snowball, whose
    // sea ice stops at its maximum thickness: the deep ocean then warms it.
    ClimateParams bright;
    bright.albedo_ice = 0.65;
    bright.grid_depth = 4;
    ClimateParams cold = bright;
    cold.initial_temperature_c = -50.0;
    const ClimateMap warm(planet, earth, bright);
    const ClimateMap snowball(planet, earth, cold);
    CHECK(warm.converged() && snowball.converged());
    CHECK(warm.permanent_ice_area() < 0.2);
    CHECK(snowball.permanent_ice_area() > 0.99);
    CHECK(snowball.global_annual_mean_temperature() < warm.global_annual_mean_temperature() - 30.0);
    CHECK(snowball.deep_ocean_wm2() > 0.0);
    CHECK_NEAR(snowball.absorbed_wm2() + snowball.deep_ocean_wm2(), snowball.emitted_wm2(), 0.01);
    for (std::size_t i = 0; i < snowball.cell_count(); i += 7) {
        if (snowball.land_fraction(i) < 1.0) CHECK(snowball.sea_ice_sample(0, i) <= cold.sea_ice_max_m + 1e-9);
    }

    // The mesh never gets finer than the planet.
    ClimateParams fine;
    fine.grid_depth = 9;
    CHECK(ClimateMap(planet, earth, fine).mesh_depth() == 6);

    ClimateParams bad;
    bad.land_heat_capacity_m = 0.0;
    CHECK_THROWS(ClimateMap(planet, earth, bad));
    bad = {};
    bad.grid_depth = 11;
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
    const std::vector<double> wrong_ice(3, 100.0);
    CHECK_THROWS(ClimateMap(planet, earth, bad, nullptr, wrong_ice));
}

TEST_CASE(climate_map_clouds) {
    const VoxelPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    ClimateParams p;
    p.grid_depth = 4;
    const ClimateMap clear_sky(planet, earth, p);
    CHECK(!clear_sky.has_clouds() && clear_sky.cloud_shade_wm2() == 0.0);
    CHECK(clear_sky.cloud_cover_sample(3, 2) == p.cloud_reference_cover);
    const std::size_t size = static_cast<std::size_t>(p.steps_per_year) * clear_sky.cell_count();
    auto uniform = [&](const ClimateParams& params, double cover) {
        return ClimateMap(planet, earth, params, &clear_sky, {}, std::vector<double>(size, cover));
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
    CHECK_THROWS(ClimateMap(planet, earth, p, nullptr, {}, std::vector<double>(5, 0.5)));
}

TEST_CASE(climate_map_sea_ice) {
    const VoxelPlanet planet = climate_test_planet(0.7);
    StarSystemParams sp = fixed_star_system();
    sp.eccentricity = 0.0;
    const StarSystem earth(sp);
    ClimateParams p;
    p.grid_depth = 4;
    const ClimateMap m(planet, earth, p);
    CHECK(m.converged());
    // Sea ice grows in each hemisphere's winter and melts in its summer.
    const int steps = m.samples_per_year();
    double north_lo = 1.0, north_hi = 0.0;
    double thickest = 0.0;
    for (int k = 0; k < steps; ++k) {
        double north = 0.0;
        for (std::size_t i = 0; i < m.cell_count(); ++i) {
            const double h = m.sea_ice_sample(k, i);
            thickest = std::max(thickest, h);
            if (m.cell_latitude(i) > 0.0) north += m.cell_area(i) * (1.0 - m.land_fraction(i)) * m.sea_ice_cover(h);
            // Ice keeps its sea at or below freezing; thin ice tends to the
            // water's freezing point (no jump as it melts out).
            if (h > 0.0) CHECK(m.sea_sample(k, i) <= 0.0);
            if (h > 0.0 && h < 0.02) CHECK(std::abs(m.sea_sample(k, i) - p.sea_freezing_c) < 1.0);
            if (h == 0.0 && m.land_fraction(i) < 1.0) CHECK(m.sea_sample(k, i) >= p.sea_freezing_c - 1e-9);
        }
        north_lo = std::min(north_lo, north);
        north_hi = std::max(north_hi, north);
    }
    CHECK(north_hi > 1.5 * north_lo + 0.005);
    CHECK(thickest > 0.3 && thickest < p.sea_ice_max_m);
    CHECK(m.sea_ice_area(0.0) > 0.0 && m.sea_ice_area(0.0) <= m.ice_area(0.0));
    // Columns: sea ice only at sea, and its cover counts as ice.
    for (std::size_t c = 0; c < planet.columns().size(); c += 3) {
        const double t = 0.1 * m.year_days();
        if (m.column_is_land(c)) {
            CHECK(m.sea_ice_thickness(t, c) == 0.0);
        } else if (m.sea_ice_thickness(t, c) > 1.0) {
            CHECK(m.ice(t, c) > 0.9);
        }
    }
    // Ice sheets on land whiten it and cool its surface by their height.
    std::vector<double> sheet(m.cell_count(), 0.0);
    std::size_t land_cell = 0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        if (m.land_fraction(i) > m.land_fraction(land_cell)) land_cell = i;
    }
    sheet[land_cell] = 2000.0;
    const ClimateMap iced(planet, earth, p, &m, sheet);
    CHECK(iced.land_ice_m(land_cell) == 2000.0);
    CHECK(iced.land_surface_sample(0, land_cell) < iced.land_sample(0, land_cell) - 6.5 * 2.0 + 1e-9);
    CHECK(iced.global_annual_mean_temperature() < m.global_annual_mean_temperature());
}

// ---------------------------------------------------------------------------
// Ice ages
// ---------------------------------------------------------------------------

TEST_CASE(orbital_cycles) {
    const StarSystemParams now = fixed_star_system();
    const OrbitalCycleParams cycles;
    const StarSystemParams same = orbital_state(now, cycles, 0.0);
    CHECK_NEAR(same.obliquity_deg, now.obliquity_deg, 1e-12);
    CHECK_NEAR(same.eccentricity, now.eccentricity, 1e-12);
    CHECK_NEAR(same.axis_azimuth_deg, now.axis_azimuth_deg, 1e-12);
    // Precession turns the axis once per period; the obliquity and the
    // eccentricity peak a quarter of their periods in.
    CHECK_NEAR(orbital_state(now, cycles, 0.5 * cycles.precession_kyr * 1000.0).axis_azimuth_deg,
               now.axis_azimuth_deg + 180.0, 1e-9);
    CHECK_NEAR(orbital_state(now, cycles, 0.25 * cycles.obliquity_kyr * 1000.0).obliquity_deg,
               now.obliquity_deg + cycles.obliquity_amplitude_deg, 1e-9);
    CHECK_NEAR(orbital_state(now, cycles, 0.25 * cycles.eccentricity_kyr * 1000.0).eccentricity,
               now.eccentricity + cycles.eccentricity_amplitude, 1e-9);
    // The eccentricity never goes negative.
    CHECK(orbital_state(now, cycles, 0.75 * cycles.eccentricity_kyr * 1000.0).eccentricity == 0.0);
    CHECK(StarSystem(orbital_state(now, cycles, 12345.0)).year_days() > 0.0);
}

TEST_CASE(glaciation) {
    const auto planet = std::make_shared<const VoxelPlanet>(climate_test_planet(0.7));
    ClimateParams climate;
    climate.grid_depth = 3;
    GlacialParams params;  // snow from the precipitation model

    // A dim star: ice sheets grow, cool the planet and lower the sea.
    StarSystemParams dim = fixed_star_system();
    dim.star_luminosity_solar = 0.95;
    Glaciation cold(planet, StarSystem(dim), climate, params);
    CHECK(cold.years() == 0.0 && cold.history().size() == 1u);
    CHECK(cold.ice_volume_m() == 0.0 && cold.sea_level_change_m() == 0.0);
    cold.advance(9500.0);  // whole steps
    CHECK(cold.years() == 10000.0);
    CHECK(cold.history().size() == 11u);
    CHECK(cold.ice_volume_m() > 0.0 && cold.ice_sheet_area() > 0.0);
    const ClimateMap& m = cold.climate();
    CHECK(cold.shared_precipitation() && cold.shared_precipitation()->cell_count() == m.cell_count());
    CHECK(m.has_clouds());  // the previous step's clouds shade and warm it
    CHECK(m.converged());
    double volume = 0.0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        const double ice = cold.land_ice_m()[i];
        CHECK(ice >= 0.0 && ice <= params.max_ice_m);
        if (m.land_fraction(i) == 0.0) CHECK(ice == 0.0);
        CHECK(m.land_ice_m(i) == ice);  // the climate sees the ice
        volume += m.cell_area(i) * m.land_fraction(i) * ice;
    }
    CHECK_NEAR(cold.ice_volume_m(), volume, 1e-9);
    CHECK_NEAR(cold.sea_level_change_m(), -0.917 * volume / (1.0 - m.land_area()), 1e-9);
    CHECK(cold.history().back().sea_level_change_m == cold.sea_level_change_m());
    CHECK(cold.history().back().global_temperature_c < cold.history().front().global_temperature_c);
    // A copy goes on by itself.
    Glaciation later = cold;
    later.step();
    CHECK(later.years() == 11000.0 && cold.years() == 10000.0);
    CHECK(later.climate().land_ice_m(0) == later.land_ice_m()[0]);
    // The orbit moves with the time.
    CHECK_NEAR(cold.star_params().axis_azimuth_deg, orbital_state(StarSystem(dim).params(), params.cycles, 10000.0).axis_azimuth_deg, 1e-9);

    // A bright star melts every flake.
    StarSystemParams bright = fixed_star_system();
    bright.star_luminosity_solar = 1.08;
    Glaciation warm(planet, StarSystem(bright), climate, params);
    warm.advance(3000.0);
    CHECK(warm.ice_volume_m() == 0.0);

    // The snowfall formula instead of the precipitation model.
    GlacialParams formula = params;
    formula.snowfall_from_precipitation = false;
    formula.snowfall_m_per_year = 1.0;
    Glaciation dry(planet, StarSystem(dim), climate, formula);
    CHECK(dry.shared_precipitation() == nullptr);
    dry.advance(5000.0);
    CHECK(dry.ice_volume_m() > 0.0);

    GlacialParams bad = params;
    bad.step_years = 0.0;
    CHECK_THROWS(Glaciation(planet, StarSystem(dim), climate, bad));
    bad = params;
    bad.ice_flow_per_kyr = 2.0;
    CHECK_THROWS(Glaciation(planet, StarSystem(dim), climate, bad));
}

// ---------------------------------------------------------------------------
// Precipitation
// ---------------------------------------------------------------------------

namespace {

/// Area-weighted mean of a cell value over a latitude range (degrees, |lat|).
template <typename F>
double band_mean(const ClimateMap& m, double from_deg, double to_deg, F value) {
    double sum = 0.0;
    double area = 0.0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        const double lat = std::abs(m.cell_latitude(i)) * 180.0 / kPi;
        if (lat < from_deg || lat >= to_deg) continue;
        sum += m.cell_area(i) * value(i);
        area += m.cell_area(i);
    }
    return area > 0.0 ? sum / area : 0.0;
}

}  // namespace

TEST_CASE(precipitation) {
    const VoxelPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    const ClimateMap m(planet, earth, ClimateParams{});
    const Precipitation pr(m, earth, PrecipitationParams{});
    if (pr.cell_count() != m.cell_count()) throw std::runtime_error("precipitation: wrong mesh");
    CHECK(pr.samples_per_year() == m.samples_per_year());

    // Water is conserved: what evaporates rains (the vapour barely changes
    // over the periodic year). An Earth-like amount.
    CHECK_NEAR(pr.global_precipitation_m(), pr.global_evaporation_m(), 0.02 * pr.global_evaporation_m());
    CHECK(pr.global_precipitation_m() > 0.6 && pr.global_precipitation_m() < 1.5);
    CHECK(pr.land_precipitation_m() < pr.sea_precipitation_m());

    // The thermal equator follows the seasons.
    double south = 1.0;
    double north = -1.0;
    for (int k = 0; k < pr.samples_per_year(); ++k) {
        south = std::min(south, pr.thermal_equator(k));
        north = std::max(north, pr.thermal_equator(k));
    }
    CHECK(south < -3.0 * kPi / 180.0 && north > 3.0 * kPi / 180.0);

    // Wet tropics, dry subtropics, wetter mid-latitudes.
    auto annual = [&](std::size_t i) { return pr.annual_precipitation_m(i); };
    const double tropics = band_mean(m, 0.0, 10.0, annual);
    const double subtropics = band_mean(m, 25.0, 38.0, annual);
    const double mid = band_mean(m, 48.0, 65.0, annual);
    CHECK(tropics > 2.5 * subtropics);
    CHECK(mid > 1.3 * subtropics);

    // Trade winds blow from the east, the westerlies from the west.
    const std::vector<SurfaceCell> cells = surface_cells(m.mesh_depth());
    auto eastward = [&](std::size_t i) {
        const Vec3 east = tangent_frame(cells[i].tri.centroid()).east;
        double sum = 0.0;
        for (int k = 0; k < pr.samples_per_year(); ++k) sum += dot(pr.wind_sample(k, i), east);
        return sum / pr.samples_per_year();
    };
    CHECK(band_mean(m, 8.0, 22.0, eastward) < -1.0);
    CHECK(band_mean(m, 38.0, 55.0, eastward) > 1.0);

    // Rates and states stay physical; snow is part of the precipitation.
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        CHECK(pr.annual_precipitation_m(i) >= 0.0);
        CHECK(pr.annual_snowfall_m(i) <= pr.annual_precipitation_m(i) + 1e-12);
        for (int k = 0; k < pr.samples_per_year(); k += 7) {
            CHECK(pr.vapor_sample(k, i) >= 0.0);
            CHECK(pr.cloud_water_sample(k, i) >= 0.0);
            CHECK(pr.cloud_cover_sample(k, i) >= 0.0 && pr.cloud_cover_sample(k, i) <= 1.0);
            CHECK(pr.soil_sample(k, i) >= 0.0 && pr.soil_sample(k, i) <= 1.0);
            CHECK(std::abs(dot(pr.wind_sample(k, i), pr.wind_sample(k, i))) <= 4.0 * 8.0 * 8.0 + 1e-9);
        }
    }
    CHECK(band_mean(m, 80.0, 90.1, [&](std::size_t i) { return pr.annual_snowfall_m(i); }) > 0.0 ||
          band_mean(m, 80.0, 90.1, annual) < 0.05);
    CHECK_NEAR(pr.precipitation(pr.year_days() * 3.0 + 1.0, 5), pr.precipitation(1.0, 5), 1e-12);

    // Clouds: overcast under the thermal equator and the storm tracks, clearer
    // under the subtropical highs; carried by a faster wind than the vapour.
    auto cover = [&](std::size_t i) { return pr.annual_cloud_cover(i); };
    CHECK(pr.global_cloud_cover() > 0.35 && pr.global_cloud_cover() < 0.8);
    CHECK(band_mean(m, 0.0, 10.0, cover) > band_mean(m, 25.0, 38.0, cover) + 0.15);
    CHECK(band_mean(m, 48.0, 65.0, cover) > band_mean(m, 25.0, 38.0, cover) + 0.1);
    CHECK_NEAR(pr.cloud_cover_of(PrecipitationParams{}.cloud_cover_mm), 1.0 - std::exp(-1.0), 1e-12);
    CHECK(pr.cloud_cover_of(0.0) == 0.0);
    const PrecipitationParams defaults;
    const Vec3 carried = pr.cloud_wind_sample(10, 7) - pr.wind_sample(10, 7) * defaults.cloud_wind_scale -
                         pr.wind_shear_sample(10, 7) * defaults.cloud_level_km;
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
    CHECK(pr.cloud_cover_field(3.0).size() == m.cell_count());
    CHECK(pr.cloud_wind_field(3.0).size() == m.cell_count());
    CHECK_NEAR(pr.cloud_cover(pr.year_days() + 2.0, 9), pr.cloud_cover(2.0, 9), 1e-12);

    // Columns read the cells' field, within its neighbourhood's range.
    for (std::size_t c = 0; c < planet.columns().size(); c += 101) {
        const double v = m.column_field(c, pr.annual_precipitation_m());
        CHECK(v >= 0.0);
    }
    CHECK_THROWS(m.column_field(0, std::vector<double>(3, 1.0)));

    // The climate under its own clouds: cloudy tropics cool, and the water
    // cycle is that of the climate returned.
    PrecipitationParams none;
    none.feedback_passes = 0;
    const CloudyClimate plain = solve_cloudy_climate(planet, earth, ClimateParams{}, none);
    CHECK(!plain.climate->has_clouds());
    const CloudyClimate cloudy = solve_cloudy_climate(planet, earth, ClimateParams{}, PrecipitationParams{});
    CHECK(cloudy.climate->has_clouds());
    CHECK(cloudy.precipitation->cell_count() == cloudy.climate->cell_count());
    auto mean_t = [](const ClimateMap& c) { return [&c](std::size_t i) { return c.cell_annual_mean(i); }; };
    CHECK(band_mean(m, 0.0, 10.0, mean_t(*cloudy.climate)) < band_mean(m, 0.0, 10.0, mean_t(*plain.climate)) - 0.3);
    CHECK_NEAR(cloudy.climate->global_annual_mean_temperature(), plain.climate->global_annual_mean_temperature(), 1.5);
    CHECK_NEAR(cloudy.precipitation->global_precipitation_m(), cloudy.precipitation->global_evaporation_m(),
               0.03 * cloudy.precipitation->global_evaporation_m());
    // Going on from it starts under its clouds: one pass, the same climate.
    const CloudyClimate again_cloudy = solve_cloudy_climate(planet, earth, ClimateParams{}, PrecipitationParams{}, &cloudy);
    CHECK(again_cloudy.climate->has_clouds());
    CHECK_NEAR(again_cloudy.climate->global_annual_mean_temperature(), cloudy.climate->global_annual_mean_temperature(), 0.5);

    // A warm start gives the same year.
    const Precipitation again(m, earth, PrecipitationParams{}, &pr);
    CHECK_NEAR(again.global_precipitation_m(), pr.global_precipitation_m(), 0.02 * pr.global_precipitation_m());

    // Clouds that hold more water before they rain are thicker and wider,
    // and the water still balances.
    PrecipitationParams heavy;
    heavy.autoconversion_mm = 0.6;
    const Precipitation thick(m, earth, heavy, &pr);
    CHECK(thick.global_cloud_cover() > pr.global_cloud_cover() + 0.05);
    CHECK_NEAR(thick.global_precipitation_m(), thick.global_evaporation_m(), 0.03 * thick.global_evaporation_m());

    PrecipitationParams bad;
    bad.condensation_humidity = 1.5;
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
}

TEST_CASE(cloud_field) {
    const VoxelPlanet planet = climate_test_planet(0.7);
    const StarSystem earth(fixed_star_system());
    const auto m = std::make_shared<const ClimateMap>(planet, earth, ClimateParams{});
    const auto pr = std::make_shared<const Precipitation>(*m, earth, PrecipitationParams{});
    const CloudField clouds(m, pr, CloudParams{}, 42);
    const double radius_m = m->planet_radius_km() * 1000.0;

    // Random directions, the same every run.
    std::vector<Vec3> dirs;
    std::uint64_t h = 1;
    auto unit = [&]() { return static_cast<double>((h = mix64(h)) >> 11) * 0x1.0p-52 - 1.0; };
    while (dirs.size() < 3000) {
        const double x = unit();
        const double y = unit();
        const double z = unit();
        const Vec3 d{x, y, z};
        if (d.length_squared() <= 1.0 && d.length_squared() > 1e-6) dirs.push_back(d.normalized());
    }

    // Probes interpolate within the mesh.
    for (std::size_t s = 0; s < dirs.size(); s += 50) {
        const CloudField::Probe p = clouds.probe(dirs[s]);
        double sum = 0.0;
        for (double w : p.weight) sum += w;
        CHECK_NEAR(sum, 1.0, 1e-12);
    }

    // On average the clouds hide what the model says, and only where it has clouds.
    const CloudField::Frame frame = clouds.frame(40.0);
    CHECK(frame.cover.size() == 12288 / 2 + 2);  // the clouds' own finer mesh: its vertices (Euler)
    CHECK(frame.wind.size() == frame.cover.size() && frame.origin.size() == frame.cover.size());
    double seen = 0.0;
    double model = 0.0;
    for (const Vec3& d : dirs) {
        const CloudField::Sample s = clouds.sample(clouds.probe(d), frame);
        CHECK(s.cover >= 0.0 && s.cover <= 1.0);
        CHECK(std::abs(dot(s.wind, d)) < 1e-9);
        if (s.cell_cover <= 1e-4) CHECK(s.cover == 0.0);
        seen += s.cover;
        model += s.cell_cover;
    }
    const auto count = static_cast<double>(dirs.size());
    CHECK_NEAR(seen / count, model / count, 0.06);
    CHECK(clouds.threshold(0.2) > clouds.threshold(0.8));
    for (const double c : {0.05, 0.3, 0.77}) CHECK_NEAR(clouds.share_above(clouds.threshold(c)), c, 1e-9);
    CHECK(clouds.share_above(1e9) == 0.0 && clouds.share_above(-1e9) == 1.0);
    // The thickness shares out the clouds' water: its mean over them is 1.
    double thick = 0.0;
    double in_clouds = 0.0;
    for (const Vec3& d : dirs) {
        const CloudField::Sample s = clouds.sample(clouds.probe(d), frame);
        CHECK(s.thickness >= 0.0 && s.thickness <= 2.0);
        if (s.thickness > 0.0 && s.cell_cover > 1e-4) {
            thick += s.thickness;
            in_clouds += 1.0;
        }
    }
    CHECK_NEAR(thick / in_clouds, 1.0, 0.1);

    // The same seed draws the same clouds; another seed, others.
    const CloudField same(m, pr, CloudParams{}, 42);
    const CloudField other(m, pr, CloudParams{}, 43);
    double differ = 0.0;
    for (std::size_t s = 0; s < dirs.size(); s += 10) {
        const CloudField::Origins calm{dirs[s], dirs[s]};
        CHECK(same.pattern(calm, 3.0) == clouds.pattern(calm, 3.0));
        differ += std::abs(other.pattern(calm, 3.0) - clouds.pattern(calm, 3.0));
    }
    CHECK(differ > 0.05 * count / 10.0);

    // The clouds drift with the wind, however it changes from place to place:
    // hours later, the pattern where the wind has carried the air is closer
    // to what it was than the pattern in place (it also evolves, so it is
    // not the same).
    const double t0 = 40.3;
    const double hours = 6.0;
    const CloudField::Frame before = clouds.frame(t0);
    const CloudField::Frame after = clouds.frame(t0 + hours / 24.0);
    double moved = 0.0;
    double still = 0.0;
    for (std::size_t s = 0; s < dirs.size(); s += 3) {
        const CloudField::Probe from = clouds.probe(dirs[s]);
        Vec3 at = dirs[s];
        for (int step = 0; step < 6; ++step) {
            const Vec3 wind = clouds.sample(clouds.probe(at), before).wind;
            at = (at + wind * (hours * 600.0 / radius_m)).normalized();
        }
        const double now = clouds.pattern(clouds.origins(from, before), t0);
        const double later = t0 + hours / 24.0;
        moved += std::abs(clouds.pattern(clouds.origins(clouds.probe(at), after), later) - now);
        still += std::abs(clouds.pattern(clouds.origins(from, after), later) - now);
    }
    CHECK(moved < 0.6 * still);
    // So do the clouds as drawn, with the cover and water of their air.
    double carried = 0.0;
    double in_place = 0.0;
    for (std::size_t s = 0; s < dirs.size(); s += 3) {
        const CloudField::Probe from = clouds.probe(dirs[s]);
        Vec3 at = dirs[s];
        for (int step = 0; step < 6; ++step) {
            at = (at + clouds.sample(clouds.probe(at), before).wind * (hours * 600.0 / radius_m)).normalized();
        }
        const double now = clouds.cloud_depth_km(clouds.sample(from, before));
        carried += std::abs(clouds.cloud_depth_km(clouds.sample(clouds.probe(at), after)) - now);
        in_place += std::abs(clouds.cloud_depth_km(clouds.sample(from, after)) - now);
    }
    CHECK(carried < 0.7 * in_place);
    // The clouds have no seams between the cells of the mesh: on either side
    // of an edge the air's origins and the model's state are the same.
    const SurfaceMesh& mesh = m->mesh();
    for (std::size_t i = 0; i < mesh.size(); i += 7) {
        const auto [p, q] = mesh.tri(i).edge(static_cast<int>(i % 3));
        const Vec3 on_edge = (p * 0.3 + q * 0.7).normalized();
        const Vec3 in = (mesh.centroid(i) - on_edge) * 1e-7;
        const CloudField::Probe inside = clouds.probe(on_edge + in);
        const CloudField::Probe outside = clouds.probe(on_edge - in);
        const CloudField::Origins a = clouds.origins(inside, before);
        const CloudField::Origins b = clouds.origins(outside, before);
        for (std::size_t j = 0; j < 2; ++j) CHECK((a[j] - b[j]).length() < 1e-5);
        const CloudField::Sample sa = clouds.sample(inside, before);
        const CloudField::Sample sb = clouds.sample(outside, before);
        CHECK_NEAR(sa.cell_cover, sb.cell_cover, 1e-5);
        CHECK_NEAR(sa.cloud_water_mm, sb.cloud_water_mm, 1e-5);
        CHECK_NEAR(sa.humidity, sb.humidity, 1e-5);
        CHECK_NEAR(sa.cover, sb.cover, 1e-3);
    }
    // Without wind the air stays where it is, and the clouds still change.
    PrecipitationParams windless;
    windless.cloud_wind_scale = 0.0;
    windless.thermal_wind = 0.0;
    CloudParams stormless;
    stormless.storms = 0;
    const CloudField calm_clouds(m, std::make_shared<const Precipitation>(*m, earth, windless, pr.get()), stormless, 42);
    CHECK(calm_clouds.storms(t0, t0).empty());
    const CloudField::Frame calm_frame = calm_clouds.frame(t0);
    for (std::size_t s = 0; s < dirs.size(); s += 50) {
        for (const Vec3& o : calm_clouds.origins(calm_clouds.probe(dirs[s]), calm_frame)) {
            CHECK((o - dirs[s]).length() < 1e-12);
        }
    }
    // Storms: lows in the mid-latitudes that travel, and whose winds turn
    // anticlockwise around them in the north and clockwise in the south.
    const std::vector<CloudField::Storm> lows = clouds.storms(t0, t0);
    const std::vector<CloudField::Storm> soon = clouds.storms(t0, t0 + 0.01);
    CHECK(!lows.empty() && lows.size() <= 2u * static_cast<std::size_t>(CloudParams{}.storms));
    const CloudField still_air(m, pr, stormless, 42);
    const CloudField::Frame no_storms = still_air.frame(t0);
    std::size_t strong = 0;
    for (const CloudField::Storm& low : lows) {
        CHECK(low.strength >= 0.0 && low.strength < 1.5);
        CHECK(low.turn * low.center.z > 0.0);
        // No jumps: a moment later it is still about there.
        double nearest = 10.0;
        for (const CloudField::Storm& s : soon) nearest = std::min(nearest, angle_between(s.center, low.center));
        CHECK(low.strength < 0.05 || nearest * radius_m < 0.01 * 86400.0 * 60.0);
        if (low.strength < 0.4) continue;
        ++strong;
        const TangentFrame f = tangent_frame(low.center);
        const double reach = CloudParams{}.storm_radius_km * 1000.0 / radius_m;
        double around = 0.0;
        for (int q = 0; q < 8; ++q) {
            const double a = q * kPi / 4.0;
            const Vec3 at = (low.center + (f.east * std::cos(a) + f.north * std::sin(a)) * reach).normalized();
            const Vec3 ahead = f.north * std::cos(a) - f.east * std::sin(a);  // anticlockwise
            const Vec3 added = clouds.sample(clouds.probe(at), before).wind - still_air.sample(still_air.probe(at), no_storms).wind;
            around += dot(added, ahead) / 8.0;
        }
        CHECK(around * low.turn > 0.0);
    }
    CHECK(strong > 0);
    // Their weather: rain under their clouds, taken from around them (the
    // total stays), warm air ahead of them and cold behind (their winds blow
    // from the equator there, and from the pole here).
    const CloudField::Weather weather = clouds.weather(t0, t0);
    const SurfaceMesh fine(8);  // the clouds' mesh
    CHECK(weather.rain.size() == fine.vertices().size() && weather.warmth_k.size() == weather.rain.size());
    const std::vector<double> season_rain = m->mesh().at_vertices(pr->precipitation_field(t0));
    double rain_before = 0.0;
    double rain_after = 0.0;
    double most = 0.0;
    double warmest = 0.0;
    double coldest = 0.0;
    for (std::size_t v = 0; v < fine.vertices().size(); ++v) {
        const std::size_t i = surface_index(locate_surface(fine.vertices()[v], m->mesh_depth()));
        const std::array<std::uint32_t, 3> corner = m->mesh().cell_vertices(i);
        const std::array<double, 3> part = m->mesh().vertex_weights(i, fine.vertices()[v]);
        double mm = 0.0;
        for (std::size_t j = 0; j < 3; ++j) mm += season_rain[corner[j]] * part[j];
        rain_before += fine.vertex_area(v) * mm;
        rain_after += fine.vertex_area(v) * mm * weather.rain[v];
        most = std::max(most, weather.rain[v]);
        warmest = std::max(warmest, weather.warmth_k[v]);
        coldest = std::min(coldest, weather.warmth_k[v]);
    }
    CHECK_NEAR(rain_after, rain_before, 1e-9 * rain_before);
    CHECK(most > 1.5);
    CHECK(warmest > 2.0 && warmest <= CloudField::kMaxStormWarmth);
    CHECK(coldest < -2.0 && coldest >= -CloudField::kMaxStormWarmth);
    double contrast = 0.0;
    for (const CloudField::Storm& low : lows) {
        const Vec3 east = tangent_frame(low.center).east * (CloudParams{}.storm_radius_km * 1000.0 / radius_m);
        contrast += low.strength * (CloudField::at(clouds.probe((low.center + east).normalized()), weather.warmth_k) -
                                    CloudField::at(clouds.probe((low.center - east).normalized()), weather.warmth_k));
    }
    CHECK(contrast > 0.0);
    const CloudField::Weather quiet = still_air.weather(t0, t0);
    for (std::size_t v = 0; v < quiet.rain.size(); v += 97) CHECK(quiet.rain[v] == 1.0 && quiet.warmth_k[v] == 0.0);

    const CloudField::Origins calm{dirs[0], dirs[0]};
    CHECK(clouds.pattern(calm, 0.0) != clouds.pattern(calm, 0.4));

    // Heights: the base at the condensation level (none in saturated air,
    // higher in drier air), the depth holding the cloud's water.
    auto S = [](double cover, double cell_cover, double water_mm, double humidity) {
        CloudField::Sample out;
        out.cover = cover;
        out.cell_cover = cell_cover;
        out.cloud_water_mm = water_mm;
        out.humidity = humidity;
        return out;
    };
    const double a_per_k = pr->params().vapor_per_k;
    CHECK_NEAR(clouds.cloud_base_km(S(0, 0, 0, 1.0)), 0.0, 1e-12);
    CHECK_NEAR(clouds.cloud_base_km(S(0, 0, 0, 0.8)), 0.125 * std::log(1.0 / 0.8) / a_per_k, 1e-12);
    CHECK(clouds.cloud_base_km(S(0, 0, 0, 0.4)) > clouds.cloud_base_km(S(0, 0, 0, 0.7)));
    CHECK_NEAR(clouds.cloud_depth_km(S(1.0, 0.5, 0.0, 0.0)), 0.0, 1e-12);
    const CloudField::Sample wet = S(1.0, 0.5, 0.4, 0.0);
    CHECK_NEAR(clouds.cloud_depth_km(wet), 0.4 / 0.5 / clouds.params().water_content_g_m3, 1e-12);
    CHECK(clouds.cloud_depth_km(S(1.0, 0.5, 0.8, 0.0)) > clouds.cloud_depth_km(wet));
    CHECK(clouds.cloud_depth_km(S(0.5, 0.5, 0.4, 0.0)) < clouds.cloud_depth_km(wet));
    // The model's fields reach the samples.
    const CloudField::Frame at40 = clouds.frame(40.0);
    CHECK(at40.cloud_water.size() == at40.cover.size() && at40.humidity.size() == at40.cover.size());
    double humid = 0.0;
    for (const double rh : at40.humidity) humid = std::max(humid, rh);
    CHECK(humid > 0.5 && humid < 1.5);

    // The clouds take over air cells of the planet, from their base up, and
    // give them back.
    const auto shared_planet = std::make_shared<const VoxelPlanet>(planet);
    const auto shared_clouds = std::make_shared<const CloudField>(m, pr, CloudParams{}, 42);
    PlanetCells cells(shared_planet, nullptr, shared_clouds);
    CHECK(cells.cloud_probes().size() == planet.columns().size());
    const std::size_t air = cells.count(CellKind::Air);
    cells.set_clouds(40.0, 40.0);
    CHECK(cells.count(CellKind::Cloud) > 0 && cells.count(CellKind::Air) + cells.count(CellKind::Cloud) +
                                                  cells.count(CellKind::Rain) + cells.count(CellKind::Snow) == air);
    std::size_t cloudy = 0;
    bool in_air = true;
    std::uint32_t low = cells.num_shells(), high = 0;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        const auto [first, end] = cells.cloud_shells(c);
        if (first >= end) continue;
        ++cloudy;
        CHECK(cells.cloud(c).cover >= PlanetCells::kMinCloudCover);
        in_air = in_air && planet.columns()[c].material(first) == Material::Air && cells.kind(c, first) == CellKind::Cloud;
        in_air = in_air && (end == cells.num_shells() || cells.kind(c, end) == CellKind::Air);
        low = std::min(low, first);
        high = std::max(high, end);
    }
    CHECK(in_air && cloudy > cells.column_count() / 10 && high > low + 2);
    // Each cloud lies above its condensation level over its ground or water,
    // and under the tropopause.
    const RadialLayers& layers = planet.grid().layers();
    bool above_base = true, under_top = true;
    std::size_t lifted = 0;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        const auto [first, end] = cells.cloud_shells(c);
        if (first >= end) continue;
        std::uint32_t ground = 0;
        while (planet.columns()[c].material(ground) != Material::Air) ++ground;
        const double surface = planet.elevation_of(layers.boundary(ground));
        above_base = above_base &&
                     layers.boundary(first) >= planet.radius_of(surface + clouds.cloud_base_km(cells.cloud(c))) - 1e-12;
        under_top = under_top && layers.boundary(end - 1) <
                                     planet.radius_of(planet.sea_level_km() + clouds.params().tropopause_km);
        if (first > ground) ++lifted;
    }
    CHECK(above_base && under_top && lifted > cloudy / 2);
    CHECK(info(CellKind::Cloud).phase == Phase::Gas && !info(CellKind::Cloud).opaque && info(CellKind::Cloud).changes);
    CHECK(info(CellKind::Rock).opaque && std::string(to_string(CellKind::Lake)) == "lake");
    cells.clear_clouds();
    CHECK(cells.count(CellKind::Cloud) == 0 && cells.count(CellKind::Rain) == 0 && cells.count(CellKind::Air) == air);

    // Rain: from the cores of the clouds, none out of them, about the model's
    // on average.
    CloudField::Sample pouring = wet;
    pouring.rain_mm_day = 4.0;
    pouring.thickness = 2.0;
    CHECK_NEAR(clouds.local_rain_mm_day(pouring), 4.0 * 0.75 * 4.0 / 0.5, 1e-12);
    pouring.thickness = 0.0;
    CHECK(clouds.local_rain_mm_day(pouring) == 0.0 && clouds.local_rain_mm_day(S(0.0, 0.5, 0.4, 0.5)) == 0.0);
    std::vector<CloudField::Sample> rain_samples;
    double model_rain = 0.0, shown_rain = 0.0;
    for (const CloudField::Probe& at : cells.cloud_probes()) {
        rain_samples.push_back(clouds.sample(at, at40));
        model_rain += rain_samples.back().rain_mm_day;
        shown_rain += clouds.local_rain_mm_day(rain_samples.back());
    }
    CHECK_NEAR(shown_rain / model_rain, 1.0, 0.25);
    // It falls from the cloud's lowest cell to the ground or water, where there is enough
    // of it; as snow where it is cold, which takes a climate.
    PlanetCells wet_cells(shared_planet, nullptr, shared_clouds, m);
    const std::size_t dry_air = wet_cells.count(CellKind::Air);
    wet_cells.set_clouds(40.0, 40.0);
    const auto dry_shells = wet_cells.place_clouds(rain_samples);  // before their rain
    std::size_t raining = 0, snowing = 0;
    bool falls = true, right_kind = true, enough = true;
    for (std::size_t c = 0; c < wet_cells.column_count(); ++c) {
        const CellKind what = wet_cells.falling(c);
        const auto [first, end] = wet_cells.rain_shells(c);
        const bool wanted = dry_shells[c][0] < dry_shells[c][1] &&
                            clouds.local_rain_mm_day(wet_cells.cloud(c)) >= CloudParams{}.rain_from_mm_day;
        enough = enough && wanted == (what != CellKind::Air);
        if (what == CellKind::Air) {
            falls = falls && first == end;
            continue;
        }
        ++(what == CellKind::Snow ? snowing : raining);
        falls = falls && first < end && end == wet_cells.cloud_shells(c)[0] &&
                wet_cells.cloud_shells(c)[1] == dry_shells[c][1] && end == dry_shells[c][0] + 1 &&
                first > 0 && planet.columns()[c].material(first - 1) != Material::Air;
        for (std::uint32_t s = first; s < end; ++s) falls = falls && wet_cells.kind(c, s) == what;
        const double surface_c = m->surface_temperature(40.0, c) + wet_cells.cloud(c).warmth_k;
        right_kind = right_kind && (what == CellKind::Snow) == (surface_c < pr->params().snow_temperature_c);
    }
    CHECK(falls && right_kind && enough);
    CHECK(raining > 0 && snowing > 0 && raining + snowing < wet_cells.column_count() / 2);
    CHECK(wet_cells.count(CellKind::Rain) >= raining && wet_cells.count(CellKind::Snow) >= snowing);
    CHECK(info(CellKind::Rain).phase == Phase::Gas && !info(CellKind::Rain).opaque && info(CellKind::Snow).changes);
    // Without place_rain() the clouds are dry, and the rain goes with them.
    wet_cells.set_clouds(rain_samples);
    CHECK(wet_cells.count(CellKind::Rain) == 0 && wet_cells.count(CellKind::Snow) == 0);
    wet_cells.clear_clouds();
    CHECK(wet_cells.count(CellKind::Air) == dry_air);
    // A cloud that rains gives it its lowest cell, even on the ground and its
    // only one; a drizzle takes none.
    std::vector<CloudField::Sample> fog(wet_cells.column_count());
    fog[0] = S(1.0, 1.0, 0.1, 1.0);
    fog[0].rain_mm_day = 10.0;
    auto low_shells = wet_cells.place_clouds(fog);
    const std::uint32_t floor = low_shells[0][0];
    const std::uint32_t top = low_shells[0][1];
    CHECK(wet_cells.place_rain(fog, low_shells, 40.0)[0] != CellKind::Air && low_shells[0][0] == floor + 1 &&
          low_shells[0][1] == top);
    auto one_cell = wet_cells.place_clouds(fog);
    one_cell[0] = {floor, floor + 1};
    const std::vector<CellKind> all_rain = wet_cells.place_rain(fog, one_cell, 40.0);
    wet_cells.set_clouds(fog, one_cell, all_rain);
    CHECK(wet_cells.kind(0, floor) == all_rain[0] && all_rain[0] != CellKind::Air);
    CHECK(wet_cells.count(CellKind::Cloud) == 0 && wet_cells.count(CellKind::Air) == dry_air - 1);
    wet_cells.clear_clouds();
    CHECK(wet_cells.count(CellKind::Air) == dry_air);
    fog[0].rain_mm_day = 0.1;
    low_shells = wet_cells.place_clouds(fog);
    CHECK(wet_cells.place_rain(fog, low_shells, 40.0)[0] == CellKind::Air && low_shells[0][0] == floor);
    std::vector<CellKind> falling(wet_cells.column_count(), CellKind::Air);
    falling[0] = CellKind::Rain;
    CHECK_THROWS(wet_cells.set_clouds(fog, low_shells, falling));  // no room under the cloud
    falling[0] = CellKind::Rock;
    CHECK_THROWS(wet_cells.set_clouds(fog, low_shells, falling));
    CHECK_THROWS(wet_cells.set_clouds(fog, low_shells, std::vector<CellKind>(3)));
    CHECK_THROWS(cells.set_clouds(std::vector<CloudField::Sample>(3)));
    const std::vector<CloudField::Sample> clear(cells.column_count());
    std::vector<std::array<std::uint32_t, 2>> shells(cells.column_count(), {0u, 0u});
    cells.set_clouds(clear, shells);
    shells[0] = {0u, 1u};  // in the rock
    CHECK_THROWS(cells.set_clouds(clear, shells));

    CloudParams bad;
    bad.octaves = 0;
    CHECK_THROWS(CloudField(m, pr, bad, 1));
    bad = CloudParams{};
    bad.rain_from_mm_day = -1.0;
    CHECK_THROWS(CloudField(m, pr, bad, 1));
    bad = CloudParams{};
    bad.lifetime_hours = 0.0;
    CHECK_THROWS(CloudField(m, pr, bad, 1));
    bad = CloudParams{};
    bad.water_content_g_m3 = 0.0;
    CHECK_THROWS(CloudField(m, pr, bad, 1));
    bad = CloudParams{};
    bad.storms = -1;
    CHECK_THROWS(CloudField(m, pr, bad, 1));
    bad = CloudParams{};
    bad.storm_days = 0.0;
    CHECK_THROWS(CloudField(m, pr, bad, 1));
    bad = CloudParams{};
    bad.storm_air_hours = -1.0;
    CHECK_THROWS(CloudField(m, pr, bad, 1));
    CHECK_THROWS(CloudField(m, nullptr, CloudParams{}, 1));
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
    set_parameter(config, "orbit.random", "false");
    set_parameter(config, "spin.obliquity_deg", "31.5");
    set_parameter(config, "climate.olr_a_wm2", "195.5");
    set_parameter(config, "glacial.step_years", "500");
    set_parameter(config, "cycles.obliquity_kyr", "50");
    set_parameter(config, "glacial.snowfall_from_precipitation", "false");
    set_parameter(config, "precip.condensation_humidity", "0.85");
    set_parameter(config, "clouds.lifetime_hours", "30");
    CHECK(config.tectonics.seed == 99u);
    CHECK(!config.star_system.random);
    CHECK(config.star_system.obliquity_deg == 31.5);
    CHECK(config.climate.olr_a_wm2 == 195.5);
    CHECK(config.glacial.step_years == 500.0);
    CHECK(config.glacial.cycles.obliquity_kyr == 50.0);
    CHECK(!config.glacial.snowfall_from_precipitation);
    CHECK(config.precipitation.condensation_humidity == 0.85);
    CHECK(config.clouds.lifetime_hours == 30.0);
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

TEST_CASE(former_parameter_names) {
    PlanetConfig config;
    const std::size_t count = list_parameters(config).size();
    set_parameter(config, "rivers.snow_temperature_c", "1.5");
    CHECK(config.precipitation.snow_temperature_c == 1.5);
    set_parameter(config, "glacial.melt_m_per_degree_day", "0.01");
    CHECK_NEAR(config.precipitation.melt_mm_per_degree_day, 9.17, 1e-12);
    set_parameter(config, "rivers.melt_mm_per_degree_day", "3");
    CHECK(config.precipitation.melt_mm_per_degree_day == 3.0);
    std::stringstream speeds("min_plate_speed = 0.4\nmax_plate_speed = 2\nreference_rate = 2\n");
    load_parameters(config, speeds);
    CHECK(config.tectonics.min_plate_speed == 0.2 && config.tectonics.max_plate_speed == 1.0);
    // One radius, whatever the old second one says.
    std::stringstream radii("planet_radius_km = 3000\nprecip.planet_radius_km = 6371\nclimate.bands = 60\nprecip.moisture_scale_km = 2.5\n");
    load_parameters(config, radii);
    CHECK(config.tectonics.planet_radius_km == 3000.0);
    CHECK(list_parameters(config).size() == count);
    for (const ParameterInfo& p : list_parameters(config)) {
        CHECK(p.name != "precip.planet_radius_km" && p.name != "reference_rate" && p.name != "climate.bands");
    }
    CHECK_THROWS(set_parameter(config, "reference_rate", "0"));
    CHECK_THROWS(set_parameter(config, "precip.planet_radius_km", "big"));
}

TEST_CASE(one_planet_radius) {
    // The radius of the tectonics reaches the winds and the rivers.
    TectonicParams small;
    small.planet_radius_km = 3000.0;
    VoxelPlanetParams voxels;
    voxels.grid.depth = 5;
    voxels.sea = SeaLevel::ocean_fraction(0.7);
    const auto planet = std::make_shared<const VoxelPlanet>(TectonicPlanet(small), voxels);
    const StarSystem earth(fixed_star_system());
    const auto m = std::make_shared<const ClimateMap>(*planet, earth, ClimateParams{});
    CHECK(planet->planet_radius_km() == 3000.0 && m->planet_radius_km() == 3000.0);
    const auto pr = std::make_shared<const Precipitation>(*m, earth, PrecipitationParams{});
    const Rivers rivers(planet, m, pr);
    double area = 0.0;
    for (std::size_t c = 0; c < rivers.column_count(); ++c) area += rivers.area_km2(c);
    const double sphere = 4.0 * kPi * 3000.0 * 3000.0;
    CHECK_NEAR(area, sphere, 1e-6 * sphere);
}

// ---------------------------------------------------------------------------
// Ice cells
// ---------------------------------------------------------------------------

TEST_CASE(planet_cells_ice) {
    const auto planet = std::make_shared<const VoxelPlanet>(climate_test_planet(0.7));
    const StarSystem earth(fixed_star_system());
    const ClimateMap open(*planet, earth, ClimateParams{});
    // Ice sheets 2 km thick on the land of the mostly dry mesh cells.
    std::vector<double> sheet(open.cell_count(), 0.0);
    for (std::size_t i = 0; i < sheet.size(); ++i) {
        if (open.land_fraction(i) > 0.5) sheet[i] = 2000.0;
    }
    const auto m = std::make_shared<const ClimateMap>(*planet, earth, ClimateParams{}, &open, sheet);
    PlanetCells cells(planet, nullptr, nullptr, m);
    CHECK(cells.climate() == m.get());
    const auto& cols = planet->columns();
    const RadialLayers& layers = planet->grid().layers();
    std::size_t iced = 0;
    for (std::size_t c = 0; c < cols.size(); ++c) {
        const auto [first, end] = cells.ice_sheet_shells(c);
        const double ice_m = cols[c].water_shells > 0 ? 0.0 : m->land_ice_m(m->column_cell(c));
        if (ice_m == 0.0) {
            CHECK(first == end);
            continue;
        }
        if (first == end) continue;
        ++iced;
        // On the ground, up to the top of the ice.
        CHECK(first == cols[c].rock_shells && cells.kind(c, first - 1) == CellKind::Rock);
        for (std::uint32_t s = first; s < end; ++s) CHECK(cells.kind(c, s) == CellKind::IceSheet);
        CHECK(end == cells.num_shells() || cells.kind(c, end) == CellKind::Air);
        const auto [ri, ro] = layers.shell_interval(end - 1);
        CHECK(0.5 * (ri + ro) < planet->radius_of(cols[c].terrain.elevation_km + 2.0));
    }
    CHECK(iced > 0 && cells.count(CellKind::IceSheet) >= iced);

    // The sea ice freezes the top sea cell where it covers the sea, and
    // thaws with the seasons.
    CHECK(cells.count(CellKind::SeaIce) == 0);
    const std::size_t sea = cells.count(CellKind::Sea);
    std::size_t most = 0;
    for (int k = 0; k < 4; ++k) {
        const double t = 0.25 * k * m->year_days();
        cells.set_sea_ice(t);
        const std::size_t frozen = cells.count(CellKind::SeaIce);
        CHECK(cells.count(CellKind::Sea) + frozen == sea);
        most = std::max(most, frozen);
        for (std::size_t c = 0; c < cols.size(); c += 5) {
            const std::uint32_t shell = cells.sea_ice_shell(c);
            const bool covered = cols[c].water_shells > 0 &&
                                 m->sea_ice_cover(m->sea_ice_thickness(t, c)) >= PlanetCells::kMinSeaIceCover;
            CHECK(covered == (shell < cells.num_shells()));
            if (covered) {
                CHECK(shell + 1 == cols[c].rock_shells + cols[c].water_shells);
                CHECK(cells.kind(c, shell) == CellKind::SeaIce && cells.kind(c, shell + 1) == CellKind::Air);
            }
        }
    }
    CHECK(most > 0);
    CHECK(info(CellKind::SeaIce).changes && !info(CellKind::IceSheet).changes && info(CellKind::IceSheet).opaque);
    cells.clear_sea_ice();
    CHECK(cells.count(CellKind::SeaIce) == 0 && cells.count(CellKind::Sea) == sea);

    // Without a climate there is no ice; a climate of another grid is refused.
    PlanetCells bare(planet);
    CHECK(bare.count(CellKind::IceSheet) == 0);
    CHECK_THROWS(bare.set_sea_ice(0.0));
    VoxelPlanetParams coarser = planet->params();
    coarser.grid.depth = 5;
    const auto other = std::make_shared<const VoxelPlanet>(TectonicPlanet(TectonicParams{}), coarser);
    CHECK_THROWS(PlanetCells(other, nullptr, nullptr, m));
}

// ---------------------------------------------------------------------------
// Rivers
// ---------------------------------------------------------------------------

TEST_CASE(rivers) {
    const auto planet = std::make_shared<const VoxelPlanet>(climate_test_planet(0.7));
    const StarSystem earth(fixed_star_system());
    const auto m = std::make_shared<const ClimateMap>(*planet, earth, ClimateParams{});
    const auto pr = std::make_shared<const Precipitation>(*m, earth, PrecipitationParams{});
    // A low threshold (1000 m3/s at this depth) gives the coarse grid a
    // network dense enough to check.
    RiverParams dense;
    dense.river_min_discharge_m3s = 1000.0 / 64.0;
    const auto shared_rivers = std::make_shared<const Rivers>(planet, m, pr, dense);
    const Rivers& rivers = *shared_rivers;
    const PlanetCells cells(planet, shared_rivers);
    const auto& cols = planet->columns();
    CHECK(rivers.column_count() == cols.size());
    CHECK(cells.column_count() == cols.size() && cells.cloud_probes().empty());
    CHECK(rivers.seasons() == RiverParams{}.seasons);

    const double year_seconds = rivers.year_days() * 86400.0;
    double exorheic = 0.0;
    std::size_t snowy = 0;
    for (std::size_t c = 0; c < cols.size(); ++c) {
        const bool sea = cols[c].water_shells > 0;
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

        CHECK(rivers.discharge_m3s(c) >= 0.0);
        CHECK(rivers.catchment_km2(c) >= rivers.area_km2(c));
        CHECK(rivers.snowfall_m(c) <= rivers.precipitation_m(c) + 1e-12);
        if (rivers.kind(c) != WaterKind::Lake) {
            CHECK(rivers.runoff_m(c) >= 0.0);
            CHECK(rivers.runoff_m(c) <= rivers.precipitation_m(c) + 1e-12);
        }
        if (!rivers.endorheic(c)) exorheic += rivers.runoff_m(c) * rivers.area_km2(c) * 1e6 / year_seconds;
        // The seasons average to the year.
        double mean = 0.0;
        for (int s = 0; s < rivers.seasons(); ++s) mean += rivers.discharge_m3s(s, c) / rivers.seasons();
        CHECK_NEAR(mean, rivers.discharge_m3s(c), 1e-3 * rivers.discharge_m3s(c) + 1e-6);
        CHECK_NEAR(rivers.discharge_at(rivers.year_days() + 10.0, c), rivers.discharge_at(10.0, c),
                   1e-6 * rivers.discharge_m3s(c) + 1e-9);
        // Rivers: the threshold, and orders that never fall downstream.
        CHECK((rivers.kind(c) == WaterKind::River) == (rivers.strahler(c) > 0));
        if (rivers.kind(c) == WaterKind::River) {
            CHECK(rivers.discharge_m3s(c) >= rivers.min_discharge_m3s());
            if (r != Rivers::kNone && rivers.kind(r) == WaterKind::River) CHECK(rivers.strahler(r) >= rivers.strahler(c));
        }
        if (rivers.snowmelt_share(c) > 0.5) ++snowy;
        // PlanetCells: rivers, lakes and dry lake beds take the top rock cell; a
        // lake also the air cells under its level; the rest keeps its material.
        const std::uint32_t top = cols[c].rock_shells - 1;
        CHECK((rivers.lake_shells(c) > 0) <= (rivers.kind(c) == WaterKind::Lake));
        for (std::uint32_t shell = 0; shell < planet->grid().layers().num_shells(); ++shell) {
            const CellKind kind = cells.kind(c, shell);
            const Material material = cols[c].material(shell);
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
        if (rivers.lake_shells(c) > 0) {
            // The lake's level lies above the floor of its highest cell.
            const double level = planet->radius_of(rivers.water_level_km(c));
            CHECK(planet->grid().layers().boundary(top + rivers.lake_shells(c)) < level);
        }
    }
    // Water is conserved: the sea gets the runoff of the land that drains to it.
    CHECK_NEAR(rivers.discharge_to_sea_m3s(), exorheic, 1e-6 * exorheic);
    CHECK(rivers.discharge_to_sea_m3s() > 0.0);
    CHECK(rivers.river_columns() > 0);
    CHECK(rivers.exorheic_land_share() > 0.5 && rivers.exorheic_land_share() <= 1.0);
    CHECK(rivers.max_discharge_m3s() >= rivers.min_discharge_m3s());
    // The threshold doubles with each level coarser than n = 12 (this is 6).
    CHECK(planet->grid().depth() == 6);
    CHECK(rivers.min_discharge_m3s() == 1000.0);
    const Rivers sparse(planet, m, pr);
    CHECK(sparse.min_discharge_m3s() == 64.0 * RiverParams{}.river_min_discharge_m3s);
    CHECK(sparse.river_columns() < rivers.river_columns());
    for (std::size_t c = 0; c < cols.size(); ++c) {
        CHECK(sparse.discharge_m3s(c) == rivers.discharge_m3s(c));
        if (sparse.kind(c) == WaterKind::River) CHECK(sparse.discharge_m3s(c) >= sparse.min_discharge_m3s());
    }

    // A river starts in a basin wide enough and goes on downstream: without
    // that condition there are more rivers, on the same water.
    RiverParams any_width = dense;
    any_width.river_min_basin_width = 0.0;
    const Rivers strips(planet, m, pr, any_width);
    CHECK(rivers.river_columns() < strips.river_columns());
    std::vector<char> from_river(cols.size(), 0);
    for (std::size_t c = 0; c < cols.size(); ++c) {
        const std::uint32_t r = rivers.receiver(c);
        if (rivers.kind(c) == WaterKind::River && r != Rivers::kNone) from_river[r] = 1;
    }
    for (std::size_t c = 0; c < cols.size(); ++c) {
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

    // Snow piles up in the cold and its melt feeds rivers.
    CHECK(snowy > 0);
    std::size_t snow_fed = cols.size();
    for (std::size_t c = 0; c < cols.size(); ++c) {
        if (rivers.kind(c) == WaterKind::River &&
            (snow_fed == cols.size() || rivers.snowmelt_share(c) > rivers.snowmelt_share(snow_fed))) {
            snow_fed = c;
        }
    }
    CHECK(snow_fed < cols.size());
    if (snow_fed < cols.size()) {
        CHECK(rivers.snowmelt_share(snow_fed) > 0.3);
        CHECK(rivers.peak_snowpack_m(snow_fed) > 0.0 || rivers.catchment_km2(snow_fed) > rivers.area_km2(snow_fed));
    }

    // Without snow (warm threshold far below any temperature) nothing melts.
    PrecipitationParams rain_only = pr->params();
    rain_only.snow_temperature_c = -200.0;
    const Rivers warm(planet, m, std::make_shared<const Precipitation>(*m, earth, rain_only));
    for (std::size_t c = 0; c < cols.size(); c += 7) {
        CHECK(warm.snowfall_m(c) == 0.0);
        CHECK(warm.snowmelt_share(c) == 0.0);
    }
    // All the runoff through the ground: rivers flow evenly all year.
    RiverParams steady;
    steady.baseflow_share = 1.0;
    const Rivers even(planet, m, pr, steady);
    for (std::size_t c = 0; c < cols.size(); c += 13) {
        if (even.kind(c) == WaterKind::Sea || even.permanent_snow(c)) continue;
        for (int s = 0; s < even.seasons(); ++s) CHECK_NEAR(even.discharge_m3s(s, c), even.discharge_m3s(c), 1e-3 * even.discharge_m3s(c) + 1e-6);
    }

    RiverParams bad;
    bad.budyko_omega = 1.0;
    CHECK_THROWS(Rivers(planet, m, pr, bad));
    bad = RiverParams{};
    bad.river_min_basin_width = -1.0;
    CHECK_THROWS(Rivers(planet, m, pr, bad));
    bad = RiverParams{};
    bad.baseflow_share = 1.5;
    CHECK_THROWS(Rivers(planet, m, pr, bad));
    bad = RiverParams{};
    bad.seasons = 0;
    CHECK_THROWS(Rivers(planet, m, pr, bad));
    CHECK_THROWS(Rivers(planet, m, nullptr));

    // A lower sea than the climate's (an ice age's): the shelf it uncovers
    // is land, and the water runs over it to the new coast.
    auto lowered = std::make_shared<VoxelPlanet>(*planet);
    lowered->set_sea_shells(planet->sea_shells() - 2);
    const Rivers low(lowered, m, pr);
    const auto& low_cols = lowered->columns();
    std::size_t uncovered = 0;
    for (std::size_t c = 0; c < cols.size(); ++c) {
        CHECK((low.kind(c) == WaterKind::Sea) == (low_cols[c].water_shells > 0));
        if (cols[c].water_shells == 0 || low_cols[c].water_shells > 0) continue;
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
