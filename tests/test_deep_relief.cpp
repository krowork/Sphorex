// Tests of the parts of a DeepTerrain on their own: its relief and its caves,
// against the terrain made of them.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/terrain.hpp>

#include <cstddef>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;

namespace {

constexpr double kEarth = 6'371'000.0;

/// With caves nearly everywhere.
DeepTerrainParams hollow_params() {
    DeepTerrainParams params;
    params.caves.region_threshold = -1.0;
    params.caves.entrance_threshold = -1.0;
    params.caves.radius = 0.15;
    return params;
}

const DeepTerrain& ground() {
    static const DeepTerrain t(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), hollow_params());
    return t;
}

std::vector<Vec3> directions(std::size_t count) { return sphorex_test::random_directions(count, 11); }

}  // namespace

TEST_CASE(deep_relief_is_the_ground_without_waters) {
    const DeepRelief relief(ground().params(), ground().ball().shell_thickness());
    CHECK(relief.sea_radius() == ground().sea_radius());
    CHECK(relief.tectonic_depth() == ground().tectonic_depth());
    for (const Vec3& dir : directions(60)) {
        for (const int level : {0, 4, 12}) {
            // The terrain gives it from the ground's radius, as rounded.
            const double radius = relief.sea_radius() + relief.elevation(dir, level);
            CHECK(radius - relief.sea_radius() == ground().elevation(dir, level));
        }
    }
}

TEST_CASE(deep_relief_is_the_same_keeping_what_places_share) {
    const DeepRelief& relief = ground().relief();
    DeepRelief::VertexValues values;
    DeepRelief::DetailCells cells;
    const int octaves = relief.detail_octaves(2);
    for (const Vec3& start : directions(5)) {
        for (int k = 0; k < 20; ++k) {
            const Vec3 dir = (start + Vec3{1e-6 * k, -2e-6 * k, 0.0}).normalized();
            CHECK(relief.elevation(dir, relief.plates_at(dir, values), 2, octaves, &cells) == relief.elevation(dir, 2));
        }
    }
}

TEST_CASE(deep_relief_stays_within_its_range) {
    const DeepRelief& relief = ground().relief();
    const DeepBall& ball = ground().ball();
    for (const Vec3& dir : directions(30)) {
        for (const int level : {0, 5, 14}) {
            const auto id = ball.locate(dir * relief.sea_radius());
            CHECK(id.has_value());
            if (!id) continue;
            const ChunkBounds bounds = ball.bounds(ball.cell_of(*id, level).key);
            const auto [low, high] = relief.range(bounds);
            CHECK(low <= high);
            for (const Vec3& at : {dir, bounds.quad.at[0], bounds.quad.at[1], bounds.quad.at[2], bounds.quad.at[3], bounds.quad.middle()}) {
                const double elevation = relief.elevation(at, level);
                CHECK(elevation >= low && elevation <= high);
            }
        }
    }
}

TEST_CASE(deep_caves_on_their_own_are_the_terrains) {
    const DeepTerrainParams params = hollow_params();
    const DeepCaves caves(params.caves, params.tectonics.seed, kEarth, ground().ball().shell_thickness());
    CHECK(caves.level() == ground().cave_level() && caves.level() >= 0);
    std::size_t hollow = 0, solid = 0;
    DeepCaves::Lattice lattice;
    for (const Vec3& dir : directions(300)) {
        const double elevation = ground().elevation(dir, 0);
        if (elevation <= 1.0) continue;
        DeepCaves::Column alone, sharing;
        sharing.lattice = &lattice;
        for (double depth = 1.5; depth < params.caves.depth_m; depth += 4.0) {
            const double radius = (dir * (kEarth + elevation - depth)).length();
            const bool in = caves.inside(alone, dir, true, radius, depth);
            CHECK(in == caves.inside(sharing, dir, true, radius, depth));
            CHECK(in == ground().in_cave(dir * radius, depth, 0));
            ++(in ? hollow : solid);
        }
        // Under water, none.
        DeepCaves::Column wet;
        CHECK(!caves.may_hold(wet, dir, false));
    }
    CHECK(hollow > 20 && solid > 20);
}

TEST_CASE(the_parts_of_a_deep_terrain_refuse_bad_parameters) {
    DeepTerrainParams params;
    params.detail_gain = 1.0;
    CHECK_THROWS(DeepRelief(params, 1.0));
    DeepCaveParams caves;
    caves.wavelength_m = 0.0;
    CHECK_THROWS(DeepCaves(caves, 1, kEarth, 1.0));
    caves.depth_m = 0.0;
    CHECK(DeepCaves(caves, 1, kEarth, 1.0).level() == -1);  // no caves, whatever they would be
}
