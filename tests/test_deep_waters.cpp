// Tests of the rivers and lakes of a deep ball: their shapes, the ground
// and the water they make, to the bit every way a cell is asked for, within
// the chunks' bounds; and those laid from a planet's rivers model.
#include "cache_fixtures.hpp"
#include "planet_fixtures.hpp"
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <memory>
#include <new>
#include <optional>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr double kEarth = 6.371e6;  // m

DeepBall earth_ball() { return DeepBall({.radius = kEarth + 20'000.0, .depth = 45}); }

const DeepTerrain& plain() {
    static const DeepTerrain terrain(earth_ball(), DeepTerrainParams{});
    return terrain;
}

/// A place on land well over the sea.
Vec3 upland() {
    for (const Vec3& dir : random_directions(4000, 71)) {
        if (plain().elevation(dir, 0) > 300.0) return dir;
    }
    return {};
}

/// A river of 64 km from the upland, falling from its ground less 20 m by
/// 100 m, 120 m wide and 6 m deep; and a lake of four triangles of depth 9
/// 30 km away, with its level 50 m over the ground at its middle.
std::shared_ptr<const DeepWaters> some_waters() {
    static const std::shared_ptr<const DeepWaters> waters = [] {
        const Vec3 from = upland();
        const Vec3 side = from.cross(Vec3{0.0, 0.0, 1.0}).normalized();
        const Vec3 to = (from + side * 0.01).normalized();
        RiverStretch river{from, to, 120.0, 6.0, {}};
        const double top = plain().elevation(from, 0) - 20.0;
        for (int k = 0; k <= 128; ++k) river.levels_m.push_back(top - 100.0 * k / 128.0);
        const Vec3 at = (from - side * 0.005).normalized();
        const CellId cell = locate_surface(at, 9);
        LakeArea lake{9, {}, plain().elevation(at, 0) + 50.0};
        lake.cells.push_back(surface_index(cell));
        for (const CellId n : edge_neighbors(cell)) lake.cells.push_back(surface_index(n));
        std::sort(lake.cells.begin(), lake.cells.end());
        return std::make_shared<const DeepWaters>(std::vector{river}, std::vector{lake}, kEarth, DeepWaterParams{}, 5,
                                                  "test");
    }();
    return waters;
}

const DeepTerrain& wet() {
    static const DeepTerrain terrain(earth_ball(), DeepTerrainParams{}, nullptr, some_waters());
    return terrain;
}

/// The middle of the river, where the warp takes it, at a share of its way.
Vec3 on_the_river(double t) {
    const RiverStretch& r = some_waters()->rivers()[0];
    return some_waters()->unwarp(slerp(r.from, r.to, t));
}

/// Places around a point, up to `spread` radians away.
std::vector<Vec3> around(const Vec3& centre, double spread, std::size_t count, std::uint64_t seed) {
    std::vector<Vec3> out;
    for (const Vec3& d : random_directions(count, seed)) {
        out.push_back((centre + (d - centre * d.dot(centre)) * spread).normalized());
    }
    return out;
}

const procgen::PlanetModels& planet_models() {
    static const procgen::PlanetModels models = [] {
        procgen::PlanetConfig config;
        config.columns.depth = 6;
        config.climate.grid_depth = 4;
        config.star_system = fixed_star_system();
        return procgen::build_planet_models(config);
    }();
    return models;
}

const DeepTerrain& planet_terrain() {
    static const DeepTerrain terrain(earth_ball(),
                                     deep_terrain_params(planet_models().config.tectonics, *planet_models().climate_planet));
    return terrain;
}

/// A folder of its own, removed at the end.
struct TemporaryDirectory {
    std::filesystem::path path;

    TemporaryDirectory() {
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               ("sphorex_waters_" + std::to_string(random()) + std::to_string(random()));
    }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

bool same(const DeepWaters& a, const DeepWaters& b) {
    if (a.name() != b.name() || a.rivers().size() != b.rivers().size() || a.lakes().size() != b.lakes().size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.rivers().size(); ++i) {
        const RiverStretch& x = a.rivers()[i];
        const RiverStretch& y = b.rivers()[i];
        if (!(x.from == y.from) || !(x.to == y.to) || x.width_m != y.width_m || x.depth_m != y.depth_m ||
            x.levels_m != y.levels_m || x.head != y.head) {
            return false;
        }
    }
    for (std::size_t i = 0; i < a.lakes().size(); ++i) {
        const LakeArea& x = a.lakes()[i];
        const LakeArea& y = b.lakes()[i];
        if (x.depth != y.depth || x.cells != y.cells || x.level_m != y.level_m) return false;
    }
    return true;
}

}  // namespace

TEST_CASE(deep_waters_need_sound_shapes) {
    const Vec3 a{1.0, 0.0, 0.0};
    const Vec3 b = Vec3{1.0, 0.01, 0.0}.normalized();
    const auto make = [&](RiverStretch r) { return DeepWaters({std::move(r)}, {}, kEarth); };
    CHECK_THROWS(make({a, b, 0.0, 1.0, {1.0, 0.0}}));
    CHECK_THROWS(make({a, b, 10.0, 1.0, {1.0}}));
    CHECK_THROWS(make({a, a, 10.0, 1.0, {1.0, 0.0}}));
    CHECK_THROWS(make({a * 2.0, b, 10.0, 1.0, {1.0, 0.0}}));
    CHECK_THROWS(DeepWaters({}, {LakeArea{5, {3, 2}, 1.0}}, kEarth));
    CHECK_THROWS(DeepWaters({}, {}, 0.0));
    CHECK_THROWS(DeepWaters({}, {}, kEarth, DeepWaterParams{.meander_wavelength_m = 1'000.0}));
    CHECK(make({a, b, 10.0, 1.0, {1.0, 0.0}}).name().starts_with("waters (1 stretches, 0 lakes, "));
}

TEST_CASE(deep_waters_name_the_same_waters_alike) {
    // Whatever the bytes between the parameters' fields hold: the names are
    // kept in DeepEdits' ball.info.
    alignas(DeepWaterParams) std::array<unsigned char, sizeof(DeepWaterParams)> bytes;
    bytes.fill(0xA5);
    const DeepWaterParams* dirty = new (bytes.data()) DeepWaterParams;
    const Vec3 a{1.0, 0.0, 0.0};
    const Vec3 b = Vec3{1.0, 0.01, 0.0}.normalized();
    const auto name = [&](const DeepWaterParams& params) {
        return DeepWaters({{a, b, 10.0, 1.0, {1.0, 0.0}}}, {LakeArea{5, {2, 3}, 1.0}}, kEarth, params, 7).name();
    };
    CHECK(name(*dirty) == name(DeepWaterParams{}));
    // As they were named before the fields were hashed one by one (with the
    // meanders of then, and no floodplains).
    CHECK(name(DeepWaterParams{.meander_wavelength_m = 24'000.0, .meander_m = 2'000.0, .floodplain_widths = 0.0}) ==
          "waters (1 stretches, 1 lakes, d199af183bded063)");
    CHECK(name(DeepWaterParams{.levee_m = 31.0}) != name(DeepWaterParams{}));
    CHECK(name(DeepWaterParams{.floodplain_slope = 0.001}) != name(DeepWaterParams{}));
}

TEST_CASE(deep_waters_meander_within_their_bound) {
    const DeepWaters& waters = *some_waters();
    double most = 0.0;
    for (const Vec3& dir : random_directions(3000, 72)) {
        const double moved = angle_between(dir, waters.warp(dir)) * kEarth;
        CHECK(moved <= waters.warp_bound_m());
        most = std::max(most, moved);
        CHECK(angle_between(waters.warp(waters.unwarp(dir)), dir) * kEarth < 0.01);
    }
    CHECK(most > 0.2 * waters.warp_bound_m());  // and meander
}

TEST_CASE(deep_waters_cut_a_bed_and_fill_it) {
    const DeepTerrain& terrain = wet();
    const RiverStretch& r = some_waters()->rivers()[0];
    for (const double t : {0.2, 0.5, 0.8}) {
        const Vec3 middle = on_the_river(t);
        const double level = r.levels_m.front() + (r.levels_m.back() - r.levels_m.front()) * t;
        CHECK_NEAR(terrain.water_level(middle, 0), level, 0.5);
        CHECK(terrain.elevation(middle, 0) <= level - 0.9 * r.depth_m);
        // Coarse levels keep a line of water, at least two cells deep, up to
        // cells of 64 m; past them, the river as it is.
        CHECK(terrain.elevation(middle, 5) <= level - 1.9 * std::ldexp(terrain.ball().shell_thickness(), 5));
        CHECK(terrain.elevation(middle, 9) >= std::min(plain().elevation(middle, 9), level - 2.0 * 64.0) - 0.01);
    }
    // Far away, nothing changes.
    for (const Vec3& dir : random_directions(200, 73)) {
        if (angle_between(dir, r.from) < 0.05) continue;
        CHECK(terrain.elevation(dir, 0) == plain().elevation(dir, 0));
        CHECK(terrain.water_level(dir, 0) == 0.0);
    }
}

TEST_CASE(deep_waters_lay_floodplains_where_rivers_fall_gently) {
    // A river 120 m wide and 6 m deep, 64 km long, falling 10 m (a plain)
    // or 2 km (a mountain): 300 m past its banks, ground 200 m over its
    // level is a floodplain a few metres over it, or a gorge's wall.
    const Vec3 from{1.0, 0.0, 0.0};
    const Vec3 to = Vec3{1.0, 0.01, 0.0}.normalized();
    const Vec3 normal = from.cross(to).normalized();
    const Vec3 middle = (from + to).normalized();
    const auto over_level = [&](double fall, double past_bank_m, const DeepWaterParams& params) {
        RiverStretch river{from, to, 120.0, 6.0, {}};
        for (int k = 0; k <= 64; ++k) river.levels_m.push_back(3000.0 - fall * k / 64.0);
        const DeepWaters waters({river}, {}, kEarth, params);
        const double level = 3000.0 - 0.5 * fall;
        const Vec3 dir = (middle + normal * ((60.0 + past_bank_m) / kEarth)).normalized();
        std::vector<std::uint32_t> near;
        waters.near(dir, 0.0, 1.0, near);
        return waters.shape(dir, level + 200.0, 1.0, near).ground_m - level;
    };
    const DeepWaterParams straight{.meander_m = 0.0};
    const double plain = over_level(10.0, 300.0, straight);
    const double gorge = over_level(2000.0, 300.0, straight);
    std::printf("    300 m past the banks: %.1f m over the river on a plain, %.1f m in the mountains\n", plain, gorge);
    CHECK(plain > 0.0 && plain < 0.5 * 6.0 + 1e-9);
    CHECK(gorge > 50.0 && gorge < 200.0);
    // On the plain it reaches some ten widths out, then the walls rise.
    CHECK(over_level(10.0, 1'000.0, straight) == plain);
    CHECK(over_level(10.0, 1'500.0, straight) > plain + 10.0);
    // Without floodplains, the walls rise from the banks wherever it runs.
    DeepWaterParams none = straight;
    none.floodplain_widths = 0.0;
    CHECK(over_level(10.0, 300.0, none) == over_level(2000.0, 300.0, none));
}

TEST_CASE(deep_waters_draw_a_rivers_bed_as_deep_as_it_is) {
    const DeepTerrain& terrain = wet();
    const DeepBall& ball = terrain.ball();
    const RiverStretch& r = some_waters()->rivers()[0];
    // Where it runs in a bed it cuts, not over lower ground.
    std::vector<Vec3> places;
    for (int k = 5; k < 95 && places.size() < 4; ++k) {
        const Vec3 middle = on_the_river(0.01 * k);
        const double level = r.levels_m.front() + (r.levels_m.back() - r.levels_m.front()) * 0.01 * k;
        if (plain().elevation(middle, 5) > level && plain().elevation(middle, 0) > level) places.push_back(middle);
    }
    CHECK(places.size() == 4);
    for (const int level : {0, 1, 3, 5}) {
        std::size_t beds = 0;
        const double thick = std::ldexp(ball.shell_thickness(), level);
        double deepest = 0.0;  // of the bed under the water's top, as drawn
        double cells_deep = 0.0;
        for (const Vec3& middle : places) {
            const double water = terrain.sea_radius() + terrain.water_level(middle, level);
            cells_deep = std::max(cells_deep, water - terrain.sea_radius() - terrain.elevation(middle, level));
            const ChunkKey key = ball.chunk_of(*ball.locate(middle * (water - std::max(6.0, 1.5 * thick))), level);
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo;
            const ChunkCells cells = terrain.generate(g, halo);
            beds += halo.beds.size();
            const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, deep_material_kinds());
            // The ground about its middle, but the skirts.
            for (const ChunkVertex& v : mesh.vertices) {
                if (v.contents() == static_cast<std::uint8_t>(DeepMaterial::Water)) continue;
                if (v.normal().length_squared() < 0.64) continue;
                const Vec3 at = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
                if (angle_between(at.normalized(), middle) * kEarth > 20.0 + thick) continue;
                deepest = std::max(deepest, water - at.length());
            }
        }
        CHECK((beds == 0) == (level == 0));
        if (level > 0) CHECK(cells_deep > 1.9 * thick);
        // Its 6 m, under a top up to a cell lower than its level.
        CHECK(deepest > 0.7 * r.depth_m);
        CHECK(deepest < r.depth_m + 1.6 * thick + 1.0);
        if (level == 5) CHECK(deepest < cells_deep - 0.4 * thick);
    }
    // The same at every level: what the bed is drawn by.
    std::vector<std::uint32_t> near;
    const Vec3 middle = on_the_river(0.5);
    some_waters()->near(middle, 1e-6, 32.0, near);
    const double ground = plain().elevation(middle, 0);
    const double fine = some_waters()->shape(middle, ground, 1.0, near).river_m;
    const double coarse = some_waters()->shape(middle, ground, 32.0, near).river_m;
    CHECK(fine > 0.0);
    CHECK_NEAR(coarse, fine, 0.5);
    CHECK(some_waters()->shape(upland() * -1.0, 10.0, 1.0, near).river_m < 0.0);
}

TEST_CASE(deep_waters_put_a_rivers_top_at_one_height_in_all_levels) {
    const DeepTerrain& terrain = wet();
    const DeepBall& ball = terrain.ball();
    for (const int level : {1, 2, 3, 5}) {
        const double thick = std::ldexp(ball.shell_thickness(), level);
        std::size_t tops = 0;
        std::size_t apart = 0;  // those not where the finest cells have it
        std::size_t moved = 0;  // those that the cells of the level have elsewhere
        for (int k = 5; k < 95; k += 10) {
            const Vec3 middle = on_the_river(0.01 * k);
            const double water = terrain.sea_radius() + terrain.water_level(middle, level);
            const ChunkKey key = ball.chunk_of(*ball.locate(middle * (water - 0.75 * thick)), level);
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo;
            const ChunkCells cells = terrain.generate(g, halo);
            const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, deep_material_kinds());
            // Of the columns all in the river: at its edge, the water in the
            // cells of a sloping bank may lie a cell lower.
            for (std::uint32_t t = 0; t < mesh.translucent_caps.over; t += 3) {
                std::array<Vec3, 3> at;
                std::array<double, 3> level_m{};
                bool within = true;
                for (std::uint32_t c = 0; c < 3; ++c) {
                    const ChunkVertex& v = mesh.vertices[mesh.translucent[t + c]];
                    at[c] = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
                    level_m[c] = terrain.sea_radius() + terrain.water_level(at[c].normalized(), level);
                    within = within && level_m[c] > terrain.sea_radius();
                }
                if (!within) continue;
                for (std::uint32_t c = 0; c < 3; ++c) {
                    // The vertex is a float's rounding off its corner: by a
                    // step, the top is that of one side or of the other.
                    const double low = ball.boundary(*ball.shell_of(level_m[c] - 1e-3));
                    const double high = ball.boundary(*ball.shell_of(level_m[c] + 1e-3));
                    ++tops;
                    if (std::abs(at[c].length() - low) > 0.01 && std::abs(at[c].length() - high) > 0.01) ++apart;
                    const double cells_top = g.radii[0] + std::floor((level_m[c] - g.radii[0]) / thick) * thick;
                    if (std::abs(cells_top - high) > 0.5) ++moved;
                }
            }
        }
        std::printf("    cells of %.1f m: %zu tops of the river, %zu moved, %zu apart\n", thick, tops, moved, apart);
        CHECK(tops > 100 && moved > 0);
        CHECK(apart == 0);
    }
}

TEST_CASE(deep_waters_wind_across_their_stretches_without_a_break) {
    // A river of five stretches that turn, falling 0.2 m/km, on a flat ground.
    std::vector<Vec3> points{Vec3{1.0, 0.0, 0.0}};
    for (const double turn : {0.0, 0.25, 0.1, -0.2, 0.05}) {
        const double step = 1500.0 / kEarth;
        points.push_back((points.back() + Vec3{0.0, std::cos(turn), std::sin(turn)} * step).normalized());
    }
    std::vector<RiverStretch> rivers;
    double level = 100.0;
    for (std::size_t k = 0; k + 1 < points.size(); ++k) {
        rivers.push_back({points[k], points[k + 1], 100.0, 5.0, {level, level - 0.3}});
        level -= 0.3;
    }
    const DeepWaterParams still{.meander_m = 0.0};  // no warp: the arcs as they are
    DeepWaterParams straight = still;
    straight.meander_widths = 0.0;
    const DeepWaters winding(rivers, {}, kEarth, still);
    const DeepWaters even(rivers, {}, kEarth, straight);
    CHECK(winding.name() != even.name());
    const std::vector<std::uint32_t> all{0, 1, 2, 3, 4};
    const auto at = [&](const DeepWaters& w, const Vec3& p) { return w.shape(p, 110.0, 0.9, all); };
    double most_aside = 0.0;
    double least_width = 1e9, most_width = 0.0;
    for (std::size_t k = 0; k + 1 < points.size(); ++k) {
        const Vec3 side = points[k].cross(points[k + 1]).normalized();
        for (int j = 0; j < 60; ++j) {
            const Vec3 on = slerp(points[k], points[k + 1], j / 60.0);
            // Across it: the water in one piece, its middle, and its width.
            double first = 1e9, last = -1e9;
            std::size_t wet = 0;
            for (int x = -400; x <= 400; x += 2) {
                const DeepWaters::Shape s = at(winding, (on + side * (x / kEarth)).normalized());
                if (!(s.ground_m < s.water_m)) continue;
                CHECK(s.water_m <= 100.0 && s.water_m >= level);
                first = std::min(first, static_cast<double>(x));
                last = std::max(last, static_cast<double>(x));
                ++wet;
            }
            CHECK(wet > 25);
            if (j > 5 && j < 55) CHECK(2.0 * static_cast<double>(wet - 1) >= last - first - 1.0);
            most_aside = std::max(most_aside, std::abs(0.5 * (first + last)));
            least_width = std::min(least_width, last - first);
            most_width = std::max(most_width, last - first);
        }
        // And along it: no step in the ground from one place to the next, 1 m
        // on, but the slope of its banks, over the ends of the stretches too.
        for (const double x : {-120.0, -60.0, 0.0, 60.0, 120.0}) {
            double before = 0.0;
            for (int j = -20; j <= 20; ++j) {
                const Vec3 p = (points[k + 1] + (points[k + 1] - points[k]).normalized() * (j / kEarth) +
                                side * (x / kEarth)).normalized();
                const double ground = at(winding, p).ground_m;
                if (j > -20 && k + 2 < points.size()) CHECK(std::abs(ground - before) < 1.0);
                before = ground;
            }
        }
    }
    CHECK(most_aside > 40.0 && most_aside < 1.8 * 100.0 * 1.2);
    CHECK(least_width > 60.0 && most_width > 1.2 * least_width);
    // Its own ends are on the arcs, and straight it never leaves them.
    CHECK(at(winding, points.front()).ground_m < 95.5 && at(even, points[2]).ground_m < 95.5);
}

TEST_CASE(deep_waters_run_down_their_course) {
    // Straight, where the warp takes it: from each place of its middle to the next.
    const std::vector<std::uint32_t> river{0};
    for (int k = 5; k < 95; k += 3) {
        const Vec3 here = on_the_river(0.01 * k);
        const Vec3 ahead = (on_the_river(0.01 * k + 1e-4) - here).normalized();
        const Vec3 flow = some_waters()->flow(here, 1.0, river);
        CHECK(flow.length() > 0.5 && flow.length() < 2.6);
        CHECK(std::abs(flow.dot(here)) < 1e-6);
        CHECK(flow.dot(ahead) > 0.99 * flow.length());
    }
    CHECK(some_waters()->flow(upland() * -1.0, 1.0, river) == Vec3{});

    // Winding, what the water carries from its middle stays in it, over the
    // ends of the stretches too, down to the last.
    std::vector<Vec3> points{Vec3{1.0, 0.0, 0.0}};
    for (const double turn : {0.0, 0.25, 0.1, -0.2, 0.05}) {
        points.push_back((points.back() + Vec3{0.0, std::cos(turn), std::sin(turn)} * (1500.0 / kEarth)).normalized());
    }
    std::vector<RiverStretch> rivers;
    for (std::size_t k = 0; k + 1 < points.size(); ++k) {
        const double level = 100.0 - 0.3 * static_cast<double>(k);
        rivers.push_back({points[k], points[k + 1], 100.0, 5.0, {level, level - 0.3}});
    }
    const std::vector<std::uint32_t> all{0, 1, 2, 3, 4};
    for (const double meander : {0.0, 500.0}) {
        const DeepWaters winding(rivers, {}, kEarth, DeepWaterParams{.meander_m = meander});
        Vec3 at = winding.unwarp(slerp(points[0], points[1], 0.02));
        const double middle = winding.flow(at, 1.0, all).length();
        double shallowest = 5.0;
        int steps = 0;
        for (; steps < 20'000; ++steps) {
            const Vec3 flow = winding.flow(at, 1.0, all);
            if (flow == Vec3{} || angle_between(winding.warp(at), points.back()) * kEarth < 100.0) break;
            shallowest = std::min(shallowest, winding.shape(at, 110.0, 1.0, all).river_m);
            at = (at + flow.normalized() * (2.0 / kEarth)).normalized();
        }
        std::printf("    carried %d m, never in less than %.1f m of water\n", 2 * steps, shallowest);
        CHECK(angle_between(winding.warp(at), points.back()) * kEarth < 150.0);
        CHECK(shallowest > 2.0);
        // Slower by the banks.
        const Vec3 on = winding.unwarp(slerp(points[0], points[1], 0.02));
        const Vec3 side = on.cross(winding.flow(on, 1.0, all)).normalized();
        const Vec3 by_bank = winding.flow((on + side * (35.0 / kEarth)).normalized(), 1.0, all);
        CHECK(by_bank.length() > 0.0 && by_bank.length() < 0.9 * middle);
    }
}

TEST_CASE(deep_waters_lean_the_tops_of_rivers_downstream) {
    const DeepTerrain& terrain = wet();
    const DeepBall& ball = terrain.ball();
    const std::vector<std::uint32_t> river{0};
    for (const int level : {0, 1, 3, 6}) {
        const double thick = std::ldexp(ball.shell_thickness(), level);
        std::size_t leant = 0;
        for (int k = 5; k < 95; k += 30) {
            const Vec3 middle = on_the_river(0.01 * k);
            const double water = terrain.sea_radius() + terrain.water_level(middle, level);
            const ChunkGeometry g =
                ball.geometry(ball.chunk_of(*ball.locate(middle * (water - 0.75 * thick)), level));
            ChunkHalo halo;
            const ChunkCells cells = terrain.generate(g, halo);
            const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, deep_material_kinds());
            for (const ChunkVertex& v : mesh.vertices) {
                const Vec3 up = (g.origin + Vec3{v.position[0], v.position[1], v.position[2]}).normalized();
                const double height = v.normal().dot(up);
                if (v.contents() != static_cast<std::uint8_t>(DeepMaterial::Water) || height < 0.6) continue;
                const Vec3 lean = v.normal() / height - up;
                if (thick > 32.0) {
                    CHECK(lean.length() < 0.02);  // too far to see it run
                    continue;
                }
                const Vec3 flow = some_waters()->flow(up, thick, river);
                // Read back within what the bytes of a normal keep.
                CHECK((lean / kFlowLean - flow).length() < 0.1);
                if (lean.length() > 0.1) ++leant;
            }
        }
        if (thick <= 32.0) CHECK(leant > 50);
    }
}

TEST_CASE(deep_waters_fill_a_lake_and_raise_its_shore) {
    const DeepTerrain& terrain = wet();
    const LakeArea& lake = some_waters()->lakes()[0];
    std::size_t water = 0;
    std::size_t shore = 0;
    // Around a corner of the lake, the farthest from its middle.
    Vec3 middle{};
    for (const std::uint64_t c : lake.cells) {
        middle = middle + surface_triangle(surface_cell_id(static_cast<std::size_t>(c), lake.depth)).vertex_centroid();
    }
    middle = middle.normalized();
    Vec3 corner = middle;
    for (const std::uint64_t c : lake.cells) {
        const SphericalTri t = surface_triangle(surface_cell_id(static_cast<std::size_t>(c), lake.depth));
        for (const Vec3& v : {t.a, t.b, t.c}) {
            if (angle_between(v, middle) > angle_between(corner, middle)) corner = v;
        }
    }
    for (const Vec3& dir : around(corner, 0.004, 4000, 74)) {
        const double ground = terrain.elevation(dir, 0);
        const bool inside = std::binary_search(lake.cells.begin(), lake.cells.end(),
                                               surface_index(locate_surface(some_waters()->warp(dir), lake.depth)));
        if (inside && ground < lake.level_m) {
            CHECK(terrain.water_level(dir, 0) == lake.level_m);
            ++water;
        }
        if (!inside) {
            // Out of it, never under its water: the shore holds it.
            CHECK(terrain.water_level(dir, 0) < lake.level_m);
            if (plain().elevation(dir, 0) < lake.level_m && ground > plain().elevation(dir, 0)) ++shore;
        }
    }
    CHECK(water > 100 && shore > 10);
}

TEST_CASE(deep_waters_hold_rivers_over_lower_ones_and_in_lakes) {
    // A river across a much lower one, whose floodplain would take its banks.
    const Vec3 at = Vec3{0.3, 0.5, 0.8}.normalized();
    const Vec3 east = Vec3{0.0, 0.0, 1.0}.cross(at).normalized();
    const Vec3 north = at.cross(east);
    const auto place = [&](double x, double y) { return (at + (east * x + north * y) * (1.0 / kEarth)).normalized(); };
    const double ground = 500.0;
    const auto river = [&](const Vec3& from, const Vec3& to, double level) {
        return RiverStretch{from, to, 60.0, 3.0, std::vector<double>(9, level)};
    };
    DeepWaterParams still;  // no warp nor meanders: the arcs as they are
    still.meander_m = 0.0;
    still.meander_widths = 0.0;
    const DeepWaters crossed({river(place(-2000.0, 0.0), place(2000.0, 0.0), ground),
                              river(place(0.0, -2000.0), place(0.0, 2000.0), ground - 60.0)},
                             {}, kEarth, still);
    const std::vector<std::uint32_t> both{0, 1};
    for (const double x : {-200.0, -120.0, 120.0, 200.0}) {
        CHECK(crossed.shape(place(x, 0.0), ground, 1.0, both).water_m == ground);
        const double bank = crossed.shape(place(x, 34.0), ground, 1.0, both).ground_m;
        CHECK(bank > ground - 6.0 && bank <= ground + 2.0);
    }
    // One that runs on into a deep lake at its level: no levees stand in it.
    const CellId cell = locate_surface(at, 9);
    LakeArea lake{9, {surface_index(cell)}, ground};
    for (const CellId n : edge_neighbors(cell)) lake.cells.push_back(surface_index(n));
    std::sort(lake.cells.begin(), lake.cells.end());
    const DeepWaters into({river(place(-2000.0, 0.0), place(0.0, 0.0), ground)}, {lake}, kEarth, still);
    for (const double y : {34.0, 40.0, 60.0}) {
        const DeepWaters::Shape shape = into.shape(place(-300.0, y), ground - 400.0, 1.0, both);
        CHECK(shape.water_m == ground);
        CHECK(shape.ground_m == ground - 400.0);
    }
}

TEST_CASE(deep_waters_keep_a_lakes_level_in_coarse_cells) {
    const DeepTerrain& terrain = wet();
    const DeepBall& ball = terrain.ball();
    const LakeArea& lake = some_waters()->lakes()[0];
    const double level_m = terrain.sea_radius() + lake.level_m;
    // Where the finest cells have the lake's top, wholly under its level.
    const double top = ball.boundary(*ball.shell_of(level_m));
    CHECK(top <= level_m && top > level_m - 1.01 * ball.shell_thickness());
    Vec3 middle{};
    for (const std::uint64_t c : lake.cells) {
        middle = middle + surface_triangle(surface_cell_id(static_cast<std::size_t>(c), lake.depth)).vertex_centroid();
    }
    middle = middle.normalized();
    // Places in it: under some, no deeper than a coarse cell is thick, too.
    std::vector<Vec3> places;
    for (const Vec3& dir : around(middle, 3e-3, 4000, 81)) {
        const double floor_m = terrain.elevation(dir, 0);
        if (terrain.water_level(dir, 0) == lake.level_m && floor_m < lake.level_m &&
            floor_m > lake.level_m - (places.size() < 3 ? 20.0 : 200.0)) {
            places.push_back(dir);
        }
        if (places.size() == 6) break;
    }
    CHECK(places.size() == 6);
    std::size_t shallow = 0;  // columns whose water is thinner than a cell
    std::size_t known = 0;
    for (const int level : {0, 1, 2, 4, 6, 8}) {
        const double thick = std::ldexp(ball.shell_thickness(), level);
        std::size_t tops = 0;
        for (const Vec3& dir : places) {
            for (const double offset : {-8.0, -0.6, 0.4, 8.0}) {
                const ChunkKey key = ball.chunk_of(*ball.locate(dir * (level_m + offset * thick)), level);
                const ChunkGeometry g = ball.geometry(key);
                ChunkHalo halo;
                const ChunkCells cells = terrain.generate(g, halo);
                CHECK(terrain.generate(g).cells == cells.cells);
                if (const auto uniform = terrain.uniform_material(ball.bounds(key))) {
                    ++known;
                    CHECK(cells.is_uniform() && cells.uniform == static_cast<std::uint8_t>(*uniform));
                }
                for (std::uint32_t j = 0; j < key.columns(); j += 7) {
                    const SphericalTri& t = g.columns[j];
                    double floor = 0.0;
                    bool within = true;
                    for (const Vec3& v : {t.a, t.b, t.c}) {
                        floor = std::max(floor, terrain.sea_radius() + terrain.elevation(v, level));
                        within = within && terrain.water_level(v, level) == lake.level_m;
                    }
                    if (!within || floor >= level_m) continue;
                    for (std::uint32_t l = 0; l < g.layers(); l += 1) {
                        const ChunkCell cell{key, l * key.columns() + j};
                        const double at = 0.5 * (g.radii[l] + g.radii[l + 1]);
                        const auto holds = static_cast<DeepMaterial>(cells.at(cell.local));
                        CHECK(terrain.material(cell) == holds);
                        if (level == 0) continue;
                        // The highest whose middle is under the level, over any floor.
                        if (at >= level_m) {
                            CHECK(holds == DeepMaterial::Air);
                        } else if (at + thick >= level_m && thick >= DeepTerrain::kSeaCellM) {
                            CHECK(holds == DeepMaterial::Water);
                            if (level_m - floor < 0.5 * thick) ++shallow;
                        }
                    }
                }
                // The meshes of all levels put the top at one height.
                const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, deep_material_kinds());
                if (level == 0) CHECK(halo.still.empty());
                for (std::uint32_t i = 0; i < mesh.translucent_caps.over; ++i) {
                    const ChunkVertex& v = mesh.vertices[mesh.translucent[i]];
                    const Vec3 at = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
                    if (terrain.water_level(at.normalized(), level) != lake.level_m) continue;
                    CHECK(std::abs(at.length() - top) < 0.01);
                    ++tops;
                }
            }
        }
        CHECK(tops > 0);
    }
    CHECK(shallow > 0 && known > 0);
}

TEST_CASE(deep_waters_the_same_every_way) {
    const DeepTerrain& terrain = wet();
    const DeepBall& ball = terrain.ball();
    std::size_t wet_chunks = 0;
    for (const double t : {0.1, 0.45, 0.9}) {
        for (const Vec3& dir : around(on_the_river(t), 2e-5, 3, 75 + static_cast<std::uint64_t>(t * 10))) {
            for (const int level : {0, 2, 5}) {
                const double ground = terrain.sea_radius() + terrain.elevation(dir, level);
                const ChunkKey key = ball.chunk_of(*ball.locate(dir * ground), level);
                const ChunkGeometry g = ball.geometry(key);
                ChunkHalo halo;
                const ChunkCells cells = terrain.generate(g, halo);
                const ChunkCells plain_cells = terrain.generate(g);
                CHECK(cells.uniform == plain_cells.uniform && cells.cells == plain_cells.cells);
                if (std::ranges::count(cells.cells, static_cast<std::uint8_t>(DeepMaterial::Water)) > 0) ++wet_chunks;
                std::vector<ChunkCell> some;
                for (std::uint32_t local = 0; local < ball.cell_count(key); local += 211) some.push_back({key, local});
                const std::vector<DeepMaterial> one_by_one = terrain.materials(some);
                for (std::size_t i = 0; i < some.size(); ++i) {
                    CHECK(static_cast<std::uint8_t>(one_by_one[i]) == cells.at(some[i].local));
                }
                for (std::size_t i = 0; i < halo.across.size(); i += 5) {
                    for (std::uint32_t l = 0; l < g.layers(); l += 3) {
                        const ChunkCell c{halo.across[i].key, halo.across[i].local + l * halo.across[i].key.columns()};
                        CHECK(halo.sides[i * g.layers() + l] == static_cast<std::uint8_t>(terrain.material(c)));
                    }
                }
            }
        }
    }
    CHECK(wet_chunks > 3);
}

TEST_CASE(deep_waters_within_the_bounds) {
    const DeepTerrain& terrain = wet();
    const DeepBall& ball = terrain.ball();
    std::size_t known = 0;
    for (const double t : {0.3, 0.7}) {
        for (const Vec3& dir : around(on_the_river(t), 3e-4, 4, 76 + static_cast<std::uint64_t>(t * 10))) {
            for (const int level : {0, 3, 7}) {
                for (const double offset : {-300.0, -60.0, -10.0, 0.0, 10.0, 60.0}) {
                    const double ground = terrain.sea_radius() + terrain.elevation(dir, level) + offset;
                    const ChunkKey key = ball.chunk_of(*ball.locate(dir * ground), level);
                    const ChunkBounds b = ball.bounds(key);
                    const auto [low, high] = terrain.elevation_range(b);
                    const ChunkGeometry g = ball.geometry(key);
                    for (std::uint32_t j = 0; j < key.columns(); j += 53) {
                        const Vec3 c = g.columns[j].vertex_centroid().normalized();
                        const double e = terrain.elevation(c, level);
                        CHECK(e >= low && e <= high);
                        CHECK(terrain.water_level(c, level) <= std::max(high, 0.0));
                    }
                    const std::optional<DeepMaterial> uniform = terrain.uniform_material(b);
                    if (!uniform) continue;
                    ++known;
                    ChunkHalo halo;  // every cell sampled
                    const ChunkCells cells = terrain.generate(g, halo);
                    CHECK(cells.is_uniform() && cells.uniform == static_cast<std::uint8_t>(*uniform));
                }
            }
        }
    }
    CHECK(known > 5);
}

TEST_CASE(deep_waters_widen_bounds_as_all_of_them_would) {
    // Courses of up to forty stretches all over the ball, and lakes: the
    // bounds widened through the tree and the indices are, to the bit, those
    // of range() over every water near() gives.
    const auto share = [](std::uint64_t n) { return static_cast<double>(mix64(n) >> 11) * 0x1p-53; };
    std::vector<RiverStretch> rivers;
    std::vector<LakeArea> lakes;
    std::uint64_t n = 0;
    for (const Vec3& start : random_directions(150, 81)) {
        const Vec3 side = start.cross(Vec3{0.3, 0.5, 0.8}).normalized();
        const Vec3 up = side.cross(start);
        Vec3 from = start;
        double level = 4000.0 * share(++n);
        const double wide = 20.0 + 3000.0 * std::pow(share(++n), 4.0);
        const int count = 1 + static_cast<int>(40.0 * share(++n));
        for (int k = 1; k <= count; ++k) {
            const Vec3 to = (start + side * (0.002 * k) + up * (0.001 * share(++n))).normalized();
            RiverStretch r{from, to, wide, 2.0 + 0.02 * wide, {}};
            for (int l = 0; l <= 40; ++l) r.levels_m.push_back(level - 0.5 * l);
            level -= 20.0 + 30.0 * share(++n);
            rivers.push_back(std::move(r));
            from = to;
        }
    }
    for (const Vec3& at : random_directions(40, 82)) {
        const CellId cell = locate_surface(at, 9);
        LakeArea lake{9, {surface_index(cell)}, 5000.0 * share(++n)};
        for (const CellId next : edge_neighbors(cell)) lake.cells.push_back(surface_index(next));
        std::sort(lake.cells.begin(), lake.cells.end());
        lakes.push_back(std::move(lake));
    }
    std::vector<Vec3> centres = random_directions(60, 83);
    for (std::size_t i = 0; i < rivers.size(); i += 37) centres.push_back((rivers[i].from + rivers[i].to).normalized());
    for (const LakeArea& lake : lakes) {
        centres.push_back(surface_triangle(surface_cell_id(lake.cells.front(), 9)).vertex_centroid().normalized());
    }
    const DeepWaters waters(rivers, lakes, kEarth);
    constexpr double kInf = std::numeric_limits<double>::infinity();
    std::size_t widened = 0, kept = 0;
    for (const Vec3& centre : centres) {
        for (const double angle : {0.0, 1e-5, 1e-3, 0.02, 0.09, 0.3, 1.1, 3.2}) {
            for (const double cell : {0.5, 16.0, 64.0, 128.0, 20'000.0}) {
                std::vector<std::uint32_t> near;
                waters.near(centre, angle, cell, near);
                const auto [cut, raise] = waters.range(centre, angle, near, cell);
                for (const auto& [from, to] : {std::pair{kInf, -kInf}, std::pair{1000.0, 1500.0},
                                              std::pair{-500.0, 2500.0}, std::pair{-9000.0, 9000.0}}) {
                    double low = from, high = to;
                    waters.widen(centre, angle, cell, low, high);
                    CHECK(low == std::min(from, cut) && high == std::max(to, raise));
                    ++(low < from || high > to ? widened : kept);
                }
            }
        }
    }
    std::printf("    %zu bounds widened, %zu as they were\n", widened, kept);
    CHECK(widened > 1000 && kept > 1000);
    // Without waters, nothing.
    double low = 1.0, high = 2.0;
    DeepWaters({}, {}, kEarth).widen(centres[0], 1.0, 128.0, low, high);
    CHECK(low == 1.0 && high == 2.0);
}

TEST_CASE(deep_waters_of_a_planet) {
    const procgen::PlanetModels& models = planet_models();
    const DeepTerrain& flat = planet_terrain();
    // Cells of 40 km on columns of some 400: bisected seven times.
    const auto waters = procgen::deep_waters(models, flat, {.min_discharge_m3s = 200.0, .cell_km = 40.0, .shapes = {}});
    const std::vector<RiverStretch>& rivers = waters->rivers();
    CHECK(rivers.size() > 20);
    CHECK(waters->name().starts_with("rivers 4 of 200 m3/s on cells of 40 km"));
    for (const RiverStretch& r : rivers) {
        CHECK(r.width_m >= 4.0 * std::sqrt(200.0) - 1e-9);
        // Never under the sea, and never rising downstream but past it.
        for (std::size_t k = 1; k < r.levels_m.size(); ++k) {
            CHECK(r.levels_m[k] >= 0.0);
            if (r.levels_m[k - 1] > 0.0 && r.levels_m[k] > 0.0) CHECK(r.levels_m[k] <= r.levels_m[k - 1]);
        }
    }
    // A stretch goes on where it ends, if it does: no wider upstream, and
    // its water no higher downstream.
    std::size_t joined = 0;
    for (const RiverStretch& r : rivers) {
        for (const RiverStretch& next : rivers) {
            if (!(next.from == r.to)) continue;
            ++joined;
            CHECK(next.width_m >= r.width_m * (1.0 - 1e-12));
            if (r.levels_m.back() > 0.0 && next.levels_m.front() > 0.0) {
                CHECK(next.levels_m.front() <= r.levels_m.back());
            }
        }
    }
    CHECK(joined > rivers.size() / 2);
    for (const LakeArea& lake : waters->lakes()) CHECK(lake.level_m > 0.0 && lake.depth == 6 + 7);
    CHECK_THROWS(procgen::deep_waters(models, flat, {.cell_km = 0.0, .shapes = {}}));
    CHECK_THROWS(procgen::deep_waters(procgen::PlanetModels{}, flat));
}

TEST_CASE(deep_waters_run_along_the_valleys) {
    const std::shared_ptr<const DeepValleys> valleys = carve_valleys(planet_terrain(), {.spacing_km = 20.0});
    const DeepTerrain carved(earth_ball(), planet_terrain().params(), {}, {}, {}, valleys);
    // The water of the nodes goes down to the sea, the one it goes to first.
    const DeepValleys::Drainage ways = valleys->drainage();
    CHECK(ways.order.size() == valleys->node_count());
    std::vector<char> seen(valleys->node_count(), 0);
    std::size_t land = 0;
    for (const std::uint32_t k : ways.order) {
        CHECK(!seen[k]);
        seen[k] = 1;
        CHECK(valleys->node_at(valleys->node_direction(k)) == k);
        CHECK(static_cast<double>(ways.level_m[k]) >= valleys->node_m(k) - 1e-3);
        if (ways.to[k] == DeepValleys::kNoNode) {
            CHECK(valleys->node_m(k) <= 0.0);
            continue;
        }
        ++land;
        CHECK(seen[ways.to[k]] && ways.level_m[ways.to[k]] < ways.level_m[k]);
    }
    CHECK(land > 10000);

    const procgen::DeepRiverParams params{.min_discharge_m3s = 300.0, .step_m = 5000.0, .shapes = {}};
    const auto waters = procgen::deep_waters(planet_models(), carved, params);
    CHECK(same(*waters, *procgen::deep_waters(planet_models(), carved, params)));
    CHECK(waters->rivers().size() > 100 && !waters->lakes().empty());
    // Each comes to the one it flows into at its level, and none falls more
    // than a river does.
    std::map<std::array<double, 3>, const RiverStretch*> starts;
    for (const RiverStretch& r : waters->rivers()) starts[{r.from.x, r.from.y, r.from.z}] = &r;
    for (const RiverStretch& r : waters->rivers()) {
        const double step = angle_between(r.from, r.to) * kEarth / static_cast<double>(r.levels_m.size() - 1);
        const auto next = starts.find({r.to.x, r.to.y, r.to.z});
        if (next == starts.end()) continue;
        CHECK(r.levels_m.back() <= next->second->levels_m.front() + 1e-9 || next->second->levels_m.front() == 0.0);
        for (std::size_t k = 1; k < r.levels_m.size(); ++k) {
            CHECK(r.levels_m[k - 1] - r.levels_m[k] <= 0.0801 * step);
        }
    }
    // Those that end in a lake come to it at its level, not down to its bed.
    std::size_t into_lakes = 0;
    for (const RiverStretch& r : waters->rivers()) {
        if (starts.contains({r.to.x, r.to.y, r.to.z})) continue;
        const std::uint32_t end = valleys->node_at(r.to);
        for (const LakeArea& lake : waters->lakes()) {
            if (!std::binary_search(lake.cells.begin(), lake.cells.end(),
                                    surface_index(locate_surface(r.to, lake.depth)))) {
                continue;
            }
            // (Not in the triangles of its shore, where one may go by to a lower lake.)
            if (end == DeepValleys::kNoNode || valleys->node_m(end) >= lake.level_m ||
                static_cast<double>(ways.level_m[end]) <= valleys->node_m(end)) {
                continue;
            }
            CHECK(r.levels_m.back() >= lake.level_m - 1e-9);
            ++into_lakes;
        }
    }
    CHECK(into_lakes > 10);
    // They cut far less into the valleys than through the ground without.
    const auto cut = [&](const DeepWaters& of, auto&& ground) {
        std::vector<double> cuts;
        for (const RiverStretch& r : of.rivers()) {
            if (r.levels_m.front() > 0.0) cuts.push_back(ground(of.unwarp(r.from)) - r.levels_m.front());
        }
        CHECK(!cuts.empty());
        std::ranges::nth_element(cuts, cuts.begin() + static_cast<std::ptrdiff_t>(cuts.size() / 2));
        return cuts[cuts.size() / 2];
    };
    const auto without = procgen::deep_waters(planet_models(), planet_terrain(),
                                              {.min_discharge_m3s = 300.0, .cell_km = 40.0, .step_m = 5000.0, .shapes = {}});
    const double along = cut(*waters, [&](const Vec3& p) { return valleys->at(p).height_m; });
    const double through = cut(*without, [&](const Vec3& p) { return planet_terrain().elevation(p, 0); });
    CHECK(along < 0.5 * through);
    // The lakes are in the hollows of the valleys, no higher than they spill.
    for (const LakeArea& lake : waters->lakes()) {
        std::size_t under = 0;
        for (const std::uint64_t cell : lake.cells) {
            const Vec3 middle = surface_triangle(surface_cell_id(cell, lake.depth)).vertex_centroid().normalized();
            const std::uint32_t node = valleys->node_at(middle);
            CHECK(node != DeepValleys::kNoNode);
            CHECK(lake.level_m <= static_cast<double>(ways.level_m[node]) + 1.0);  // it does not spill there
            under += valleys->node_m(node) <= lake.level_m + 1e-3 ? 1u : 0u;
        }
        CHECK(under >= 4);
        CHECK(under < lake.cells.size());  // and the shore around
    }
}

TEST_CASE(deep_waters_report_their_progress_and_can_be_cancelled) {
    const procgen::DeepRiverParams params{.min_discharge_m3s = 300.0, .cell_km = 40.0, .step_m = 5000.0, .shapes = {}};
    Progress progress;
    const auto waters = procgen::deep_waters(planet_models(), planet_terrain(), params, {}, nullptr,
                                             ProgressSpan(&progress, 0.5, 1.0));
    CHECK(progress.fraction() == 1.0);
    CHECK(std::string_view(progress.stage()) == "deep rivers' shapes");
    // Reporting changes nothing.
    CHECK(same(*waters, *procgen::deep_waters(planet_models(), planet_terrain(), params)));

    Progress cancelled;
    cancelled.cancel();
    bool threw = false;
    try {
        (void)procgen::deep_waters(planet_models(), planet_terrain(), params, {}, nullptr, ProgressSpan(&cancelled));
    } catch (const Cancelled&) {
        threw = true;
    }
    CHECK(threw);
    // Finer cells take longer.
    const procgen::DeepRiverParams fine{.cell_km = 2.0, .shapes = {}};
    const procgen::DeepRiverParams coarse{.cell_km = 8.0, .shapes = {}};
    CHECK(procgen::deep_waters_cost({}, fine) > procgen::deep_waters_cost({}, coarse));
    CHECK(procgen::deep_waters_cost({}, {}) > 0.0);
}

TEST_CASE(deep_waters_kept_in_a_cache) {
    using procgen::DeepWatersSource;
    const TemporaryDirectory folder;
    const std::filesystem::path cache = folder.path / "cache";
    const procgen::DeepRiverParams params{.min_discharge_m3s = 300.0, .cell_km = 40.0, .step_m = 5000.0, .shapes = {}};  // quick
    const auto files = [&] {
        std::size_t n = 0;
        for (const auto& f : std::filesystem::directory_iterator(cache)) n += f.path().extension() == ".bin" ? 1u : 0u;
        return n;
    };
    DeepWatersSource source{};
    const auto laid = procgen::deep_waters(planet_models(), planet_terrain(), params, cache, &source);
    CHECK(source == DeepWatersSource::LaidAndCached && files() == 1);
    const auto read = procgen::deep_waters(planet_models(), planet_terrain(), params, cache, &source);
    CHECK(source == DeepWatersSource::Cache);
    CHECK(same(*laid, *read));  // to the bit
    CHECK(same(*laid, *procgen::deep_waters(planet_models(), planet_terrain(), params)));

    // Other waters are other files.
    const procgen::DeepRiverParams more{.min_discharge_m3s = 600.0, .cell_km = 40.0, .step_m = 5000.0, .shapes = {}};
    const auto other = procgen::deep_waters(planet_models(), planet_terrain(), more, cache, &source);
    CHECK(source == DeepWatersSource::LaidAndCached && files() == 2 && !same(*laid, *other));

    // A file cut short is laid out again, and written over.
    for (const auto& f : std::filesystem::directory_iterator(cache)) {
        std::filesystem::resize_file(f.path(), std::filesystem::file_size(f.path()) / 2);
    }
    CHECK(same(*laid, *procgen::deep_waters(planet_models(), planet_terrain(), params, cache, &source)));
    CHECK(source == DeepWatersSource::LaidAndCached);
    (void)procgen::deep_waters(planet_models(), planet_terrain(), params, cache, &source);
    CHECK(source == DeepWatersSource::Cache);

    // A folder that cannot be made only leaves them uncached.
    { std::ofstream(folder.path / "file") << "x"; }
    CHECK(same(*laid, *procgen::deep_waters(planet_models(), planet_terrain(), params, folder.path / "file" / "c",
                                            &source)));
    CHECK(source == DeepWatersSource::Laid);
}

TEST_CASE(deep_waters_keep_the_key_of_their_cache) {
    const TemporaryDirectory folder;
    const procgen::DeepRiverParams params{.min_discharge_m3s = 300.0, .cell_km = 40.0, .step_m = 5000.0, .shapes = {}};
    const DeepTerrain& ground = planet_terrain();
    (void)procgen::deep_waters(planet_models(), ground, params, folder.path);
    KeyBytes key;
    key.add(std::uint64_t{8});  // kLayout: raised with it
    key.add(derive_seed(ground.params().tectonics.seed, 211));
    const surface::Rivers& rivers = *planet_models().rivers;
    const std::vector<Column>& columns = rivers.planet().columns();
    key.add(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) {
        key.add(columns[c].surface.id.raw());
        key.add(static_cast<int>(rivers.kind(c)));
        key.add(rivers.receiver(c));
        key.add(rivers.discharge_m3s(c));
        key.add(rivers.lake_level_km(c));
        key.add(rivers.land_runoff_m(c));
        key.add(rivers.precipitation_m(c));
        key.add(rivers.potential_evaporation_m(c));
    }
    key.add(rivers.year_days());
    key.add(rivers.params().lake_min_depth_m);
    key.add(rivers.params().lake_evaporation_scale);
    key.add(ground.sea_radius());
    key.add(ground.params().sea_level_m);
    for (const Vec3& place : key_places(256)) key.add(ground.elevation(place, 0));
    CHECK(!ground.tectonics().volcanoes().empty());
    key.add_volcanoes(ground.tectonics());
    for (const double v : {params.min_discharge_m3s, params.width_coefficient, params.depth_coefficient, params.step_m,
                           params.cell_km}) {
        key.add(v);
    }
    key.add(params.lakes);
    const DeepWaterParams& s = params.shapes;
    for (const double v : {s.meander_wavelength_m, s.meander_m, s.meander_gain, s.valley_m, s.wall_slope, s.levee_m,
                           s.shore_m, s.shore_slope, s.floodplain_widths, s.floodplain_slope, s.meander_widths}) {
        key.add(v);
    }
    key.add(s.meander_octaves);
    CHECK(holds_key(folder.path, "deep-waters-", "sphorex deep waters\n", key.value));
}

TEST_CASE(deep_waters_warp_with_its_cells_is_the_same_to_the_bit) {
    const DeepWaters& waters = *some_waters();
    DeepWaters::WarpCells cells;
    const Vec3 start = on_the_river(0.4);
    for (int i = 0; i < 2000; ++i) {
        const Vec3 dir = (start + Vec3{1e-6 * i, -7e-7 * i, 3e-7 * i}).normalized();  // some metres apart
        CHECK(waters.warp(dir, cells) == waters.warp(dir));
    }
}

TEST_CASE(deep_waters_lay_their_beds_under_the_steps_of_their_water) {
    // A straight river 120 m wide and 6 m deep falling 10 m, in cells of
    // 1 m: its bed lies as deep under the top of the cells its water fills
    // wherever it is along it, not under its level.
    const Vec3 from{1.0, 0.0, 0.0};
    const Vec3 to = Vec3{1.0, 0.01, 0.0}.normalized();
    const Vec3 normal = from.cross(to).normalized();
    RiverStretch river{from, to, 120.0, 6.0, {}};
    for (int k = 0; k <= 64; ++k) river.levels_m.push_back(300.0 - 10.0 * k / 64.0);
    const DeepWaters waters({river}, {}, kEarth, DeepWaterParams{.meander_m = 0.0});
    const double layers_from = 0.25;  // a boundary of the layers over the sea level
    for (const double t : {0.21, 0.4, 0.73}) {
        for (const double off : {0.0, 30.0, 55.0}) {
            const Vec3 dir = (slerp(from, to, t) + normal * (off / kEarth)).normalized();
            std::vector<std::uint32_t> near;
            waters.near(dir, 0.0, 1.0, near);
            const DeepWaters::Shape shape = waters.shape(dir, 400.0, 1.0, near, nullptr, layers_from);
            CHECK_NEAR(shape.water_m, 300.0 - 10.0 * t, 1e-6);
            const double top = layers_from + std::floor(shape.water_m - layers_from);
            const double u = off / 60.0;
            CHECK_NEAR(shape.ground_m, top - 6.0 * (1.0 - u * u), 1e-3);
            // Without the layers, under its level.
            CHECK_NEAR(waters.shape(dir, 400.0, 1.0, near).ground_m, shape.water_m - 6.0 * (1.0 - u * u), 1e-3);
        }
    }
}

TEST_CASE(deep_waters_begin_each_stretch_at_its_own_level) {
    // Two stretches of a straight river 120 m wide, one after the other:
    // just past the end of the first, the water is the second's, a little
    // lower, not the first's end's (which reaches its width past it); past
    // the river's last end, that end's.
    const Vec3 a{1.0, 0.0, 0.0};
    const Vec3 b = Vec3{1.0, 0.01, 0.0}.normalized();
    const Vec3 c = Vec3{1.0, 0.02, 0.0}.normalized();
    RiverStretch first{a, b, 120.0, 6.0, {300.0, 290.0}};
    RiverStretch second{b, c, 120.0, 6.0, {290.0, 280.0}};
    const DeepWaters waters({first, second}, {}, kEarth, DeepWaterParams{.meander_m = 0.0});
    const auto water = [&](const Vec3& dir) {
        std::vector<std::uint32_t> near;
        waters.near(dir, 0.0, 1.0, near);
        return waters.shape(dir, 400.0, 1.0, near).water_m;
    };
    const double length = angle_between(b, c);
    const Vec3 past_joint = slerp(b, c, 30.0 / (kEarth * length));
    CHECK_NEAR(water(past_joint), 290.0 - 10.0 * 30.0 / (kEarth * length), 1e-6);
    const Vec3 past_mouth = slerp(b, c, 1.0 + 30.0 / (kEarth * length));
    CHECK_NEAR(water(past_mouth), 280.0, 1e-9);
}

TEST_CASE(deep_waters_rise_in_a_point) {
    // The first stretch of a river 120 m wide and 6 m deep, from its source:
    // narrow and shallow near it, as wide and deep as it is at its end, and
    // only a cell wide just before the source (not a half disc of its width).
    const Vec3 from{1.0, 0.0, 0.0};
    const Vec3 to = Vec3{1.0, 0.01, 0.0}.normalized();
    const Vec3 normal = from.cross(to).normalized();
    RiverStretch river{from, to, 120.0, 6.0, {300.0, 290.0}};
    river.head = true;
    const DeepWaters head({river}, {}, kEarth, DeepWaterParams{.meander_m = 0.0});
    river.head = false;
    const DeepWaters whole({river}, {}, kEarth, DeepWaterParams{.meander_m = 0.0});
    const double length = angle_between(from, to);
    const auto at = [&](const DeepWaters& waters, double t, double off_m) {
        const Vec3 dir = (slerp(from, to, t) + normal * (off_m / kEarth)).normalized();
        std::vector<std::uint32_t> near;
        waters.near(dir, 0.0, 1.0, near);
        return waters.shape(dir, 400.0, 1.0, near);
    };
    const auto wet = [](const DeepWaters::Shape& s) { return std::isfinite(s.water_m); };
    // A tenth of the way, √0.1 of its width: 38 m across.
    CHECK(wet(at(head, 0.1, 18.0)) && !wet(at(head, 0.1, 20.0)));
    CHECK(wet(at(whole, 0.1, 50.0)));
    CHECK(at(head, 0.1, 0.0).ground_m > at(whole, 0.1, 0.0).ground_m + 1.0);
    // At its end, as the whole.
    CHECK(at(head, 0.999, 0.0).ground_m - at(whole, 0.999, 0.0).ground_m < 0.05);
    // Just before the source, 30 m away.
    const double before = -30.0 / (kEarth * length);
    CHECK(wet(at(whole, before, 0.0)) && !wet(at(head, before, 0.0)));
}

TEST_CASE(deep_waters_keep_their_banks_damp) {
    const DeepWaters& waters = *some_waters();
    const RiverStretch& r = waters.rivers()[0];
    const Vec3 across = r.from.cross(r.to).normalized();
    const double level = r.levels_m[64];
    // `x` metres off the river's middle, on ground a metre over its level.
    const auto damp = [&](double x, double over, double cell_m) {
        const Vec3 dir = waters.unwarp((slerp(r.from, r.to, 0.5) + across * (x / kEarth)).normalized());
        std::vector<std::uint32_t> near;
        waters.near(dir, 0.0, cell_m, near);
        return waters.shape(dir, level + over, cell_m, near).damp;
    };
    CHECK(damp(70.0, 1.0, 1.0) > 0.99);
    double last = 1.0;
    for (const double x : {80.0, 150.0, 220.0, 300.0, 350.0}) {
        const double now = damp(x, 1.0, 1.0);
        CHECK(now <= last);
        // As it is for cells of any level finer than the banks.
        CHECK(std::abs(damp(x, 1.0, 100.0) - now) < 0.05);
        last = now;
    }
    CHECK(damp(220.0, 1.0, 1.0) > 0.05 && damp(220.0, 1.0, 1.0) < 0.95);
    CHECK(damp(365.0, 1.0, 1.0) == 0.0);
    CHECK(damp(150.0, 1.0, 3'000.0) < 0.2);
    // Not high on the walls of a gorge, which a river that falls steeply has.
    RiverStretch steep{r.from, slerp(r.from, r.to, 0.05), 120.0, 6.0, {level, level - 300.0}};
    const DeepWaters gorge({steep}, {}, kEarth, DeepWaterParams{}, 5, "gorge");
    const Vec3 dir = gorge.unwarp((slerp(steep.from, steep.to, 0.5) + across * (180.0 / kEarth)).normalized());
    std::vector<std::uint32_t> near;
    gorge.near(dir, 0.0, 1.0, near);
    CHECK(gorge.shape(dir, level + 400.0, 1.0, near).damp < 0.5 * damp(180.0, 1.0, 1.0));
}

TEST_CASE(deep_waters_are_the_same_from_all_of_a_wide_chunk_as_from_those_by_a_place) {
    // DeepTerrain takes the waters of a chunk seen from orbit place by place.
    const Vec3 middle = upland();
    const Vec3 east = Vec3{0.0, 0.0, 1.0}.cross(middle).normalized(), north = middle.cross(east);
    const auto at = [&](double x, double y) { return (middle + east * x + north * y).normalized(); };
    constexpr int kSide = 40;
    constexpr double kStep = 0.002;  // some 13 km
    std::vector<RiverStretch> rivers;
    for (int i = 0; i < kSide; ++i) {
        for (int j = 0; j < kSide; ++j) {
            const double x = (i - kSide / 2) * kStep, y = (j - kSide / 2) * kStep;
            rivers.push_back({at(x, y), at(x + 0.7 * kStep, y + 0.3 * kStep), 60.0 + 10.0 * (j % 9), 4.0,
                              {200.0 + i, 190.0 + i, 170.0 + i}});
        }
    }
    const CellId cell = locate_surface(at(0.5 * kStep, -0.4 * kStep), 9);
    const LakeArea lake{9, {surface_index(cell)}, 260.0};
    const DeepWaters waters(rivers, {lake}, kEarth, DeepWaterParams{}, 5, "net");
    std::mt19937 engine(8);
    std::uniform_real_distribution<double> within(-0.5 * kSide * kStep, 0.5 * kSide * kStep);
    for (const double cell_m : {60.0, 500.0, 30'000.0}) {
        std::vector<std::uint32_t> all;
        waters.near(middle, 0.06, cell_m, all);
        CHECK(all.size() > 1000);
        int changed = 0;
        for (int k = 0; k < 2000; ++k) {
            const Vec3 dir = at(within(engine), within(engine));
            std::vector<std::uint32_t> by_it;
            waters.near(dir, 0.0, cell_m, by_it);
            CHECK(by_it.size() < 100);
            const DeepWaters::Shape a = waters.shape(dir, 230.0, cell_m, all), b = waters.shape(dir, 230.0, cell_m, by_it);
            CHECK(a.ground_m == b.ground_m && a.water_m == b.water_m && a.damp == b.damp && a.river_m == b.river_m);
            changed += a.ground_m != 230.0;
        }
        CHECK(changed > 100);
    }
}
