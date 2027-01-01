// Tests of the edits of a deep terrain: kept where they differ from it,
// worked out level by level, saved and read back; and of the chunks of a
// store, generated on threads with the edits in.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr double kEarth = 6.371e6;  // m
constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
constexpr auto kRock = static_cast<std::uint8_t>(DeepMaterial::Rock);

const DeepTerrain& earth() {
    static const DeepTerrain terrain(DeepBall({.radius = kEarth + 20'000.0, .depth = 45}), DeepTerrainParams{});
    return terrain;
}

/// A direction over land.
Vec3 land() {
    for (const Vec3& dir : random_directions(200, 21)) {
        if (earth().elevation(dir, 0) > 200.0) return dir;
    }
    return {1.0, 0.0, 0.0};
}

/// A directory of its own, removed at the end.
struct TemporaryDirectory {
    std::filesystem::path path;

    explicit TemporaryDirectory(const char* name) {
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               (std::string("sphorex_") + name + "_" + std::to_string(random()) + std::to_string(random()));
    }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

/// The cells of the ball in a box `size` metres wide, `depth` under the
/// ground at `dir`, in some order.
std::vector<DeepCellId> box(const Vec3& dir, double depth, double size) {
    const DeepTerrain& terrain = earth();
    const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, dir).normalized();
    const Vec3 north = cross(dir, east);
    const Vec3 centre = dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - depth);
    std::set<DeepCellId> cells;
    for (double x = -size / 2; x < size / 2; x += 0.3) {
        for (double y = -size / 2; y < size / 2; y += 0.3) {
            for (double z = -size / 2; z < size / 2; z += 0.3) {
                cells.insert(*terrain.ball().locate(centre + east * x + north * y + dir * z));
            }
        }
    }
    return {cells.begin(), cells.end()};
}

/// What a cell of a level holds by the rule of the levels, from its children.
std::uint8_t by_the_rule(const DeepEdits& edits, const ChunkCell& cell) {
    const DeepTerrain& terrain = edits.terrain();
    std::array<int, 256> with{};
    std::array<int, 256> without{};
    for (const ChunkCell& child : terrain.ball().child_cells(cell)) {
        ++with[edits.contents(child)];
        ++without[static_cast<std::uint8_t>(terrain.material(child))];
    }
    const auto most = [](const std::array<int, 256>& counts) {
        std::size_t best = 0;
        for (std::size_t c = 0; c < counts.size(); ++c) {
            if (counts[c] >= counts[best]) best = c;
        }
        return static_cast<std::uint8_t>(best);
    };
    return most(with) == most(without) ? static_cast<std::uint8_t>(terrain.material(cell)) : most(with);
}

}  // namespace

TEST_CASE(deep_edits_keep_what_differs) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    const Vec3 dir = land();
    const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 10.0));
    const ChunkCell cell = ball.cell_of(id);
    CHECK(edits.contents(cell) == kRock);
    CHECK(edits.set(id, kRock).empty());  // as it was
    CHECK(edits.edit_count() == 0 && !edits.touches(cell.key));

    const std::vector<CellChange> changes = edits.set(id, kAir);
    CHECK(changes.size() == 1u);  // one cell of air is not seen from a level up
    CHECK(changes.front() == (CellChange{cell, kAir}));
    CHECK(edits.contents(cell) == kAir && edits.edit(id) == kAir);
    CHECK(edits.edit_count() == 1);
    for (int level = 0; level <= kMaxChunkLevel; ++level) CHECK(edits.touches(ball.chunk_of(id, level)));
    // Back as the terrain has it: nothing kept.
    CHECK(edits.set(id, kRock).size() == 1u);
    CHECK(edits.edit_count() == 0 && !edits.edit(id));
    for (int level = 0; level <= kMaxChunkLevel; ++level) CHECK(!edits.touches(ball.chunk_of(id, level)));
    CHECK_THROWS(edits.set({0, 0, 0, 3}, kAir));
}

TEST_CASE(deep_edits_work_out_the_levels) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    // A hollow 7 m wide, 20 m under the ground, where it is all rock (no
    // cave crosses it).
    Vec3 dir;
    std::vector<DeepCellId> cells;
    for (const Vec3& at : random_directions(200, 21)) {
        if (terrain.elevation(at, 0) <= 200.0) continue;
        dir = at;
        cells = box(dir, 20.0, 7.0);
        if (std::ranges::all_of(cells, [&](const DeepCellId& id) { return edits.contents(ball.cell_of(id)) == kRock; })) {
            break;
        }
    }
    std::set<ChunkCell> changed;
    for (const DeepCellId& id : cells) {
        for (const CellChange& change : edits.set(id, kAir)) {
            CHECK(edits.contents(change.cell) == change.contents);
            changed.insert(change.cell);
        }
    }
    CHECK(edits.edit_count() == cells.size());
    const Vec3 middle = dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 20.0);
    const DeepCellId inside = *ball.locate(middle);
    // Seen with cells of 2 and 4 m, not with cells of 16 m.
    CHECK(edits.contents(ball.cell_of(inside, 1)) == kAir);
    CHECK(edits.contents(ball.cell_of(inside, 2)) == kAir);
    CHECK(edits.contents(ball.cell_of(inside, 4)) == kRock);
    // Every cell over those edited holds what the rule gives it.
    std::set<ChunkCell> checked;
    for (const DeepCellId& id : cells) {
        for (int level = 1; level <= 6; ++level) {
            const ChunkCell cell = ball.cell_of(id, level);
            if (!checked.insert(cell).second) continue;
            CHECK(edits.contents(cell) == by_the_rule(edits, cell));
            CHECK(changed.contains(cell) == (edits.contents(cell) != static_cast<std::uint8_t>(terrain.material(cell))));
        }
    }
    // Away from them, the terrain.
    const DeepCellId away = *ball.locate(middle + cross(dir, Vec3{0.0, 0.0, 1.0}).normalized() * 30.0);
    for (int level = 0; level <= 3; ++level) {
        const ChunkCell cell = ball.cell_of(away, level);
        CHECK(edits.contents(cell) == static_cast<std::uint8_t>(terrain.material(cell)));
    }
    // Filled back in, the levels are the terrain again.
    for (const DeepCellId& id : cells) edits.set(id, kRock);
    CHECK(edits.edit_count() == 0);
    for (const ChunkCell& cell : changed) {
        CHECK(edits.contents(cell) == static_cast<std::uint8_t>(terrain.material(cell)));
    }
}

TEST_CASE(deep_edits_set_together_are_as_one_by_one) {
    const std::vector<DeepCellId> cells = box(land(), 1.0, 5.0);
    DeepEdits together(earth()), alone(earth());
    // Dug, with some of it filled again: the same at every level.
    for (const bool dug : {true, false}) {
        std::vector<CellEdit> edits;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (dug) {
                edits.push_back({cells[i], kAir});
            } else if (i % 3 != 0) {
                edits.push_back({cells[i], kRock});
            }
        }
        const std::vector<CellChange> changes = together.set(edits);
        CHECK(!changes.empty() && together.set(edits).empty());
        std::set<ChunkCell> over;
        for (const CellChange& change : changes) over.insert(change.cell);
        CHECK(over.size() == changes.size());  // each one once
        for (const CellEdit& e : edits) {
            for (const CellChange& change : alone.set(e.id, e.contents)) over.insert(change.cell);
        }
        CHECK(together.edit_count() == alone.edit_count());
        for (const ChunkCell& cell : over) {
            CHECK(together.contents(cell) == alone.contents(cell));
        }
    }
    // One that cannot be: none is set.
    const std::size_t before = together.edit_count();
    std::vector<CellEdit> wrong{{cells.front(), kAir}, {{}, kRock}};
    wrong.back().id.depth = 200;
    CHECK_THROWS(together.set(wrong));
    CHECK(together.edit_count() == before);
}

TEST_CASE(deep_edits_make_chunks_mixed) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    const Vec3 dir = land();
    // A chunk well under the ground is all rock...
    const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 400.0));
    const ChunkClassifier classify = edits.classifier();
    for (int level = 0; level <= 2; ++level) {
        CHECK(classify(ball.bounds(ball.chunk_of(id, level))) == ChunkFill::Uniform);
    }
    // ...until a cell in it is dug, at every level over it.
    edits.set(id, kAir);
    for (int level = 0; level <= kMaxChunkLevel; ++level) {
        CHECK(classify(ball.bounds(ball.chunk_of(id, level))) == ChunkFill::Mixed);
    }
    ChunkCells cells = terrain.generate(ball.geometry(ball.chunk_of(id)));
    CHECK(cells.is_uniform() && cells.uniform == kRock);
    edits.apply(cells);
    CHECK(!cells.is_uniform() && cells.at(ball.local_index(id)) == kAir);
    std::size_t air = 0;
    for (const std::uint8_t c : cells.cells) {
        if (c == kAir) ++air;
    }
    CHECK(air == 1u);
    // Coarser, the chunk is still all rock.
    ChunkCells coarse = terrain.generate(ball.geometry(ball.chunk_of(id, 1)));
    edits.apply(coarse);
    CHECK(coarse.is_uniform() && coarse.uniform == kRock);
}

TEST_CASE(deep_edits_are_saved_and_read_back) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const TemporaryDirectory directory("deep_edits");
    const Vec3 dir = land();
    const std::vector<DeepCellId> cells = box(dir, 15.0, 5.0);
    std::set<ChunkCell> changed;
    {
        DeepEdits edits(terrain, directory.path);
        for (const DeepCellId& id : cells) {
            for (const CellChange& change : edits.set(id, kAir)) changed.insert(change.cell);
        }
        CHECK(edits.unsaved() > 0);
        edits.save();
        CHECK(edits.unsaved() == 0);
    }
    {
        // Read back as they were, at every level.
        DeepEdits edits(terrain, directory.path);
        const DeepCellId some = cells[cells.size() / 2];
        CHECK(edits.touches(ball.chunk_of(some, 9)));
        for (const ChunkCell& cell : changed) CHECK(edits.contents(cell) != static_cast<std::uint8_t>(terrain.material(cell)));
        for (const DeepCellId& id : cells) CHECK(edits.edit(id) == kAir);
        // Undone and saved, nothing is left.
        for (const DeepCellId& id : cells) edits.set(id, kRock);
        edits.save();
    }
    std::size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory.path)) {
        if (entry.path().extension() == ".edits") ++files;
    }
    CHECK(files == 0u);
    {
        DeepEdits edits(terrain, directory.path);
        for (const DeepCellId& id : cells) CHECK(!edits.edit(id));
        CHECK(!edits.touches(ball.chunk_of(cells.front(), 5)));
    }
    // Without edits, it is taken for another ball or terrain...
    const DeepTerrain other(DeepBall({.radius = kEarth + 20'000.0, .depth = 44}), DeepTerrainParams{});
    { DeepEdits taken(other, directory.path); }
    DeepTerrainParams lower = terrain.params();
    lower.sea_level_m = -50.0;
    const DeepTerrain under_another_sea(terrain.ball(), lower);
    {
        DeepEdits edits(under_another_sea, directory.path);
        edits.set(cells.front(), kAir);
        edits.save();
    }
    // ...but not with them.
    CHECK_THROWS(DeepEdits(terrain, directory.path));
    CHECK_THROWS(DeepEdits(other, directory.path));
    { DeepEdits again(under_another_sea, directory.path); }
}

TEST_CASE(deep_edits_are_of_one_surface_however_long_its_name) {
    struct Named final : DeepSurface {
        explicit Named(std::string n) : name_(std::move(n)) {}
        GroundLayers layers(const Vec3&, double, const Vec3&) const override { return {}; }
        double max_under_m() const override { return 0.0; }
        std::string name() const override { return name_; }
        std::string name_;
    };
    const std::string most(1'000, 'a');
    const DeepTerrain one(earth().ball(), earth().params(), std::make_shared<const Named>(most + "1"));
    const DeepTerrain other(earth().ball(), earth().params(), std::make_shared<const Named>(most + "2"));
    const TemporaryDirectory directory("surface");
    const DeepCellId cell = box(land(), 3.0, 0.5).front();
    constexpr auto kOwn = static_cast<std::uint8_t>(own_material(7));
    {
        DeepEdits edits(one, directory.path);
        CHECK(!edits.set(cell, kOwn).empty());
        edits.save();
    }
    CHECK_THROWS(DeepEdits(other, directory.path));
    // Back as it was, a material of one's own.
    DeepEdits again(one, directory.path);
    CHECK(again.edit(cell) == kOwn);
    std::ifstream in(directory.path / "ball.info");
    const std::string info{std::istreambuf_iterator<char>(in), {}};
    CHECK(info.find("\nsurface " + most + "1\nwaters none\ncaves ") != std::string::npos);
}

TEST_CASE(deep_edits_of_the_triangular_cells_are_refused) {
    // Their cells' names are other cells' now. A folder without any is taken.
    const DeepTerrain& terrain = earth();
    const TemporaryDirectory directory("deep_edits_old");
    const DeepCellId id = box(land(), 3.0, 0.5).front();
    {
        DeepEdits edits(terrain, directory.path);
        edits.set(id, kAir);
        edits.save();
    }
    std::string info;
    {
        std::ifstream in(directory.path / "ball.info", std::ios::binary);
        info.assign(std::istreambuf_iterator<char>(in), {});
    }
    const std::size_t version = info.find('2');
    CHECK(version != std::string::npos && version < info.find('\n'));
    info[version] = '1';
    std::ofstream(directory.path / "ball.info", std::ios::binary | std::ios::trunc) << info;
    CHECK_THROWS(DeepEdits(terrain, directory.path));
    for (const auto& entry : std::filesystem::directory_iterator(directory.path)) {
        if (entry.path().extension() == ".edits") std::filesystem::remove(entry.path());
    }
    CHECK(!DeepEdits(terrain, directory.path).edit(id));
}

TEST_CASE(deep_edits_go_in_the_halo) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    constexpr auto kBark = static_cast<std::uint8_t>(DeepMaterial::Bark);
    const Vec3 dir = land();
    const ChunkKey key = ball.chunk_of(*ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 5.0)));
    const ChunkGeometry g = ball.geometry(key);
    ChunkHalo halo;
    (void)terrain.generate(g, halo);
    std::vector<std::size_t> set;
    for (std::size_t i = 0; i < halo.across.size(); i += 17) {
        const std::uint32_t l = static_cast<std::uint32_t>(i) % g.layers();
        const ChunkCell across{halo.across[i].key, halo.across[i].local + l * halo.across[i].key.columns()};
        edits.set(ball.first_cell(across), kBark);
        set.push_back(i * g.layers() + l);
    }
    ChunkHalo expected = halo;
    for (const std::size_t k : set) expected.sides[k] = kBark;
    edits.apply(halo, g);
    CHECK(halo.sides == expected.sides && halo.above == expected.above && halo.below == expected.below);
    // Over and under those across, and beyond the corners.
    const std::uint32_t last = (kChunkLayers - 1) * key.columns();
    const auto put = [&](ChunkCell cell, int groups, std::uint32_t local) {
        cell.key.group = static_cast<std::uint32_t>(static_cast<std::int64_t>(cell.key.group) + groups);
        cell.local += local;
        edits.set(ball.first_cell(cell), kBark);
    };
    put(halo.across[3], 1, 0);
    put(halo.across[8], -1, last);
    expected.sides_above[3] = expected.sides_below[8] = kBark;
    for (std::size_t i = 0; i < halo.beyond.size(); ++i) {
        const std::size_t at = i == 0 ? 0 : i == 1 ? g.layers() + 1 : i;
        put(halo.beyond[i].cell, i == 0 ? -1 : i == 1 ? 1 : 0,
            i == 0 ? last : i == 1 ? 0 : static_cast<std::uint32_t>(i - 1) * key.columns());
        expected.beyond[i].contents[at] = kBark;
    }
    edits.apply(halo, g);
    CHECK(halo.sides_above == expected.sides_above && halo.sides_below == expected.sides_below);
    CHECK(halo.beyond == expected.beyond);
}

TEST_CASE(deep_edits_refuse_a_broken_file) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const TemporaryDirectory directory("deep_edits_broken");
    const DeepCellId id = *ball.locate(land() * (terrain.sea_radius() - 2000.0));
    {
        DeepEdits edits(terrain, directory.path);
        edits.set(id, kAir);
        edits.save();
    }
    for (const auto& entry : std::filesystem::directory_iterator(directory.path)) {
        if (entry.path().extension() != ".edits") continue;
        std::ofstream(entry.path(), std::ios::binary | std::ios::app) << 'x';  // one byte too many
    }
    DeepEdits edits(terrain, directory.path);
    CHECK_THROWS(edits.contents(ball.cell_of(id)));
}

TEST_CASE(chunk_store_generates_what_is_asked) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    const Vec3 dir = land();
    const DeepCellId dug = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 3.0));
    edits.set(dug, kAir);
    // The chunks along the ground near it, of three levels.
    std::vector<ChunkKey> keys;
    const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, dir).normalized();
    for (int level = 0; level <= 2; ++level) {
        for (double x = 0.0; x < 2000.0; x += 150.0) {
            const Vec3 p = (dir + east * (x / kEarth)).normalized();
            const ChunkKey key =
                ball.chunk_of(*ball.locate(p * (terrain.sea_radius() + terrain.elevation(p, 0))), level);
            if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
        }
    }
    if (std::find(keys.begin(), keys.end(), ball.chunk_of(dug)) == keys.end()) keys.push_back(ball.chunk_of(dug));
    ChunkStore store(terrain, &edits, {.threads = 4});
    CHECK(store.threads() == 4u);
    store.request(keys);
    store.wait_idle();
    CHECK(store.pending() == 0u && store.held() == keys.size());
    const std::vector<ChunkKey> ready = store.take_ready();
    CHECK(std::set<ChunkKey>(ready.begin(), ready.end()) == std::set<ChunkKey>(keys.begin(), keys.end()));
    CHECK(store.take_ready().empty());
    for (const ChunkKey& key : keys) {
        ChunkCells expected = terrain.generate(ball.geometry(key));
        edits.apply(expected);
        const ChunkStore::Cells cells = store.find(key);
        CHECK(cells != nullptr && cells->key == key);
        CHECK(cells->uniform == expected.uniform && cells->cells == expected.cells);
    }
    CHECK(store.find(ball.chunk_of(dug))->at(ball.local_index(dug)) == kAir);

    // An edit changes the chunks held at once, as a new copy.
    const ChunkStore::Cells before = store.find(ball.chunk_of(dug));
    const DeepCellId next = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 5.0));
    const std::vector<CellChange> changes = store.set(next, kAir);
    CHECK(!changes.empty());
    const std::vector<ChunkKey> changed = store.take_ready();
    CHECK(std::find(changed.begin(), changed.end(), ball.chunk_of(next)) != changed.end());
    CHECK(store.find(ball.chunk_of(next))->at(ball.local_index(next)) == kAir);
    CHECK(before->at(ball.local_index(next)) == kRock || ball.chunk_of(next) != ball.chunk_of(dug));
    CHECK(edits.edit(next) == kAir);
    // And set back.
    CHECK(!store.set(next, kRock).empty());
    store.wait_idle();
    CHECK(store.find(ball.chunk_of(next))->at(ball.local_index(next)) == kRock);
    CHECK(store.find_cell(ball.cell_of(next)) == kRock);

    // Without edits it cannot edit, and a bad chunk is refused.
    ChunkStore plain(terrain, nullptr, {.threads = 1});
    CHECK_THROWS(plain.set(next, kAir));
    CHECK_THROWS(plain.request(std::vector<ChunkKey>{ChunkKey{0, 0, 48, 45, 0}}));
}

TEST_CASE(chunk_store_is_edited_while_it_is_read_and_made) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const Vec3 dir = land();
    // Dug a part at a time on a thread of its own, some of it filled again,
    // while its chunks are made, dropped, made again and read.
    const std::vector<DeepCellId> cells = box(dir, 1.0, 8.0);
    std::vector<ChunkKey> keys;
    for (const DeepCellId& id : cells) {
        for (int level = 0; level <= 2; ++level) {
            const ChunkKey key = ball.chunk_of(id, level);
            if (std::ranges::find(keys, key) == keys.end()) keys.push_back(key);
        }
    }
    const auto dig = [&](ChunkStore& store) {
        for (std::size_t i = 0; i < cells.size(); i += 40) {
            std::vector<CellEdit> edits;
            for (std::size_t k = i; k < std::min(cells.size(), i + 60); ++k) edits.push_back({cells[k], k % 7 == 0 ? kRock : kAir});
            store.set(edits);
        }
    };
    DeepEdits edits(terrain), alone(terrain);
    ChunkStore store(terrain, &edits, {.threads = 3, .meshes = true});
    ChunkStore calm(terrain, &alone, {.threads = 3, .meshes = true});
    std::atomic<bool> done{false};
    std::thread digger([&] {
        dig(store);
        done = true;
    });
    for (std::size_t round = 0; !done || round < 3; ++round) {
        store.renew();
        store.request(keys);
        for (const DeepCellId& id : cells) {
            const auto held = store.find_cell(ball.cell_of(id));
            CHECK(!held || *held == kAir || *held == kRock);
            (void)edits.contents(ball.cell_of(id));
        }
        (void)store.take_ready();
    }
    digger.join();
    store.wait_idle();
    dig(calm);
    calm.request(keys);
    calm.wait_idle();
    CHECK(edits.edit_count() == alone.edit_count() && edits.edit_count() > 0);
    for (const ChunkKey& key : keys) {
        const ChunkStore::Cells mine = store.find(key), its = calm.find(key);
        CHECK(mine != nullptr && its != nullptr && mine->uniform == its->uniform && mine->cells == its->cells);
        const auto mesh = store.find_mesh(key), other = calm.find_mesh(key);
        CHECK(mesh != nullptr && other != nullptr && mesh->opaque == other->opaque);
    }
}

TEST_CASE(chunk_store_keeps_what_it_has_room_for) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const Vec3 dir = land();
    std::vector<ChunkKey> keys;
    const Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, dir).normalized();
    for (double x = 0.0; keys.size() < 12; x += 170.0) {
        const Vec3 p = (dir + east * (x / kEarth)).normalized();
        const ChunkKey key = ball.chunk_of(*ball.locate(p * (terrain.sea_radius() + terrain.elevation(p, 0))));
        const ChunkCells cells = terrain.generate(ball.geometry(key));
        if (!cells.is_uniform() && std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
    }
    // Room for 4 of them, packed.
    std::size_t room = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        room += PackedCells::pack(terrain.generate(ball.geometry(keys[i])), ball.cell_count(keys[i])).bytes();
    }
    ChunkStore store(terrain, nullptr, {.threads = 2, .capacity_bytes = room});
    store.request(keys);
    store.wait_idle();
    CHECK(store.held() >= 1u && store.held() < keys.size() && store.held_bytes() <= room);
    // With no room, it keeps the most recently wanted only.
    ChunkStore tight(terrain, nullptr, {.threads = 2, .capacity_bytes = 1});
    tight.request(keys);
    tight.wait_idle();
    CHECK(tight.held() == 1u);
    // Asked again for the first ones, it has them, or makes them again.
    const std::vector<ChunkKey> first(keys.begin(), keys.begin() + 3);
    (void)store.take_ready();
    store.request(first);
    store.wait_idle();
    for (const ChunkKey& key : first) CHECK(store.find(key) != nullptr);
    // A request in place of another drops what was not started.
    store.request(keys);
    store.request(std::vector<ChunkKey>{});
    store.wait_idle();
    CHECK(store.pending() == 0u);
}

TEST_CASE(chunk_store_makes_again_what_is_edited_after_it_was_dropped) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const Vec3 dir = land();
    const DeepCellId cell = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 3.0));
    const ChunkKey dug = ball.chunk_of(cell);
    ChunkKey over = dug;
    ++over.group;
    for (const bool meshes : {false, true}) {
        DeepEdits edits(terrain);
        // Room for the last one made alone: the one to dig is dropped, though
        // it was told of, and who draws it has it.
        ChunkStore store(terrain, &edits, {.threads = 1, .capacity_bytes = 1, .meshes = meshes});
        store.request(std::vector<ChunkKey>{dug, over});
        store.wait_idle();
        CHECK(store.take_ready().size() == 2u);
        CHECK(store.find(dug) == nullptr);
        CHECK(!store.set(cell, kAir).empty());
        store.wait_idle();
        const std::vector<ChunkKey> ready = store.take_ready();
        CHECK(std::ranges::find(ready, dug) != ready.end());
        // One nobody wants is not made.
        store.request(std::vector<ChunkKey>{over});
        store.wait_idle();
        (void)store.take_ready();
        CHECK(!store.set(cell, kRock).empty());
        store.wait_idle();
        const std::vector<ChunkKey> after = store.take_ready();
        CHECK(std::ranges::find(after, dug) == after.end());
    }
}
