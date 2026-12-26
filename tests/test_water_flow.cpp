// Tests of the water at the shore, over the slopes that come out of it, and
// of the water that runs into what is dug.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr double kEarth = 6.371e6;  // m
constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);
constexpr auto kRock = static_cast<std::uint8_t>(DeepMaterial::Rock);

const DeepTerrain& earth() {
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    return terrain;
}

/// The cell under the sea's level there, of the highest that hold sea.
DeepCellId at_the_level(const Vec3& dir) {
    const DeepBall& ball = earth().ball();
    DeepCellId id = *ball.locate(dir * earth().sea_radius());
    if (0.5 * (ball.boundary(id.shell) + ball.boundary(id.shell + 1)) >= earth().sea_radius()) --id.shell;
    return id;
}

/// Some places on the edge of the sea's cells, and on their dry side.
const std::vector<Vec3>& shores() {
    static const std::vector<Vec3> found = [] {
        std::vector<Vec3> out;
        const std::vector<Vec3> dirs = random_directions(400, 33);
        for (std::size_t i = 0; i + 1 < dirs.size() && out.size() < 6; i += 2) {
            Vec3 dry = dirs[i], wet = dirs[i + 1];
            if (earth().elevation(dry, 0) < 0.0) std::swap(dry, wet);
            if (earth().elevation(dry, 0) < 0.0 || earth().elevation(wet, 0) > 0.0) continue;
            for (int k = 0; k < 60; ++k) {
                const Vec3 middle = (dry + wet).normalized();
                const DeepCellId id = at_the_level(middle);
                const bool sea = earth().material(earth().ball().cell_of(id)) == DeepMaterial::Water;
                (sea ? wet : dry) = middle;
            }
            out.push_back(dry);
        }
        return out;
    }();
    return found;
}

/// Edits of the terrain, and water that runs in them.
struct Flowing {
    DeepEdits edits{earth()};
    std::vector<DeepCellId> written;
    WaterFlow flow{earth().ball(),
                   [this](const DeepCellId& id) {
                       const ChunkCell cell = earth().ball().cell_of(id);
                       return WaterFlow::Cell{edits.contents(cell), edits.shape(cell), !edits.edit(id)};
                   },
                   [this](const DeepCellId& id, std::uint8_t contents, CellShape shape) {
                       written.push_back(id);
                       edits.set(id, contents, shape);
                   }};

    std::uint8_t at(const DeepCellId& id) const { return edits.contents(earth().ball().cell_of(id)); }
};

/// The area of the water's faces that are neither level nor nearly so.
double water_walls(const ChunkMesh& mesh) {
    double area = 0.0;
    for (std::size_t i = 0; i < mesh.translucent.size(); i += 3) {
        const auto at = [&](std::size_t k) {
            const auto& p = mesh.vertices[mesh.translucent[i + k]].position;
            return Vec3{p[0], p[1], p[2]};
        };
        const Vec3 across = cross(at(1) - at(0), at(2) - at(0));
        if (std::abs(dot(across.normalized(), mesh.origin.normalized())) < 0.5) area += 0.5 * across.length();
    }
    return area;
}

std::set<DeepCellId> cells_around(const Vec3& centre, double radius) {
    const Vec3 up = centre.normalized();
    const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, up).normalized(), north = cross(up, east);
    std::set<DeepCellId> out;
    for (double x = -radius; x <= radius; x += 0.3) {
        for (double y = -radius; y <= radius; y += 0.3) {
            for (double z = -radius; z <= radius; z += 0.3) {
                if (x * x + y * y + z * z > radius * radius) continue;
                out.insert(*earth().ball().locate(centre + east * x + north * y + up * z));
            }
        }
    }
    return out;
}

}  // namespace

TEST_CASE(water_reaches_the_shore) {
    const DeepBall& ball = earth().ball();
    CHECK(shores().size() == 6u);
    std::size_t wet = 0;
    double gaps = 0.0;
    for (const Vec3& dir : shores()) {
        for (const int level : {0, 1, 2}) {
            const ChunkGeometry g = ball.geometry(ball.chunk_of(at_the_level(dir), level));
            ChunkHalo halo;
            ChunkCells cells = earth().generate(g, halo);
            // The sea is level, so it shows no side: not at the slopes that
            // come out of it, nor on the chunk's edge.
            CHECK(water_walls(build_chunk_mesh(g, cells, halo, deep_material_kinds())) == 0.0);
            for (std::uint32_t i = 0; i < cells.shapes.size(); ++i) {
                if (!is_wet_shape(cells.shapes[i])) continue;
                ++wet;
                if (i % 7 == 0) CHECK(earth().shape({g.key, i}) == cells.shapes[i]);
            }
            // Without the wet shapes it would.
            for (CellShape& s : cells.shapes) s = dry_shape(s);
            for (CellShape& s : halo.side_shapes) s = dry_shape(s);
            gaps += water_walls(build_chunk_mesh(g, cells, halo, deep_material_kinds()));
        }
    }
    CHECK(wet > 100u && gaps > 10.0);
}

TEST_CASE(water_is_still_until_something_is_dug) {
    Flowing sea;
    std::vector<DeepCellId> cells;
    for (const DeepCellId& id : cells_around(shores()[0] * earth().sea_radius(), 4.0)) cells.push_back(id);
    sea.flow.opened(cells);
    CHECK(sea.flow.still() && sea.flow.step(100) == 0u);
    CHECK(sea.edits.edit_count() == 0);
}

TEST_CASE(water_fills_what_is_dug_at_the_shore) {
    const DeepBall& ball = earth().ball();
    for (const Vec3& dir : shores()) {
        Flowing sea;
        const std::uint32_t top = at_the_level(dir).shell;
        std::vector<DeepCellId> dug;
        for (const DeepCellId& id : cells_around(dir * earth().sea_radius(), 3.0)) {
            if (sea.at(id) == kAir || sea.at(id) == kWater) continue;
            sea.edits.set(id, kAir);
            dug.push_back(id);
        }
        CHECK(!dug.empty());
        sea.flow.opened(dug);
        std::size_t filled = 0;
        while (const std::size_t n = sea.flow.step(5)) {
            CHECK(n <= 5u);
            filled += n;
        }
        CHECK(sea.flow.still() && filled > 0 && filled == sea.written.size());
        // Up to the sea's level, and not over it: all but what is dug apart,
        // with rock between it and the water.
        std::size_t apart = 0;
        for (const DeepCellId& id : dug) {
            if (id.shell > top) {
                CHECK(sea.at(id) == kAir);
            } else if (sea.at(id) != kWater) {
                ++apart;
                for (const ChunkCell& next : neighbour_cells(ball, ball.cell_of(id))) {
                    CHECK(!sea.flow.holds_water(ball.first_cell(next)));
                }
            }
        }
        CHECK(20 * apart < dug.size());
        for (const DeepCellId& id : sea.written) CHECK(id.shell <= top && sea.flow.holds_water(id));
        // All at rest: nothing beside the water is left open.
        sea.flow.opened(sea.written);
        CHECK(sea.flow.still());
        CHECK(sea.flow.fed(sea.written.front()));
    }
}

TEST_CASE(water_poured_falls_and_spreads_a_little) {
    const DeepBall& ball = earth().ball();
    Vec3 dir;
    for (const Vec3& at : random_directions(200, 21)) {
        if (earth().elevation(at, 0) > 200.0) dir = at;
    }
    const double ground = earth().sea_radius() + earth().elevation(dir, 0);
    const DeepCellId id = *ball.locate(dir * (ground + 6.0));
    Flowing pool;
    pool.edits.set(id, kWater);
    pool.flow.poured({&id, 1});
    CHECK(!pool.flow.still());
    while (pool.flow.step(50) > 0) {}
    CHECK(pool.flow.still());
    // Down to the ground, and there some cells around.
    CHECK(pool.written.size() > 5u && pool.written.size() < 400u);
    for (const DeepCellId& cell : pool.written) {
        CHECK(cell.shell < id.shell && pool.flow.holds_water(cell));
        CHECK((ball.triangle(cell).vertex_centroid() - dir).length() * ground < 12.0);
    }
    CHECK(!pool.flow.fed(id));
    // Dug beside, in rock far under the ground, no water comes.
    const DeepCellId deep = *ball.locate(dir * (ground - 60.0));
    if (pool.at(deep) == kRock) {
        pool.edits.set(deep, kAir);
        pool.flow.opened({&deep, 1});
        CHECK(pool.flow.still());
    }
}

TEST_CASE(water_let_into_a_hollow_stops) {
    // A shaft of its own beside the sea, longer than one edit lets it run.
    const DeepBall& ball = earth().ball();
    std::vector<DeepCellId> tunnel;
    // Cells of a made-up world: all rock but a level gallery, with water at
    // its start.
    std::set<DeepCellId> open;
    DeepCellId at = *ball.locate(shores()[0] * (earth().sea_radius() - 500.0));
    const DeepCellId source = at;
    const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, shores()[0]).normalized();
    for (int i = 0; i < 80; ++i) {
        open.insert(at);
        tunnel.push_back(at);
        // Straight east: across the side that leads there the most.
        DeepCellId next = at;
        for (const ChunkCell& cell : neighbour_cells(ball, ball.cell_of(at))) {
            const DeepCellId id = ball.first_cell(cell);
            if (id.shell != at.shell || open.contains(id)) continue;
            if (next == at || dot(ball.triangle(id).vertex_centroid() - ball.triangle(next).vertex_centroid(), east) > 0.0) {
                next = id;
            }
        }
        at = next;
    }
    std::set<DeepCellId> water{source};
    WaterFlow flow(
        ball,
        [&](const DeepCellId& id) {
            return WaterFlow::Cell{water.contains(id) ? kWater : open.contains(id) ? kAir : kRock, CellShape::Normal,
                                   id == source};
        },
        [&](const DeepCellId& id, std::uint8_t, CellShape) { water.insert(id); });
    CHECK(open.size() == 80u);
    flow.opened({&tunnel[1], 1});
    while (flow.step(100) > 0) {}
    CHECK(flow.still() && water.size() == static_cast<std::size_t>(WaterFlow::kFedRun) + 2u);
    // Another edit where it stopped, and it goes on to the end.
    flow.opened({&tunnel[water.size()], 1});
    while (flow.step(100) > 0) {}
    CHECK(water.size() == 80u);
}

TEST_CASE(water_rises_to_its_level_and_no_more) {
    // A made-up world: a column of water 6 cells high, joined at its foot to
    // a shaft 12 high.
    const DeepBall& ball = earth().ball();
    const DeepCellId foot = *ball.locate(shores()[0] * (earth().sea_radius() - 500.0));
    const DeepCellId shaft = ball.first_cell(neighbour_cells(ball, ball.cell_of(foot)).front());
    const auto up = [](DeepCellId id, std::uint32_t k) {
        id.shell += k;
        return id;
    };
    std::set<DeepCellId> water, open;
    for (std::uint32_t k = 0; k < 6; ++k) water.insert(up(foot, k));
    for (std::uint32_t k = 0; k < 12; ++k) open.insert(up(shaft, k));
    // A wall between them, but at the foot.
    const std::set<DeepCellId> sea = water;
    WaterFlow flow(
        ball,
        [&](const DeepCellId& id) {
            const bool wall = open.contains(id) && id != shaft && !water.contains(id) && !water.contains(up(id, -1u));
            return WaterFlow::Cell{water.contains(id) ? kWater : open.contains(id) && !wall ? kAir : kRock,
                                   CellShape::Normal, sea.contains(id)};
        },
        [&](const DeepCellId& id, std::uint8_t, CellShape) { water.insert(id); });
    flow.opened({&shaft, 1});
    while (flow.step(3) > 0) {}
    for (std::uint32_t k = 0; k < 12; ++k) CHECK(water.contains(up(shaft, k)) == (k < 6));
}
