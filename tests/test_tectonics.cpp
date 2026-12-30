// Tests of the plates and their relief.
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;

TEST_CASE(tectonics_is_deterministic) {
    TectonicParams p;
    p.seed = 7;
    const TectonicPlanet a(p), b(p);
    p.seed = 8;
    const TectonicPlanet c(p);
    bool differs = false;
    for (const SurfaceCell& cell : surface_cells(4)) {
        const Vec3 d = cell.quad.centroid();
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
        const Vec3 d = cell.quad.centroid();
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
    p.hotspots.count = 0;
    const TectonicPlanet flat(p);
    for (const SurfaceCell& cell : surface_cells(3)) {
        CHECK_NEAR(flat.sample(cell.quad.centroid()).elevation_km, p.relief.oceanic_elevation_km, 1e-12);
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
            const TerrainSample s = planet.sample(cell.quad.centroid());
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

TEST_CASE(tectonics_hotspots_leave_chains) {
    TectonicParams p;
    p.seed = 2;
    const TectonicPlanet planet(p);
    const std::vector<Volcano>& all = planet.volcanoes();
    std::set<int> chains;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Volcano& v = all[i];
        chains.insert(v.hotspot);
        CHECK_NEAR(v.center.length(), 1.0, 1e-12);
        CHECK(planet.plates()[static_cast<std::size_t>(v.plate)].crust == CrustType::Oceanic);
        CHECK(planet.sample(v.center).plate == v.plate);
        CHECK(v.top_km <= p.relief.oceanic_elevation_km + p.hotspots.height_km);
        const bool youngest = i == 0 || all[i - 1].hotspot != v.hotspot;
        CHECK(youngest ? v.age_myr == 0.0 : v.age_myr > all[i - 1].age_myr);
        if (youngest) continue;
        // Along the circle that its plate's rotation draws round the pole, but for a step aside.
        const Vec3& rotation = planet.plates()[static_cast<std::size_t>(v.plate)].rotation;
        const double off = dot(v.center - all[i - 1].center, rotation / rotation.length()) * p.planet_radius_km;
        CHECK(std::abs(off) <= 0.7 * p.hotspots.width_km);
    }
    CHECK(chains.size() > 10u && chains.size() < 40u);
}

TEST_CASE(tectonics_hotspots_raise_islands) {
    // Out in the ocean, land that is not there without hotspots; and what they
    // raise is all that changes.
    TectonicParams p;
    p.seed = 2;
    p.roughness_km = 0.0;
    const TectonicPlanet with(p);
    p.hotspots.count = 0;
    const TectonicPlanet without(p);
    CHECK(without.volcanoes().empty());
    int islands = 0, seamounts = 0;
    for (const Volcano& v : with.volcanoes()) {
        const TerrainSample a = with.sample(v.center);
        const TerrainSample b = without.sample(v.center);
        CHECK(a.elevation_km + 1e-9 >= v.top_km);
        CHECK_NEAR(a.elevation_km, b.elevation_km + a.volcano_km, 1e-9);
        if (b.elevation_km < 0.0) ++(a.elevation_km > 0.0 ? islands : seamounts);
    }
    CHECK(islands > 20);
    CHECK(seamounts > 20);
    for (const SurfaceCell& cell : surface_cells(5)) {
        const Vec3 d = cell.quad.centroid();
        const TerrainSample a = with.sample(d);
        CHECK(a.volcano_km >= 0.0 && without.sample(d).volcano_km == 0.0);
        CHECK_NEAR(a.elevation_km, without.sample(d).elevation_km + a.volcano_km, 1e-9);
        // The caps leave none out: near no volcano, nothing is raised.
        double nearest = 1e9;
        for (const Volcano& v : with.volcanoes()) nearest = std::min(nearest, angle_between(d, v.center));
        if (nearest * p.planet_radius_km > 5.0 * p.hotspots.width_km) CHECK(a.volcano_km == 0.0);
    }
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
    p = {};
    p.hotspots.count = -1;
    CHECK_THROWS(TectonicPlanet(p));
    p = {};
    p.hotspots.interval_myr = 0.0;
    CHECK_THROWS(TectonicPlanet(p));
}
