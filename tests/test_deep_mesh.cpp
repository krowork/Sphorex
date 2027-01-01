// Tests of the faces of a deep ball's chunks: how their columns meet, a face
// exactly where two contents meet, closed around what is opaque, and the
// halo of the terrain as its chunks have it.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <bit>
#include <limits>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <thread>
#include <tuple>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr double kEarth = 6.371e6;  // m
constexpr std::uint8_t kAir = 0;
constexpr std::uint8_t kWater = 1;
constexpr std::uint8_t kRock = 2;

const ContentKinds& kinds() {
    static const ContentKinds k = deep_material_kinds();
    return k;
}

/// A chunk of a ball of 1 km at depth 24 (cells of 2 m), at a level.
ChunkGeometry small_chunk(const DeepBall& ball, int level) {
    return ball.geometry(ball.chunk_of(*ball.locate(Vec3{0.2, 0.7, 0.4}.normalized() * 950.0), level));
}

/// Random contents in lumps: each cell like a neighbour of it more often
/// than not.
std::vector<std::uint8_t> lumpy(std::size_t count, std::mt19937_64& rng, std::uint8_t kinds_used) {
    std::vector<std::uint8_t> out(count);
    std::uniform_int_distribution<int> pick(0, kinds_used - 1);
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = i > 0 && rng() % 3 != 0 ? out[i - 1] : static_cast<std::uint8_t>(pick(rng));
    }
    return out;
}

/// The faces there must be, by the rule of deep_mesh.hpp: triangles of
/// opaque and translucent faces.
std::pair<std::size_t, std::size_t> expected(const ChunkGeometry& g, const ChunkCells& cells, const ChunkHalo& halo) {
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::uint32_t layers = g.layers();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
    std::size_t opaque = 0;
    std::size_t translucent = 0;
    const auto count = [&](std::uint8_t a, std::uint8_t b, bool border, std::size_t triangles) {
        if (a == b) return;
        const ContentKind ka = kinds()[a];
        const ContentKind kb = kinds()[b];
        if (ka == kb && ka != ContentKind::Translucent) return;  // two empty or two opaque
        const bool a_stronger = ka > kb || (ka == kb && a > b);
        const std::uint8_t face = a_stronger ? a : b;
        if (!a_stronger && border && kb != ContentKind::Opaque) return;
        (kinds()[face] == ContentKind::Translucent ? translucent : opaque) += triangles;
    };
    const auto at = [&](std::uint32_t l, std::uint32_t j) { return cells.at(l * columns + j); };
    for (std::uint32_t j = 0; j < columns; ++j) {
        for (std::uint32_t l = 0; l + 1 < layers; ++l) count(at(l, j), at(l + 1, j), false, 2);
        if (!halo.below.empty()) count(at(0, j), halo.below[j], true, 2);
        if (!halo.above.empty()) count(at(layers - 1, j), halo.above[j], true, 2);
        for (int e = 0; e < 4; ++e) {
            const std::int32_t n = topology.neighbours[j][static_cast<std::size_t>(e)];
            if (n < 0 || static_cast<std::uint32_t>(n) < j) continue;
            for (std::uint32_t l = 0; l < layers; ++l) count(at(l, j), at(l, static_cast<std::uint32_t>(n)), false, 2);
        }
    }
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        for (std::uint32_t l = 0; l < layers; ++l) {
            count(at(l, topology.borders[i].first), halo.sides[i * layers + l], true, 2);
        }
    }
    return {opaque, translucent};
}

/// Every triangle faces the way its vertices' normals say (within a degree
/// or so of the plane's, for the walls exactly), but the skirts, lit as the
/// top of the ground: their normals lie in their (upright) planes.
bool faces_its_normals(const ChunkMesh& mesh) {
    for (const std::vector<std::uint32_t>* list : {&mesh.opaque, &mesh.translucent}) {
        for (std::size_t t = 0; t < list->size(); t += 3) {
            const auto point = [&](std::size_t k) {
                const auto& p = mesh.vertices[(*list)[t + k]].position;
                return Vec3{p[0], p[1], p[2]};
            };
            const Vec3 n = cross(point(1) - point(0), point(2) - point(0));
            if (!(n.length() > 0.0)) return false;
            const double facing = dot(n.normalized(), mesh.vertices[(*list)[t]].normal());
            if (facing < 0.9 && std::abs(facing) > 0.02) return false;
        }
    }
    return true;
}

}  // namespace

TEST_CASE(deep_mesh_topology) {
    for (int k = 0; k <= kChunkColumnDepth; k += 2) {
        const ChunkTopology& t = chunk_topology(k);
        const std::size_t columns = std::size_t{1} << k;
        CHECK(t.neighbours.size() == columns);
        CHECK(2 * t.inner.size() + t.borders.size() == 4 * columns);
        CHECK(t.corner_count == ((1u << (k / 2)) + 1) * ((1u << (k / 2)) + 1));
        for (std::uint32_t j = 0; j < columns; ++j) {
            for (int e = 0; e < 4; ++e) {
                const std::int32_t n = t.neighbours[j][static_cast<std::size_t>(e)];
                if (n < 0) continue;
                const auto& back = t.neighbours[static_cast<std::size_t>(n)];
                CHECK(std::count(back.begin(), back.end(), static_cast<std::int32_t>(j)) == 1);
            }
        }
        CHECK(&chunk_topology(k) == &t);  // kept
    }
    // The edge of a chunk of 4096 columns: 64 per side.
    CHECK(chunk_topology(kChunkColumnDepth).borders.size() == 256u);
    CHECK_THROWS(chunk_topology(kChunkColumnDepth + 2));
    CHECK_THROWS(chunk_topology(3));
}

TEST_CASE(deep_mesh_neighbours) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    for (const Vec3& dir : random_directions(20, 41)) {
        for (const int level : {0, 5, 20, 26}) {
            const ChunkCell cell = ball.cell_of(*ball.locate(dir * kEarth * 0.9999), level);
            const std::vector<ChunkCell> next = neighbour_cells(ball, cell);
            // Over and under only within its band: at the coarse levels, a
            // cell may be all of it.
            CHECK(next.size() >= 4u && next.size() <= 6u);
            if (level <= 5) CHECK(next.size() == 6u);
            for (const ChunkCell& n : next) {
                CHECK(n != cell && n.key.level == level);
                // And it is a neighbour of each of them.
                const std::vector<ChunkCell> back = neighbour_cells(ball, n);
                CHECK(std::find(back.begin(), back.end(), cell) != back.end());
            }
        }
    }
    // Across a chunk's edge, the cell is in another chunk, in its first layer.
    const ChunkGeometry g = ball.geometry(ball.chunk_of(*ball.locate(Vec3{0.3, -0.2, 0.9}.normalized() * kEarth * 0.99)));
    const ChunkTopology& topology = chunk_topology(kChunkColumnDepth);
    for (const auto& [j, e] : topology.borders) {
        const ChunkCell across = cell_across(ball, g, j, e);
        CHECK(across.key != g.key && across.key.group == g.key.group && across.local < across.key.columns());
    }
    const auto [j, e, n] = topology.inner.front();
    CHECK((cell_across(ball, g, j, e) == ChunkCell{g.key, n}));
}

TEST_CASE(deep_mesh_marks_what_is_sheltered) {
    // Rock with a cave in it, under the open air: only the cave's floor is
    // marked, and nothing else changes.
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball, 0);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const auto layers = g.layers();
    const std::size_t borders = chunk_topology(g.key.cell_depth() - g.key.quad_depth()).borders.size();
    const std::uint32_t ground = layers - 2;  // the layers of rock
    ChunkCells cells;
    cells.key = g.key;
    cells.cells.assign(g.cell_count(), kRock);
    std::fill(cells.cells.begin() + std::ptrdiff_t{ground} * columns, cells.cells.end(), kAir);
    for (std::uint32_t j = 0; j < columns; ++j) cells.cells[2 * columns + j] = kAir;
    ChunkHalo halo;
    halo.sides.resize(borders * layers);
    for (std::size_t i = 0; i < halo.sides.size(); ++i) {
        const std::size_t l = i % layers;
        halo.sides[i] = l >= ground || l == 2 ? kAir : kRock;
    }
    const std::vector<std::int32_t> under(columns, static_cast<std::int32_t>(ground) - 1);
    const ChunkMesh plain = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
    const ChunkMesh marked = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0, .sheltered = under});
    CHECK(marked.opaque == plain.opaque && marked.vertices.size() == plain.vertices.size());
    std::size_t floor = 0, open = 0;
    for (const std::uint32_t i : marked.opaque) {
        const ChunkVertex& v = marked.vertices[i];
        const Vec3 at = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
        const bool in_cave = std::abs(at.length() - g.radii[2]) < 0.1;
        const bool looks_up = dot(v.normal(), at.normalized()) > 0.9;
        CHECK((v.contents() == kRock + kShelteredMark) == (in_cave && looks_up));
        CHECK(v.contents() == kRock || v.contents() == kRock + kShelteredMark);
        (in_cave ? floor : open) += looks_up ? 1 : 0;
    }
    CHECK(floor == 6 * columns && open == 6 * columns);
    // Contents that would be taken for marked ones are not left as they are.
    ChunkCells high = cells;
    ChunkHalo high_halo = halo;
    std::ranges::replace(high.cells, kRock, std::uint8_t{250});
    std::ranges::replace(high_halo.sides, kRock, std::uint8_t{250});
    ContentKinds opaque = kinds();
    opaque[250] = opaque[kShelteredMark - 1] = ContentKind::Opaque;
    const ChunkMesh lowered = build_chunk_mesh(g, high, high_halo, opaque, {.skirt_cells = 0, .sheltered = under});
    CHECK(lowered.opaque == plain.opaque);
    for (const ChunkVertex& v : lowered.vertices) CHECK(v.contents() == kShelteredMark - 1);
    const ChunkMesh kept = build_chunk_mesh(g, high, high_halo, opaque, {.skirt_cells = 0});
    for (const ChunkVertex& v : kept.vertices) CHECK(v.contents() == 250);
    const std::vector<std::int32_t> few(columns - 1, 0);
    CHECK_THROWS(build_chunk_mesh(g, cells, halo, kinds(), {.sheltered = few}));
}

TEST_CASE(deep_mesh_faces_where_contents_meet) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    std::mt19937_64 rng(42);
    for (const int level : {0, 2, 6}) {
        const ChunkGeometry g = small_chunk(ball, level);
        const auto columns = static_cast<std::uint32_t>(g.columns.size());
        const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
        for (int trial = 0; trial < 3; ++trial) {
            ChunkCells cells;
            cells.key = g.key;
            cells.cells = lumpy(g.cell_count(), rng, 5);
            ChunkHalo halo;
            halo.above = lumpy(columns, rng, 5);
            halo.below = lumpy(columns, rng, 5);
            halo.sides = lumpy(topology.borders.size() * g.layers(), rng, 5);
            const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
            const auto [opaque, translucent] = expected(g, cells, halo);
            CHECK(mesh.opaque.size() == 3 * opaque);
            CHECK(mesh.translucent.size() == 3 * translucent);
            CHECK(faces_its_normals(mesh));
            for (const std::uint32_t i : mesh.opaque) CHECK(kinds()[mesh.vertices[i].contents()] == ContentKind::Opaque);
            for (const std::uint32_t i : mesh.translucent) CHECK(mesh.vertices[i].contents() == kWater);
            // Skirts only add walls, lit as the top of the ground.
            const ChunkMesh skirted = build_chunk_mesh(g, cells, halo, kinds());
            CHECK(skirted.opaque.size() >= mesh.opaque.size() && skirted.translucent.size() == mesh.translucent.size());
            CHECK(faces_its_normals(skirted));
            // A skirt's normals are 1 / (1 + k) long, k cells under the top,
            // to their bytes' precision: k within 0.06.
            for (const ChunkVertex& v : skirted.vertices) {
                const double k = 1.0 / v.normal().length() - 1.0;
                CHECK(std::abs(k - std::round(k)) < 0.07 && std::round(k) <= 2.0);
            }
        }
        // One content all round: nothing.
        ChunkCells rock;
        rock.key = g.key;
        rock.uniform = kRock;
        ChunkHalo same{std::vector<std::uint8_t>(columns, kRock), std::vector<std::uint8_t>(columns, kRock), {},
                       std::vector<std::uint8_t>(topology.borders.size() * g.layers(), kRock), {}};
        CHECK(build_chunk_mesh(g, rock, same, kinds()).empty());
        same.above.assign(columns, kAir);
        const ChunkMesh top = build_chunk_mesh(g, rock, same, kinds(), {.skirt_cells = 0});
        CHECK(top.opaque.size() == 6 * columns && top.translucent.empty());
        ChunkHalo wrong = same;
        wrong.sides.pop_back();
        CHECK_THROWS(build_chunk_mesh(g, rock, wrong, kinds()));
        // Water in air, its walls on the edge steps: the same faces, those
        // walls lit as tops, their normals straight up.
        ChunkCells water;
        water.key = g.key;
        water.uniform = kWater;
        ChunkHalo air{std::vector<std::uint8_t>(columns, kAir), std::vector<std::uint8_t>(columns, kAir), {},
                      std::vector<std::uint8_t>(topology.borders.size() * g.layers(), kAir), {}};
        const ChunkMesh walled = build_chunk_mesh(g, water, air, kinds(), {.skirt_cells = 0});
        air.steps.assign(air.sides.size(), 1);
        const ChunkMesh stepped = build_chunk_mesh(g, water, air, kinds(), {.skirt_cells = 0});
        CHECK(!walled.translucent.empty() && stepped.translucent.size() == walled.translucent.size());
        const auto upright = [&](const ChunkMesh& mesh) {
            std::size_t n = 0;
            for (const ChunkVertex& v : mesh.vertices) {
                const Vec3 at = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
                if (std::abs(dot(v.normal(), at.normalized())) > 0.99 && std::abs(v.normal().length() - 1.0) < 0.02) {
                    ++n;
                }
            }
            return n;
        };
        CHECK(upright(walled) < walled.vertices.size());
        CHECK(upright(stepped) == stepped.vertices.size());
        air.steps.pop_back();
        CHECK_THROWS(build_chunk_mesh(g, water, air, kinds()));
    }
}

TEST_CASE(deep_mesh_puts_the_top_of_the_sea_at_its_level) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball, 2);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::uint32_t layers = g.layers();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
    const double cell = g.radii[1] - g.radii[0];
    // Water under the boundary k, air over it, alike all round.
    const std::uint32_t k = layers / 2;
    ChunkCells cells;
    cells.key = g.key;
    cells.cells.resize(std::size_t{columns} * layers);
    for (std::uint32_t l = 0; l < layers; ++l) {
        std::fill_n(&cells.cells[std::size_t{l} * columns], columns, l < k ? kWater : kAir);
    }
    ChunkHalo halo;
    halo.above.assign(columns, kAir);
    halo.below.assign(columns, kWater);
    halo.sides.resize(topology.borders.size() * layers);
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        for (std::uint32_t l = 0; l < layers; ++l) halo.sides[i * layers + l] = l < k ? kWater : kAir;
    }
    const auto radii = [&](const ChunkMesh& mesh) {
        std::set<long long> out;  // in millimetres
        for (const std::uint32_t i : mesh.translucent) {
            const ChunkVertex& v = mesh.vertices[i];
            out.insert(std::llround(1000.0 * (g.origin + Vec3{v.position[0], v.position[1], v.position[2]}).length()));
        }
        return out;
    };
    const auto mm = [](double r) { return std::llround(1000.0 * r); };
    const ChunkMesh plain = build_chunk_mesh(g, cells, halo, kinds());
    CHECK(plain.translucent.size() == 6 * columns);  // the top of the water
    CHECK(radii(plain) == std::set<long long>{mm(g.radii[k])});
    // A sea within half a cell, over or under it: onto its level, faces as many.
    for (const double off : {0.3, -0.45}) {
        const double sea = g.radii[k] + off * cell;
        const ChunkMesh level = build_chunk_mesh(g, cells, halo, kinds(), {.sea_radius = sea});
        CHECK(level.translucent == plain.translucent && level.opaque == plain.opaque);
        // Its caps may lean any way now.
        CHECK(plain.translucent_caps.tilt < 0.01 && level.translucent_caps.tilt == 1.0);
        const std::set<long long> r = radii(level);
        CHECK(r.size() == 1 && std::abs(*r.begin() - mm(sea)) <= 2);
        // Or onto its top, where one is given.
        const double top = g.radii[k] - 0.2 * cell;
        const std::set<long long> topped = radii(build_chunk_mesh(g, cells, halo, kinds(), {.sea_radius = sea, .sea_top = top}));
        CHECK(topped.size() == 1 && std::abs(*topped.begin() - mm(top)) <= 2);
        // But for chunks of thinner cells, and seas farther.
        CHECK(radii(build_chunk_mesh(g, cells, halo, kinds(), {.sea_radius = sea, .sea_cell_m = 1.01 * cell})) ==
              radii(plain));
    }
    CHECK(radii(build_chunk_mesh(g, cells, halo, kinds(), {.sea_radius = g.radii[k] + 0.6 * cell})) == radii(plain));
    // A lake's level at some of the corners: those onto its top, whatever the
    // sea's; the rest as they were.
    ChunkHalo lake = halo;
    const double level = g.radii[k] + 0.4 * cell;
    const double top = g.radii[k] + 0.3 * cell;
    lake.still.push_back({level, top, {}});
    CHECK(radii(build_chunk_mesh(g, cells, lake, kinds())) == std::set<long long>{mm(top)});  // at all of them
    lake.still[0].corners.assign(topology.corners[0].begin(), topology.corners[0].end());
    CHECK(radii(build_chunk_mesh(g, cells, lake, kinds())) == (std::set<long long>{mm(g.radii[k]), mm(top)}));
    CHECK(radii(build_chunk_mesh(g, cells, lake, kinds(), {.sea_radius = g.radii[k] - 0.2 * cell})) ==
          (std::set<long long>{mm(g.radii[k] - 0.2 * cell), mm(top)}));
    lake.still[0].corners = {static_cast<std::uint16_t>(topology.corner_count)};
    CHECK_THROWS(build_chunk_mesh(g, cells, lake, kinds()));
    ChunkHalo bed = halo;
    bed.beds = {{static_cast<std::uint16_t>(topology.corner_count), 0.0, 1.0}};
    CHECK_THROWS(build_chunk_mesh(g, cells, bed, kinds()));
    CHECK_THROWS(build_chunk_mesh(g, cells, halo, kinds(), {.sea_radius = -1.0}));
    CHECK_THROWS(build_chunk_mesh(g, cells, halo, kinds(), {.sea_radius = g.radii[k], .sea_top = -1.0}));
}

TEST_CASE(deep_mesh_puts_the_caps_over_then_under_then_the_walls) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    std::mt19937_64 rng(44);
    for (const int level : {0, 2, 6}) {
        const ChunkGeometry g = small_chunk(ball, level);
        const auto columns = static_cast<std::uint32_t>(g.columns.size());
        const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
        ChunkCells cells;
        cells.key = g.key;
        cells.cells = lumpy(g.cell_count(), rng, 5);
        ChunkHalo halo;
        halo.above = lumpy(columns, rng, 5);
        halo.below = lumpy(columns, rng, 5);
        halo.sides = lumpy(topology.borders.size() * g.layers(), rng, 5);
        const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, kinds());
        for (const bool translucent : {false, true}) {
            const std::vector<std::uint32_t>& list = translucent ? mesh.translucent : mesh.opaque;
            const ChunkMesh::Caps& caps = translucent ? mesh.translucent_caps : mesh.opaque_caps;
            CHECK(caps.over > 0 && caps.under > 0 && caps.over % 3 == 0 && caps.under % 3 == 0);
            CHECK(caps.over + caps.under < list.size());  // and walls
            CHECK(caps.tilt > 0.0 && caps.tilt < 0.01);    // cells of 2 m on a ball of 1 km
            const double least = std::sqrt(1.0 - caps.tilt * caps.tilt) - 1e-6;
            for (std::size_t t = 0; t < list.size(); t += 3) {
                const auto at = [&](std::size_t k) {
                    const auto& p = mesh.vertices[list[t + k]].position;
                    return Vec3{p[0], p[1], p[2]};
                };
                // Its front's normal (counter-clockwise), against the up at
                // its first corner.
                const double up = dot(cross(at(1) - at(0), at(2) - at(0)).normalized(), (g.origin + at(0)).normalized());
                if (t < caps.over) {
                    CHECK(up >= least);
                } else if (t < caps.over + caps.under) {
                    CHECK(-up >= least);
                } else {
                    CHECK(std::abs(up) < 0.01);
                }
            }
        }
    }
}

TEST_CASE(deep_mesh_groups_the_walls_by_where_they_face) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    std::mt19937_64 rng(45);
    std::uniform_real_distribution<double> unit(-1.0, 1.0);
    std::size_t groups = 0, away = 0;
    for (const int level : {0, 2, 6}) {
        const ChunkGeometry g = small_chunk(ball, level);
        const auto columns = static_cast<std::uint32_t>(g.columns.size());
        const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
        ChunkCells cells;
        cells.key = g.key;
        cells.cells = lumpy(g.cell_count(), rng, 5);
        ChunkHalo halo;
        halo.above = lumpy(columns, rng, 5);
        halo.below = lumpy(columns, rng, 5);
        halo.sides = lumpy(topology.borders.size() * g.layers(), rng, 5);
        const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, kinds());
        const auto at = [&](std::size_t k) {
            const auto& p = mesh.vertices[mesh.opaque[k]].position;
            return Vec3{p[0], p[1], p[2]};
        };
        // The groups make the walls, each facing within its group's spread.
        std::size_t first = mesh.opaque_caps.over + mesh.opaque_caps.under;
        std::size_t walls = 0;
        for (const ChunkMesh::WallGroup& group : mesh.opaque_walls) {
            walls += group.count;
            // One way each, but for the ball's curve: much over a chunk of
            // coarse cells on a ball of 1 km.
            const double spread = std::atan2(group.sin_spread, group.cos_spread);
            const Vec3 axis{group.axis[0], group.axis[1], group.axis[2]};
            CHECK(group.count == 0 || std::abs(axis.length() - 1.0) < 1e-6);
            CHECK(group.count % 3 == 0 && spread >= 0.0 && spread < (level == 0 ? 0.01 : 1.0));
            for (std::size_t t = first; t < first + group.count; t += 3) {
                const Vec3 n = cross(at(t + 1) - at(t), at(t + 2) - at(t)).normalized();
                CHECK(std::atan2(cross(n, axis).length(), dot(n, axis)) <= spread + 1e-4);
            }
            first += group.count;
        }
        CHECK(walls > 0 && walls == mesh.opaque.size() - mesh.opaque_caps.over - mesh.opaque_caps.under);
        // No corner of a wall twice.
        std::set<std::array<std::uint32_t, 4>> corners;
        std::set<std::uint32_t> used(mesh.opaque.end() - static_cast<std::ptrdiff_t>(walls), mesh.opaque.end());
        for (const std::uint32_t v : used) {
            const ChunkVertex& c = mesh.vertices[v];
            corners.insert({std::bit_cast<std::uint32_t>(c.position[0]), std::bit_cast<std::uint32_t>(c.position[1]),
                            std::bit_cast<std::uint32_t>(c.position[2]), c.packed});
        }
        CHECK(corners.size() == used.size());
        // From eyes near and far, all ways: a group taken to face away has
        // none of its walls' fronts towards the eye.
        for (int i = 0; i < 400; ++i) {
            const Vec3 way = Vec3{unit(rng), unit(rng), unit(rng)}.normalized();
            const double far = mesh.reach_m * std::pow(10.0, 0.01 + 2.0 * (unit(rng) + 1.0) * 0.5);
            const Vec3 eye = g.origin + way * far;
            first = mesh.opaque_caps.over + mesh.opaque_caps.under;
            const unsigned facing_away = walls_facing_away(mesh.opaque_walls, g.origin, mesh.reach_m, eye);
            for (std::size_t k = 0; k < mesh.opaque_walls.size(); ++k) {
                const ChunkMesh::WallGroup& group = mesh.opaque_walls[k];
                groups += group.count > 0 ? 1u : 0u;
                CHECK(group.count > 0 || (facing_away >> k & 1u) == 0);
                if ((facing_away >> k & 1u) != 0) {
                    ++away;
                    for (std::size_t t = first; t < first + group.count; t += 3) {
                        const Vec3 n = cross(at(t + 1) - at(t), at(t + 2) - at(t));
                        CHECK(dot(eye - (g.origin + at(t)), n) < 0.0);
                    }
                }
                first += group.count;
            }
        }
    }
    // And many of them do, from all around.
    CHECK(away * 4 > groups);
}

TEST_CASE(deep_mesh_closes_around_what_is_opaque) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    std::mt19937_64 rng(43);
    const ChunkGeometry g = small_chunk(ball, 1);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    ChunkCells cells;
    cells.key = g.key;
    std::vector<std::uint8_t> lumps = lumpy(g.cell_count(), rng, 2);
    for (std::uint8_t& c : lumps) c = c == 0 ? kAir : kRock;
    cells.cells = lumps;
    // Air all round: every edge of the opaque faces is met an even number of
    // times (twice, or four times where cells meet at an edge only).
    ChunkHalo halo{std::vector<std::uint8_t>(columns, kAir), std::vector<std::uint8_t>(columns, kAir), {},
                   std::vector<std::uint8_t>(chunk_topology(12).borders.size() * g.layers(), kAir), {}};
    const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, kinds());
    CHECK(!mesh.opaque.empty() && mesh.translucent.empty());
    std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, int> edges;
    for (std::size_t t = 0; t < mesh.opaque.size(); t += 3) {
        for (int k = 0; k < 3; ++k) {
            auto a = mesh.vertices[mesh.opaque[t + static_cast<std::size_t>(k)]].position;
            auto b = mesh.vertices[mesh.opaque[t + static_cast<std::size_t>((k + 1) % 3)]].position;
            if (b < a) std::swap(a, b);
            ++edges[{a, b}];
        }
    }
    // The diagonals of the faces are met twice too: by the two triangles of
    // each.
    std::size_t odd = 0;
    for (const auto& [edge, n] : edges) {
        if (n % 2 != 0) ++odd;
    }
    CHECK(odd == 0u);
}

TEST_CASE(deep_mesh_closes_the_leaves_at_its_edges) {
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball, 1);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::size_t borders = chunk_topology(12).borders.size();
    const std::uint32_t top = g.layers() - 3;  // of the leaves
    ChunkCells cells;
    cells.key = g.key;
    for (std::uint32_t l = 0; l < g.layers(); ++l) cells.cells.insert(cells.cells.end(), columns, l < top ? kRock : kAir);
    ChunkHalo halo{std::vector<std::uint8_t>(columns, kAir), std::vector<std::uint8_t>(columns, kRock), {}, {}, {}};
    for (std::size_t i = 0; i < borders; ++i) {
        for (std::uint32_t l = 0; l < g.layers(); ++l) halo.sides.push_back(l < top ? kRock : kAir);
    }
    const auto walls = [&](const ChunkMeshOptions& options, double& leaning) {
        const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, kinds(), options);
        std::size_t n = 0;
        leaning = 0.0;
        for (std::size_t i = mesh.opaque_caps.over + mesh.opaque_caps.under; i < mesh.opaque.size(); ++i, ++n) {
            leaning = std::max(leaning, dot(mesh.vertices[mesh.opaque[i]].normal(), g.origin.normalized()));
        }
        return n / 6;
    };
    // The ground hangs skirts lit as its top. Leaves close with walls lit as
    // such, all the way down.
    double up = 0.0;
    CHECK(walls({}, up) == 2 * borders && up > 0.9);
    ChunkMeshOptions leaves;
    leaves.leaves[kRock] = true;
    CHECK(walls(leaves, up) == top * borders && up < 0.1);
}

TEST_CASE(deep_mesh_is_the_same_however_fine) {
    // The same cells have the same faces in quads of 1e-7 rad
    // and of 1e-8, whose corners' dot products a double cannot tell apart.
    const Vec3 dir = Vec3{0.3, 0.5, 0.7}.normalized();
    std::size_t faces = 0;
    for (const int depth : {41, 45, 50, kMaxDeepDepth}) {
        const DeepBall ball({.radius = kEarth, .depth = depth});
        const ChunkGeometry g = ball.geometry(ball.chunk_of(*ball.locate(dir * (kEarth - 100.0 * ball.shell_thickness()))));
        CHECK(g.layers() == kChunkLayers && g.columns.size() == kChunkColumns);
        std::mt19937_64 rng(48);
        ChunkCells cells;
        cells.key = g.key;
        cells.cells = lumpy(kChunkCells, rng, 3);
        ChunkHalo halo;
        halo.above.assign(kChunkColumns, kAir);
        halo.below.assign(kChunkColumns, kAir);
        halo.sides.assign(chunk_topology(kChunkColumnDepth).borders.size() * g.layers(), kAir);
        const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, kinds());
        if (faces == 0) faces = mesh.opaque.size();
        CHECK(faces > 0u && mesh.opaque.size() == faces);
    }
}

TEST_CASE(deep_mesh_of_the_terrain) {
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    const DeepBall& ball = terrain.ball();
    std::size_t meshed = 0;
    for (const Vec3& dir : random_directions(6, 44)) {
        const double ground = terrain.sea_radius() + std::max(0.0, terrain.elevation(dir, 0));
        for (const int level : {0, 4}) {
            const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - std::ldexp(5.0, level))), level);
            const ChunkGeometry g = ball.geometry(key);
            ChunkHalo halo;
            const ChunkCells cells = terrain.generate(g, halo);
            // The same cells as without the halo.
            const ChunkCells plain = terrain.generate(g);
            CHECK(cells.uniform == plain.uniform && cells.cells == plain.cells);
            // The halo as the chunks around have it.
            const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.quad_depth());
            CHECK(halo.across.size() == topology.borders.size());
            for (std::size_t i = 0; i < halo.across.size(); i += 5) {
                const auto [j, e] = topology.borders[i];
                CHECK(halo.across[i] == cell_across(ball, g, j, e));
                for (std::uint32_t l = 0; l < g.layers(); l += 3) {
                    const ChunkCell c{halo.across[i].key, halo.across[i].local + l * halo.across[i].key.columns()};
                    CHECK(halo.sides[i * g.layers() + l] == static_cast<std::uint8_t>(terrain.material(c)));
                }
            }
            ChunkKey over = key;
            ++over.group;
            ChunkKey under = key;
            --under.group;
            for (std::uint32_t j = 0; j < key.columns(); j += 97) {
                CHECK(halo.above[j] == static_cast<std::uint8_t>(terrain.material({over, j})));
                CHECK(halo.below[j] ==
                      static_cast<std::uint8_t>(terrain.material({under, (kChunkLayers - 1) * key.columns() + j})));
            }
            // And the cells over and under those across, and beyond the corners.
            const std::uint32_t last = (kChunkLayers - 1) * key.columns();
            const auto in_group = [&](ChunkCell c, int groups, std::uint32_t local) {
                c.key.group = static_cast<std::uint32_t>(static_cast<std::int64_t>(c.key.group) + groups);
                c.local += local;
                return static_cast<std::uint8_t>(terrain.material(c));
            };
            CHECK(halo.sides_above.size() == halo.across.size() && halo.sides_below.size() == halo.across.size());
            for (std::size_t i = 0; i < halo.across.size(); i += 5) {
                CHECK(halo.sides_above[i] == in_group(halo.across[i], 1, 0));
                CHECK(halo.sides_below[i] == in_group(halo.across[i], -1, last));
            }
            CHECK(halo.beyond.size() == 4u);
            for (const ChunkHalo::Beyond& beyond : halo.beyond) {
                CHECK(beyond.cell == cell_beyond(ball, key, beyond.corner));
                CHECK(beyond.contents.size() == g.layers() + 2u);
                CHECK(beyond.contents.front() == in_group(beyond.cell, -1, last));
                CHECK(beyond.contents.back() == in_group(beyond.cell, 1, 0));
                for (std::uint32_t l = 0; l < g.layers(); ++l) {
                    CHECK(beyond.contents[l + 1] == in_group(beyond.cell, 0, l * key.columns()));
                }
            }
            const ChunkMesh mesh = build_chunk_mesh(g, cells, halo, kinds());
            CHECK(faces_its_normals(mesh));
            // The faces where contents meet (and skirts).
            const auto [opaque, translucent] = expected(g, cells, halo);
            CHECK(mesh.opaque.size() >= 3 * opaque && mesh.translucent.size() == 3 * translucent);
            meshed += mesh.empty() ? 0u : 1u;
        }
    }
    CHECK(meshed > 0u);
}

TEST_CASE(deep_mesh_packs_cells_and_vertices) {
    std::mt19937_64 rng(45);
    ChunkCells cells;
    cells.key = ChunkKey{3, 1, 2, 30, 0};
    cells.cells = lumpy(kChunkCells, rng, 3);
    const PackedCells packed = PackedCells::pack(cells, kChunkCells);
    CHECK(packed.unpack().cells == cells.cells);
    for (std::uint32_t i = 0; i < kChunkCells; i += 1001) CHECK(packed.at(i) == cells.cells[i]);
    // Ground: rock under, air over, a few runs.
    ChunkCells ground;
    ground.key = cells.key;
    ground.cells.assign(kChunkCells, kAir);
    std::fill(ground.cells.begin(), ground.cells.begin() + 12 * kChunkColumns + 500, kRock);
    const PackedCells layered = PackedCells::pack(ground, kChunkCells);
    CHECK(layered.values.size() == 2u && layered.bytes() < 200u && layered.unpack().cells == ground.cells);
    CHECK_THROWS(packed.at(kChunkCells));
    ChunkCells one;
    one.uniform = kWater;
    const PackedCells uniform = PackedCells::pack(one, 100);
    CHECK(uniform.values.size() == 1u && uniform.unpack().is_uniform() && uniform.unpack().uniform == kWater);
    CHECK_THROWS(PackedCells::pack(cells, 7));
    for (const Vec3& n : random_directions(50, 46)) {
        const ChunkVertex v{{}, ChunkVertex::pack(n, 201)};
        CHECK(v.contents() == 201);
        CHECK((v.normal() - n).length() < 0.005);
        CHECK(v.occlusion() == 0);
        for (int k = 0; k <= kMostSkirtCells; ++k) {
            for (std::uint8_t o = 0; o <= kMostOcclusion; ++o) {
                const ChunkVertex w{{}, ChunkVertex::pack(n / (1.0 + k), 7, o)};
                CHECK(w.occlusion() == o && w.contents() == 7);
                CHECK_NEAR(w.normal().length(), 1.0 / (1.0 + k), 1e-12);
                CHECK((w.normal() * (1.0 + k) - n).length() < 0.005);
            }
        }
    }
    // Along the axes, to the bit.
    for (const Vec3& n : {Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}, Vec3{0, 0, 1}, Vec3{0, 0, -1}}) {
        CHECK((ChunkVertex{{}, ChunkVertex::pack(n, 0)}.normal() - n).length() == 0.0);
    }
}

TEST_CASE(deep_mesh_touches_the_chunks_around) {
    const DeepBall ball({.radius = kEarth, .depth = 45});
    const ChunkKey key = ball.chunk_of(*ball.locate(Vec3{0.3, -0.2, 0.9}.normalized() * kEarth * 0.99));
    const ChunkTopology& topology = chunk_topology(kChunkColumnDepth);
    const std::uint32_t last = (kChunkLayers - 1) * key.columns();
    // By how many of its sides are on the chunk's edge: none, one or two.
    for (std::uint32_t j = 0; j < key.columns(); ++j) {
        const auto sides = std::ranges::count(topology.neighbours[j], -1);
        const std::size_t beside = sides == 0 ? 1u : sides == 1 ? 2u : 4u;
        CHECK(chunks_touching(ball, {key, 5 * key.columns() + j}).size() == beside);
        for (const std::uint32_t local : {j, last + j}) {
            const std::vector<ChunkKey> chunks = chunks_touching(ball, {key, local});
            CHECK(chunks.size() == 2 * beside && chunks.front() == key);
            CHECK(std::set<ChunkKey>(chunks.begin(), chunks.end()).size() == chunks.size());
        }
    }
    // Each corner's column touches back the chunk it is beyond.
    for (int k = 0; k < 4; ++k) {
        const std::optional<ChunkCell> beyond = cell_beyond(ball, key, k);
        CHECK(beyond.has_value());
        if (!beyond) continue;
        const std::vector<ChunkKey> back = chunks_touching(ball, {beyond->key, beyond->local + 5 * key.columns()});
        CHECK(back.size() == 4u && std::ranges::find(back, key) != back.end());
    }
    CHECK_THROWS(cell_beyond(ball, key, 4));
    // Where three chunks meet, at the middle of an octant, there is none.
    const ChunkKey three = ball.chunk_of(*ball.locate(Vec3{1.0, 1.0 + 1e-9, 1.0 + 2e-9}.normalized() * kEarth * 0.99));
    int none = 0;
    for (int k = 0; k < 4; ++k) none += cell_beyond(ball, three, k) ? 0 : 1;
    CHECK(none == 1);
}

TEST_CASE(deep_mesh_occludes_the_corners) {
    // A plain with a block on it: around its foot the ground's corners have
    // one solid cell of the three, or two along its sides' ends; its walls'
    // lower corners have the ground.
    const DeepBall ball({.radius = 1000.0, .depth = 24});
    const ChunkGeometry g = small_chunk(ball, 0);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
    const std::uint32_t ground = 4;
    const auto inside = [&](std::uint32_t j) { return std::ranges::count(topology.neighbours[j], -1) == 0; };
    std::uint32_t block = columns / 2;
    while (!inside(block)) ++block;
    ChunkCells cells{g.key, 0, std::vector<std::uint8_t>(g.cell_count(), kAir)};
    std::fill_n(cells.cells.begin(), std::size_t{ground} * columns, kRock);
    ChunkHalo halo;
    halo.above.assign(columns, kAir);
    halo.below.assign(columns, kRock);
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        for (std::uint32_t l = 0; l < g.layers(); ++l) halo.sides.push_back(l < ground ? kRock : kAir);
    }
    const auto counts = [&](const ChunkMesh& mesh) {
        std::array<int, 4> tops{}, walls{};
        for (const ChunkVertex& v : mesh.vertices) {
            const Vec3 at = mesh.origin + Vec3{v.position[0], v.position[1], v.position[2]};
            ++(dot(v.normal(), at.normalized()) > 0.9 ? tops : walls)[v.occlusion()];
        }
        return std::pair{tops, walls};
    };
    const auto plain = counts(build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0}));
    CHECK(plain.first[0] == static_cast<int>(topology.corner_count) && plain.first[1] + plain.first[2] + plain.first[3] == 0);
    cells.cells[std::size_t{ground} * columns + block] = kRock;
    const ChunkMesh one = build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0});
    const auto [tops, walls] = counts(one);
    // The block's four corners on the ground, and its top's four, open.
    CHECK(tops[1] == 4 && tops[2] == 0 && tops[3] == 0);
    CHECK(tops[0] == static_cast<int>(topology.corner_count));
    // Each wall's two lower corners have the ground under the two cells there.
    CHECK(walls[2] == 8 && walls[0] == 8 && walls[1] + walls[3] == 0);
    CHECK(faces_its_normals(one));
    // A hole of a cell: its floor's corners are closed, the ground around open.
    cells.cells[std::size_t{ground} * columns + block] = kAir;
    cells.cells[std::size_t{ground - 1} * columns + block] = kAir;
    const auto hole = counts(build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = 0}));
    CHECK(hole.first[3] == 4 && hole.first[1] + hole.first[2] == 0);
    // What is beyond the chunk's corner and over its sides counts too.
    cells.cells[std::size_t{ground - 1} * columns + block] = kRock;
    for (std::uint8_t k = 0; k < 4; ++k) {
        ChunkHalo with = halo;
        with.beyond.push_back({k, *cell_beyond(ball, g.key, k), std::vector<std::uint8_t>(g.layers() + 2, kAir)});
        with.beyond.back().contents[ground + 1] = kRock;
        const ChunkMesh mesh = build_chunk_mesh(g, cells, with, kinds(), {.skirt_cells = 0});
        int dark = 0;
        for (const ChunkVertex& v : mesh.vertices) {
            if (v.occlusion() == 0) continue;
            ++dark;
            const Vec3 at = mesh.origin + Vec3{v.position[0], v.position[1], v.position[2]};
            CHECK((at.normalized() - g.quad.at[k]).length() < 1e-6 && v.occlusion() == 1);
        }
        CHECK(dark == 1);
    }
    ChunkHalo wrong = halo;
    wrong.sides_above = {kAir};
    CHECK_THROWS(build_chunk_mesh(g, cells, wrong, kinds()));
    CHECK_THROWS(build_chunk_mesh(g, cells, halo, kinds(), {.skirt_cells = kMostSkirtCells + 1}));
}

TEST_CASE(deep_mesh_occlusion_goes_on_across_chunks) {
    // Chunks next to each other give the corners they share on their edges
    // the same occlusion, with edits about a corner of theirs; and the one
    // only touched there is made again as making it anew gives it.
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    Vec3 dir;
    for (const Vec3& d : random_directions(200, 47)) {
        dir = d;
        if (terrain.elevation(d, 0) > 200.0) break;
    }
    const auto ground_at = [&](const Vec3& d) { return terrain.sea_radius() + terrain.elevation(d, 0); };
    const ChunkGeometry g = ball.geometry(ball.chunk_of(*ball.locate(dir * (ground_at(dir) - 2.0))));
    const ChunkCell beyond = *cell_beyond(ball, g.key, 0);
    std::vector<ChunkKey> keys;
    for (ChunkKey key : chunks_touching(ball, {g.key, 5 * g.key.columns()})) {
        for (const int up : {-1, 0, 1}) {
            ChunkKey other = key;
            other.group = static_cast<std::uint32_t>(static_cast<std::int64_t>(key.group) + up);
            keys.push_back(other);
        }
    }
    CHECK(keys.size() == 12u && std::ranges::find(keys, beyond.key) != keys.end());
    ChunkStore store(terrain, &edits, {.threads = 3, .meshes = true});
    store.request(keys);
    store.wait_idle();
    // A tower and a pit, in the column beyond the corner and in the chunk's.
    const auto edit = [&](const ChunkCell& column, double from, double to, std::uint8_t contents) {
        const int depth = column.key.cell_depth();
        const Vec3 d = path_quad(column.key.base, depth,
                                 (column.key.path << (depth - column.key.quad_depth())) | column.local).middle();
        for (double h = from; h < to; h += 0.5) store.set(*ball.locate(d * (ground_at(d) + h)), contents);
    };
    edit(beyond, 0.0, 12.0, kRock);
    edit({g.key, 0}, -6.0, 1.0, kAir);
    store.wait_idle();
    // By place and normal; the caps alone, as walls in a plane are not quite.
    std::map<std::tuple<long, long, long, bool>, std::pair<ChunkKey, std::uint8_t>> corners;
    int shared = 0, dark = 0;
    for (const ChunkKey& key : keys) {
        const std::shared_ptr<const ChunkMesh> mesh = store.find_mesh(key);
        CHECK(mesh != nullptr);
        if (!mesh) continue;
        const ChunkGeometry its = ball.geometry(key);
        ChunkHalo halo;
        ChunkCells cells = terrain.generate(its, halo);
        edits.apply(cells);
        edits.apply(halo, its);
        ChunkMeshOptions options;
        const std::vector<std::int32_t> under = sheltered_layers(terrain, its, cells, halo);
        options.sheltered = under;
        const ChunkMesh anew = build_chunk_mesh(its, cells, halo, kinds(), options);
        CHECK(mesh->vertices.size() == anew.vertices.size() && mesh->opaque == anew.opaque);
        for (std::size_t i = 0; i < std::min(mesh->vertices.size(), anew.vertices.size()); ++i) {
            CHECK(mesh->vertices[i].packed == anew.vertices[i].packed);
        }
        for (const ChunkVertex& v : mesh->vertices) {
            const Vec3 at = mesh->origin + Vec3{v.position[0], v.position[1], v.position[2]};
            const double up = dot(v.normal(), at.normalized());
            if (std::abs(up) < 0.99 || !is_solid(kinds()[v.contents() >= kShelteredMark ? kRock : v.contents()])) continue;
            const Vec3 from = (at - g.origin) * 20.0;
            const auto [it, added] = corners.try_emplace(
                {std::lround(from.x), std::lround(from.y), std::lround(from.z), up > 0.0}, key, v.occlusion());
            if (added || it->second.first == key) continue;
            ++shared;
            dark += v.occlusion() > 0 ? 1 : 0;
            CHECK(it->second.second == v.occlusion());
        }
    }
    CHECK(shared > 100 && dark > 0);
}

TEST_CASE(chunk_store_meshes_and_meshes_again) {
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    Vec3 dir;
    for (const Vec3& d : random_directions(200, 47)) {
        dir = d;
        if (terrain.elevation(d, 0) > 200.0) break;
    }
    const double ground = terrain.sea_radius() + terrain.elevation(dir, 0);
    const ChunkKey key = ball.chunk_of(*ball.locate(dir * (ground - 2.0)));
    ChunkStore store(terrain, &edits, {.threads = 3, .meshes = true});
    // The chunk and those around it.
    std::vector<ChunkKey> keys{key};
    const ChunkGeometry g = ball.geometry(key);
    for (const auto& [j, e] : chunk_topology(kChunkColumnDepth).borders) {
        const ChunkKey next = cell_across(ball, g, j, e).key;
        if (std::find(keys.begin(), keys.end(), next) == keys.end()) keys.push_back(next);
    }
    store.request(keys);
    store.wait_idle();
    (void)store.take_ready();
    // All at once as one by one, none for a chunk not asked for.
    std::vector<ChunkKey> asked = keys;
    asked.push_back(ball.parent_chunk(ball.parent_chunk(key)));
    const std::vector<std::shared_ptr<const ChunkMesh>> meshes = store.find_meshes(asked);
    CHECK(meshes.size() == asked.size() && meshes.back() == nullptr);
    for (std::size_t i = 0; i + 1 < asked.size(); ++i) CHECK(meshes[i] == store.find_mesh(asked[i]));
    for (const ChunkKey& k : keys) {
        const std::shared_ptr<const ChunkMesh> mesh = store.find_mesh(k);
        CHECK(mesh != nullptr && mesh->key == k);
        if (mesh == nullptr) continue;
        // Its reach and its radii, as its vertices have them.
        double reach = 0.0, lowest = std::numeric_limits<double>::infinity(), highest = 0.0;
        for (const ChunkVertex& v : mesh->vertices) {
            const Vec3 p{v.position[0], v.position[1], v.position[2]};
            reach = std::max(reach, p.length());
            lowest = std::min(lowest, (mesh->origin + p).length());
            highest = std::max(highest, (mesh->origin + p).length());
        }
        CHECK(!mesh->vertices.empty());
        CHECK_NEAR(mesh->reach_m, reach, 1e-9 * reach);
        CHECK(mesh->lowest_m == lowest && mesh->highest_m == highest);
        ChunkHalo halo;
        const ChunkGeometry geometry = ball.geometry(k);
        const ChunkCells cells = terrain.generate(geometry, halo);
        CHECK(mesh->triangle_count() == build_chunk_mesh(geometry, cells, halo, kinds()).triangle_count());
    }
    // Dig the column of the chunk on its edge: it and the one across mesh again.
    const auto [j, e] = chunk_topology(kChunkColumnDepth).borders.front();
    const Vec3 middle = g.columns[j].middle();
    const std::size_t before = store.find_mesh(key)->triangle_count();
    std::set<ChunkKey> changed;
    for (double down = 1.0; down < 6.0; down += 0.9) {
        store.set(*ball.locate(middle * (ground - down)), kAir);
    }
    store.wait_idle();
    for (const ChunkKey& k : store.take_ready()) changed.insert(k);
    CHECK(changed.contains(key));
    CHECK(changed.contains(cell_across(ball, g, j, e).key));
    CHECK(store.find_mesh(key)->triangle_count() != before);
    // As meshing it anew would give it.
    ChunkHalo halo;
    ChunkCells cells = terrain.generate(g, halo);
    edits.apply(cells);
    edits.apply(halo, g);
    CHECK(store.find_mesh(key)->triangle_count() == build_chunk_mesh(g, cells, halo, kinds()).triangle_count());
    const std::shared_ptr<const ChunkCells> held = store.find(key);
    CHECK(held->cells == cells.cells);
}

TEST_CASE(chunk_store_tells_how_far_the_ground_is_over_the_true_one) {
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    const DeepBall& ball = terrain.ball();
    ChunkStore store(terrain, nullptr, {.threads = 3, .meshes = true});
    std::vector<ChunkKey> keys;
    for (const Vec3& dir : random_directions(40, 48)) {
        const double elevation = terrain.elevation(dir, 0);
        if (elevation <= 50.0) continue;  // dry ground
        for (const int level : {0, 6, 10}) {
            const double ground = terrain.sea_radius() + terrain.elevation(dir, level);
            keys.push_back(ball.chunk_of(*ball.locate(dir * ground), level));
        }
    }
    store.request(keys);
    store.wait_idle();
    int over = 0;
    for (const ChunkKey& k : keys) {
        const std::shared_ptr<const ChunkMesh> mesh = store.find_mesh(k);
        CHECK(mesh != nullptr);
        if (mesh == nullptr || mesh->opaque.empty()) continue;
        // The top of a cell is within half a cell of the ground at its middle.
        const double cell = std::ldexp(ball.shell_thickness(), k.level);
        CHECK(std::abs(mesh->ground_over_m) <= 0.5 * cell + 1e-3);
        over += mesh->ground_over_m != 0.0 ? 1 : 0;
    }
    CHECK(over > 0);
}

namespace {

/// Are two meshes the same, to the bit?
bool same_mesh(const ChunkMesh& a, const ChunkMesh& b) {
    if (a.key != b.key || a.vertices.size() != b.vertices.size()) return false;
    for (std::size_t i = 0; i < a.vertices.size(); ++i) {
        if (a.vertices[i].position != b.vertices[i].position || a.vertices[i].packed != b.vertices[i].packed) {
            return false;
        }
    }
    return a.opaque == b.opaque && a.translucent == b.translucent;
}

}  // namespace

TEST_CASE(chunk_store_stays_right_under_edits_from_other_threads) {
    // The chunks held are edited on one thread while another asks for them
    // over and over, and four workers make them again, as the store has room
    // for about half of them: once all is still, every chunk held has the
    // cells and the mesh that making it anew, with every edit in, would give.
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    Vec3 dir;
    for (const Vec3& d : random_directions(200, 53)) {
        dir = d;
        if (terrain.elevation(d, 0) > 200.0) break;
    }
    const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, dir).normalized();
    const Vec3 north = cross(dir, east);
    const auto ground_at = [&](double x, double y) {
        const Vec3 p = (dir + east * (x / kEarth) + north * (y / kEarth)).normalized();
        return p * (terrain.sea_radius() + terrain.elevation(p, 0));
    };

    // The middle chunk of a patch of ground about 120 m across and those
    // across its edges, the most wanted; then the patch's chunks of levels
    // 0 to 2.
    const ChunkKey middle = ball.chunk_of(*ball.locate(ground_at(0.0, 0.0)));
    const ChunkGeometry g = ball.geometry(middle);
    const auto& borders = chunk_topology(kChunkColumnDepth).borders;
    std::vector<ChunkKey> keys{middle};
    const auto add = [&](const ChunkKey& key) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
    };
    for (const auto& [j, e] : borders) add(cell_across(ball, g, j, e).key);
    const std::size_t near = keys.size();
    for (double x = -60.0; x <= 60.0; x += 40.0) {
        for (double y = -60.0; y <= 60.0; y += 40.0) {
            const DeepCellId id = *ball.locate(ground_at(x, y));
            for (int level = 0; level <= 2; ++level) add(ball.chunk_of(id, level));
        }
    }

    // The cells to edit: in the columns on the middle chunk's edge, whose
    // neighbours' halos hold them, and anywhere in the patch near the ground.
    std::mt19937_64 rng(59);
    std::uniform_real_distribution<double> across(-60.0, 60.0);
    std::uniform_real_distribution<double> down(-3.0, 8.0);
    std::vector<std::pair<DeepCellId, std::uint8_t>> plan;
    for (int i = 0; i < 400; ++i) {
        Vec3 at;
        if (i % 2 == 0) {
            const Vec3 c = g.columns[borders[rng() % borders.size()].first].middle();
            at = c * (terrain.sea_radius() + terrain.elevation(c, 0));
        } else {
            at = ground_at(across(rng), across(rng));
        }
        at = at.normalized() * (at.length() - down(rng));
        plan.emplace_back(*ball.locate(at), rng() % 3 == 0 ? kRock : kAir);
    }

    // Room for the chunks near the middle and about half of the others, as
    // they are before the edits.
    std::size_t room = 0;
    {
        ChunkStore probe(terrain, nullptr, {.threads = 4, .meshes = true});
        probe.request(keys);
        probe.wait_idle();
        room = probe.held_bytes() * (near + (keys.size() - near) / 2) / keys.size();
    }
    ChunkStore store(terrain, &edits, {.threads = 4, .capacity_bytes = room, .meshes = true});
    store.request(keys);
    store.wait_idle();
    (void)store.take_ready();

    std::atomic<bool> editing{true};
    std::thread editor([&] {
        for (const auto& [id, contents] : plan) {
            store.set(id, contents);
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
        editing = false;
    });
    std::thread asker([&] {
        std::size_t round = 0;
        while (editing) {
            // In another order each time, or the far ones first: chunks
            // dropped for room, and made again while they are edited.
            std::vector<ChunkKey> some = keys;
            if (round % 2 == 1) std::reverse(some.begin(), some.end());
            store.request(some);
            for (const ChunkKey& key : store.take_ready()) {
                const ChunkStore::Cells cells = store.find(key);
                CHECK(cells == nullptr || cells->key == key);
                const std::shared_ptr<const ChunkMesh> mesh = store.find_mesh(key);
                CHECK(mesh == nullptr || mesh->key == key);
            }
            (void)store.pending();
            ++round;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });
    editor.join();
    asker.join();

    store.request(keys);
    store.wait_idle();
    CHECK(store.pending() == 0u);
    std::size_t checked = 0;
    for (const ChunkKey& key : keys) {
        const ChunkStore::Cells held = store.find(key);
        if (held == nullptr) continue;
        const ChunkGeometry geometry = ball.geometry(key);
        ChunkHalo halo;
        ChunkCells cells = terrain.generate(geometry, halo);
        edits.apply(cells);
        edits.apply(halo, geometry);
        CHECK(held->uniform == cells.uniform && held->cells == cells.cells);
        const std::shared_ptr<const ChunkMesh> mesh = store.find_mesh(key);
        const auto under = sheltered_layers(terrain, geometry, cells, halo);
        CHECK(mesh != nullptr && same_mesh(*mesh, build_chunk_mesh(geometry, cells, halo, kinds(), {.sheltered = under})));
        ++checked;
    }
    // All it holds were checked: some of those asked for, not all, as the
    // edits make the chunks larger, and each one made pushes the others
    // back.
    CHECK(checked >= 1 && checked == store.held());
}
