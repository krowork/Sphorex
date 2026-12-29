// Tests of the edits of a deep terrain: kept where they differ from it,
// worked out level by level, saved and read back; and of the chunks of a
// store, generated on threads with the edits in.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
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
    // Dug, with some of it filled again with slopes: the same at every level.
    for (const bool dug : {true, false}) {
        std::vector<CellEdit> edits;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (dug) {
                edits.push_back({cells[i], kAir, CellShape::Normal});
            } else if (i % 3 != 0) {
                edits.push_back({cells[i], kRock, i % 2 == 0 ? CellShape::TopA : CellShape::Normal});
            }
        }
        const std::vector<CellChange> changes = together.set(edits);
        CHECK(!changes.empty() && together.set(edits).empty());
        std::set<ChunkCell> over;
        for (const CellChange& change : changes) over.insert(change.cell);
        CHECK(over.size() == changes.size());  // each one once
        for (const CellEdit& e : edits) {
            for (const CellChange& change : alone.set(e.id, e.contents, e.shape)) over.insert(change.cell);
        }
        CHECK(together.edit_count() == alone.edit_count());
        for (const ChunkCell& cell : over) {
            CHECK(together.fill(cell) == alone.fill(cell));
            CHECK(together.contents(cell) == alone.contents(cell) && together.shape(cell) == alone.shape(cell));
        }
    }
    // One that cannot be: none is set.
    const std::size_t before = together.edit_count();
    std::vector<CellEdit> wrong{{cells.front(), kAir, CellShape::Normal}, {{}, kRock, CellShape::Normal}};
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

TEST_CASE(deep_edits_set_shapes) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    const Vec3 dir = land();
    // A cell of rock under the ground, Normal: a slope in it is an edit of
    // its own, a level up nothing.
    const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 10.0));
    const ChunkCell cell = ball.cell_of(id);
    CHECK(edits.shape(cell) == CellShape::Normal);
    const std::vector<CellChange> changes = edits.set(id, kRock, CellShape::TopBC);
    CHECK(changes.size() == 1u && changes.front() == (CellChange{cell, kRock, CellShape::TopBC}));
    CHECK(edits.contents(cell) == kRock && edits.shape(cell) == CellShape::TopBC);
    CHECK(edits.edit(id) == kRock && edits.edit_shape(id) == CellShape::TopBC);
    CHECK(edits.edit_count() == 1 && edits.set(id, kRock, CellShape::TopBC).empty());
    // Applied to its chunk.
    ChunkCells cells = terrain.generate(ball.geometry(cell.key));
    edits.apply(cells);
    CHECK(cells.shape_at(cell.local) == CellShape::TopBC && cells.at(cell.local) == kRock);
    // Normal again, as the terrain has it: nothing kept.
    CHECK(edits.set(id, kRock).size() == 1u);
    CHECK(edits.edit_count() == 0 && !edits.edit_shape(id));
    // Air and water have none.
    CHECK(edits.set(id, kAir, CellShape::TopA).front().shape == CellShape::Normal);
    CHECK(edits.shape(cell) == CellShape::Normal);
    edits.set(id, kRock);
    CHECK_THROWS(edits.set(id, kRock, static_cast<CellShape>(kCellShapesWithWet)));

    // A slope of the terrain: rock put in it fills it.
    const ChunkKey key = ball.chunk_of(*ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0))));
    const ChunkCells ground = terrain.generate(ball.geometry(key));
    std::uint32_t sloped = 0;
    while (sloped < ground.shapes.size() && ground.shapes[sloped] == CellShape::Normal) ++sloped;
    CHECK(sloped < ground.shapes.size());
    if (sloped == ground.shapes.size()) return;
    const ChunkCell slope{key, sloped};
    const DeepCellId slope_id = ball.first_cell(slope);
    const CellShape was = ground.shapes[sloped];
    CHECK(edits.shape(slope) == was);
    CHECK(edits.set(slope_id, ground.at(sloped)).size() >= 1u);
    CHECK(edits.shape(slope) == CellShape::Normal && edits.edit_shape(slope_id) == CellShape::Normal);
    CHECK(edits.set(slope_id, ground.at(sloped), was).size() >= 1u);
    CHECK(!edits.edit(slope_id));
}

TEST_CASE(deep_edits_keep_shapes_on_disk) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const TemporaryDirectory directory("deep_edits_shapes");
    const Vec3 dir = land();
    const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 10.0));
    {
        DeepEdits edits(terrain, directory.path);
        edits.set(id, kRock, CellShape::BottomCA);
        edits.save();
    }
    {
        DeepEdits edits(terrain, directory.path);
        CHECK(edits.edit_shape(id) == CellShape::BottomCA && edits.shape(ball.cell_of(id)) == CellShape::BottomCA);
    }
    // A file of the first version, without shapes: its cells are Normal.
    const ChunkCell cell = ball.cell_of(id);
    std::filesystem::path file;
    for (const auto& entry : std::filesystem::directory_iterator(directory.path)) {
        if (entry.path().extension() == ".edits" && entry.path().filename().string().starts_with("l00")) {
            file = entry.path();
        }
    }
    CHECK(!file.empty());
    std::string data;
    const auto put = [&](std::uint64_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) data.push_back(static_cast<char>((value >> (8 * i)) & 0xFFu));
    };
    data = "SPXEDITS";
    put(1, 4);
    put(cell.key.path, 8);
    put(cell.key.group, 4);
    put(cell.key.base, 1);
    put(cell.key.depth, 1);
    put(cell.key.level, 1);
    put(0, 1);
    put(1, 4);
    put(cell.local, 4);
    put(kAir, 1);
    std::ofstream(file, std::ios::binary | std::ios::trunc) << data;
    DeepEdits old(terrain, directory.path);
    CHECK(old.edit(id) == kAir && old.edit_shape(id) == CellShape::Normal);
    // A shape that is none is refused.
    data.back() = static_cast<char>(kRock);
    data.replace(8, 1, 1, static_cast<char>(2));
    data.push_back(static_cast<char>(kCellShapesWithWet));
    std::ofstream(file, std::ios::binary | std::ios::trunc) << data;
    DeepEdits broken(terrain, directory.path);
    CHECK_THROWS(broken.contents(cell));
}

TEST_CASE(deep_edits_hold_two_materials_in_a_cell) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    const TemporaryDirectory directory("deep_edits_two");
    constexpr auto kBark = static_cast<std::uint8_t>(DeepMaterial::Bark);
    const Vec3 dir = land();
    const DeepCellId id = *ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 10.0));
    const ChunkCell cell = ball.cell_of(id);
    {
        DeepEdits edits(terrain, directory.path);
        const auto changes = edits.set(id, kRock, CellShape::TopA, kBark);
        CHECK(!changes.empty() && (changes.front().fill() == CellFill{kRock, CellShape::TopA, kBark}));
        CHECK(edits.set(id, kRock, CellShape::TopA, kBark).empty());
        CHECK((edits.fill(cell) == CellFill{kRock, CellShape::TopA, kBark}));
        ChunkCells cells = terrain.generate(ball.geometry(cell.key));
        edits.apply(cells);
        CHECK((cells.fill_at(cell.local) == CellFill{kRock, CellShape::TopA, kBark}));
        edits.save();
    }
    DeepEdits edits(terrain, directory.path);
    CHECK((edits.fill(cell) == CellFill{kRock, CellShape::TopA, kBark}));
    // Those that say the same are one.
    edits.set(id, kRock, CellShape::TopA, kRock);
    CHECK(edits.fill(cell) == CellFill{kRock} && edits.edit_count() == 0);
    edits.set(id, kRock, CellShape::Normal, kBark);
    CHECK(edits.fill(cell) == CellFill{kRock});
    edits.set(id, kRock, CellShape::WetTopA, kBark);
    CHECK((edits.fill(cell) == CellFill{kRock, CellShape::TopA, kBark}));
    // The rock dug: the bark stays, in its shape.
    edits.set(id, kAir, CellShape::TopA, kBark);
    CHECK((edits.fill(cell) == CellFill{kBark, CellShape::BottomBC, kAir}));
    edits.set(id, kAir, CellShape::BottomBC, kAir);
    CHECK(edits.fill(cell) == CellFill{kAir});
    // Around another chunk: what each cell across has in its rest.
    const ChunkGeometry g = ball.geometry(cell.key);
    ChunkHalo halo;
    (void)terrain.generate(g, halo);
    const std::size_t i = 7, l = 5;
    const ChunkCell across = halo.across[i];
    ChunkCell there{across.key, across.local + static_cast<std::uint32_t>(l) * across.key.columns()};
    edits.set(ball.first_cell(there), kRock, CellShape::TopB, kBark);
    ChunkCell under = there;
    under.local -= across.key.columns();
    edits.set(ball.first_cell(under), kRock, CellShape::TopB);
    ChunkCell over = there;
    over.local += across.key.columns();
    edits.set(ball.first_cell(over), kRock, CellShape::BottomC);
    edits.apply(halo, g);
    const std::size_t k = i * g.layers() + l;
    CHECK(halo.side_rests[k] == kBark && halo.side_shapes[k] == CellShape::TopB);
    CHECK(halo.side_rests[k - 1] == kRock && halo.side_rests[k + 1] == kBark);
}

TEST_CASE(deep_edits_shape_the_halo) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    DeepEdits edits(terrain);
    const Vec3 dir = land();
    const ChunkKey key = ball.chunk_of(*ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) - 5.0)));
    const ChunkGeometry g = ball.geometry(key);
    ChunkHalo halo;
    const ChunkCells cells = terrain.generate(g, halo);
    // A slope in each of some cells across the chunk's edge, and air over
    // one of them.
    const std::uint32_t layers = g.layers();
    std::vector<std::size_t> sloped;
    for (std::size_t i = 0; i < halo.across.size(); i += 17) {
        const std::uint32_t l = static_cast<std::uint32_t>(i) % (layers - 1);
        const ChunkCell across{halo.across[i].key, halo.across[i].local + l * halo.across[i].key.columns()};
        edits.set(ball.first_cell(across), kRock, CellShape::TopA);
        sloped.push_back(i * layers + l);
        if (sloped.size() == 1) {
            edits.set(ball.first_cell({across.key, across.local + across.key.columns()}), kAir);
        }
    }
    ChunkHalo edited = halo;
    edits.apply(edited, g);
    CHECK(edited.side_shapes.size() == halo.sides.size() && edited.side_rests.size() == halo.sides.size());
    for (const std::size_t k : sloped) CHECK(edited.side_shapes[k] == CellShape::TopA && edited.sides[k] == kRock);
    CHECK(edited.side_rests[sloped.front()] == kAir);
    // Meshed with them: faces where the slopes are.
    const ChunkMesh plain = build_chunk_mesh(g, cells, halo, deep_material_kinds());
    const ChunkMesh shaped = build_chunk_mesh(g, cells, edited, deep_material_kinds());
    CHECK(shaped.opaque.size() != plain.opaque.size() || shaped.vertices.size() != plain.vertices.size());
}

TEST_CASE(deep_edits_overhangs_in_the_halo_hold_what_is_under_them) {
    const DeepTerrain& terrain = earth();
    const DeepBall& ball = terrain.ball();
    // A chunk of the air, 100 m or so over the ground, and a cell across its
    // edge: sand over an overhang over air, then over ice.
    const Vec3 dir = land();
    const ChunkGeometry g =
        ball.geometry(ball.chunk_of(*ball.locate(dir * (terrain.sea_radius() + terrain.elevation(dir, 0) + 100.0))));
    const std::uint32_t layers = g.layers();
    const auto sand = static_cast<std::uint8_t>(DeepMaterial::Sand);
    const auto ice = static_cast<std::uint8_t>(DeepMaterial::Ice);
    for (const std::uint32_t l : {0u, 7u, layers - 1}) {
        DeepEdits edits(terrain);
        ChunkHalo halo;
        (void)terrain.generate(g, halo);
        const ChunkCell& across = halo.across[0];
        DeepCellId id = ball.first_cell({across.key, across.local});
        id.shell += l;
        ++id.shell;
        edits.set(id, sand);
        --id.shell;
        edits.set(id, kRock, CellShape::BottomA);
        ChunkHalo edited = halo;
        edits.apply(edited, g);
        CHECK(edited.side_shapes[l] == CellShape::BottomA && edited.side_rests[l] == kAir);
        --id.shell;
        edits.set(id, ice);
        edited = halo;
        edits.apply(edited, g);
        CHECK(edited.side_rests[l] == ice);
    }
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
        CHECK(cells->uniform == expected.uniform && cells->cells == expected.cells && cells->shapes == expected.shapes);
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
    // And a shape set in it.
    CHECK(!store.set(next, kRock, CellShape::TopAB).empty());
    store.wait_idle();
    const ChunkStore::Cells shaped = store.find(ball.chunk_of(next));
    CHECK(shaped->at(ball.local_index(next)) == kRock && shaped->shape_at(ball.local_index(next)) == CellShape::TopAB);
    CHECK((store.find_cell(ball.cell_of(next)) == CellFill{kRock, CellShape::TopAB}));

    // Without edits it cannot edit, and a bad chunk is refused.
    ChunkStore plain(terrain, nullptr, {.threads = 1});
    CHECK_THROWS(plain.set(next, kAir));
    CHECK_THROWS(plain.request(std::vector<ChunkKey>{ChunkKey{0, 0, 48, 45, 0}}));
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
