// Tests of the cells that fall once nothing holds them up.
#include "../src/sphorex/terrain/cell_blocks.hpp"
#include "../src/sphorex/terrain/cell_body.hpp"
#include "../src/sphorex/terrain/cell_locator.hpp"
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);
constexpr auto kRock = static_cast<std::uint8_t>(DeepMaterial::Rock);
constexpr auto kBark = static_cast<std::uint8_t>(DeepMaterial::Bark);
constexpr auto kSnow = static_cast<std::uint8_t>(DeepMaterial::Snow);
constexpr auto kLeaves = static_cast<std::uint8_t>(DeepMaterial::Leaves);

/// Level ground of rock up to a shell, and what is put over it.
struct Ground {
    DeepBall ball{{.radius = 6.371e6, .depth = 45}};
    DeepCellId top;  ///< a cell of the top of the ground
    std::map<DeepCellId, std::uint8_t> cells;
    std::uint32_t sea = 0;  ///< over the ground up to this shell there is water
    Matters matters;
    CellFall fall{ball,
                  [this](const DeepCellId& id) {
                      const auto found = cells.find(id);
                      if (found != cells.end()) return found->second;
                      return natural(id);
                  },
                  [this](std::span<const CellEdit> edits) {
                      for (const CellEdit& e : edits) cells[e.id] = e.contents;
                  },
                  matters};

    explicit Ground(const Matters& of = deep_material_matters())
        : top(*ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6)), matters(of) {}
    Ground(const Ground&) = delete;
    Ground& operator=(const Ground&) = delete;

    std::uint8_t natural(const DeepCellId& id) const {
        return id.shell <= top.shell ? kRock : id.shell <= sea ? kWater : kAir;
    }
    DeepCellId up(std::uint32_t n) const { return over(top, n); }
    static DeepCellId over(DeepCellId id, std::uint32_t n) {
        id.shell += n;
        return id;
    }
    DeepCellId beside(const DeepCellId& id, std::size_t edge) const {
        return ball.first_cell(neighbour_cells(ball, ball.cell_of(id))[edge]);
    }
    std::uint8_t at(const DeepCellId& id) const {
        const auto found = cells.find(id);
        return found != cells.end() ? found->second : natural(id);
    }
    void put(const DeepCellId& id, std::uint8_t contents) { cells[id] = contents; }
    void dig(const DeepCellId& id) {
        put(id, kAir);
        fall.edited({&id, 1});
    }
};

}  // namespace

TEST_CASE(cell_fall_lets_down_what_a_pillar_held) {
    Ground g;
    for (std::uint32_t n = 1; n <= 6; ++n) g.put(g.up(n), kRock);
    // A cell beside its top, held by it.
    const DeepCellId arm = g.beside(g.up(6), 0);
    g.put(arm, kBark);
    g.dig(g.up(2));
    const std::vector<DeepCellId> left = g.fall.search(10'000);
    CHECK(left.size() == 5);  // four of the pillar over the one dug, and the arm
    CHECK(g.fall.falling().size() == 1);
    CHECK(g.at(g.up(6)) == kAir && g.at(arm) == kAir && g.at(g.up(1)) == kRock);

    CHECK(g.fall.step(0.0).empty() && g.fall.falling().size() == 1);  // no time, nothing changes
    const std::vector<FallingPiece> none = g.fall.step(0.1);
    CHECK(none.empty());
    CHECK_NEAR(g.fall.falling().front().fallen * g.ball.shell_thickness(), 0.0981, 1e-9);
    std::vector<FallingPiece> stopped;
    for (int i = 0; i < 100 && stopped.empty(); ++i) stopped = g.fall.step(0.02);
    CHECK(stopped.size() == 1 && g.fall.falling().empty());
    CHECK(g.fall.search(100'000).empty() && g.fall.still());  // what it lies on bears it
    if (stopped.empty()) return;
    CHECK_NEAR(stopped.front().fallen, 1.0, 0.0);
    for (std::uint32_t n = 1; n <= 5; ++n) CHECK(g.at(g.up(n)) == kRock);
    CHECK(g.at(g.up(6)) == kAir);
    // As it was, a cell down.
    CHECK(g.at(FallingPiece::down(arm, 1)) == kBark);
}

TEST_CASE(cell_fall_leaves_what_is_held) {
    Ground g;
    // Two pillars and what lies across them: with one dug, the other holds all.
    const DeepCellId second = g.beside(g.beside(g.top, 0), 1);
    CHECK(second != g.top);
    for (std::uint32_t n = 1; n <= 4; ++n) {
        g.put(g.up(n), kRock);
        g.put(Ground::over(second, n), kRock);
    }
    g.put(Ground::over(g.beside(g.top, 0), 4), kRock);
    g.dig(g.up(1));
    CHECK(g.fall.search(100'000).empty() && g.fall.still());
    CHECK(g.at(g.up(4)) == kRock);
    // And with the other too, none does.
    g.dig(Ground::over(second, 1));
    CHECK(g.fall.search(100'000).size() == 7);
    // A pit in the ground lets nothing loose, and is soon looked at.
    Ground pit;
    pit.dig(pit.top);
    CHECK(pit.fall.search(2'000).empty() && pit.fall.searched());
}

TEST_CASE(cell_fall_brings_down_what_hangs_from_a_roof) {
    Ground g;
    // A cell of rock in a hollow under the ground, held only from over it.
    const DeepCellId hung = FallingPiece::down(g.top, 10);
    for (std::uint32_t n = 1; n <= 4; ++n) g.put(FallingPiece::down(hung, n), kAir);
    for (std::size_t e = 0; e < 4; ++e) g.put(g.beside(hung, e), kAir);
    g.dig(Ground::over(hung, 1));
    CHECK(g.fall.search(100'000).size() == 1);
    g.fall.settle();
    CHECK(g.at(FallingPiece::down(hung, 4)) == kRock && g.at(hung) == kAir);
}

TEST_CASE(cell_fall_fells_a_tree_out_of_the_next) {
    Ground g;
    // Two trunks four cells apart whose leaves touch.
    std::vector<DeepCellId> row{g.top};
    for (std::size_t i = 0; i < 4; ++i) row.push_back(g.beside(row.back(), i % 2));
    CHECK(row.front() != row[2] && row[2] != row.back());
    for (std::uint32_t n = 1; n <= 6; ++n) {
        g.put(Ground::over(row.front(), n), kBark);
        g.put(Ground::over(row.back(), n), kBark);
    }
    for (std::size_t i = 1; i < 4; ++i) g.put(Ground::over(row[i], 6), kLeaves);
    g.dig(g.up(1));
    g.dig(g.up(2));
    g.dig(g.up(3));
    // The rest of its trunk goes, and the leaves nearer to it, or as near.
    CHECK(g.fall.search(100'000).size() == 5);
    CHECK(g.at(Ground::over(row[3], 6)) == kLeaves && g.at(Ground::over(row.back(), 6)) == kBark);
    g.fall.settle();
    CHECK(g.at(g.up(1)) == kBark && g.at(g.up(3)) == kBark && g.at(g.up(4)) == kAir);
    CHECK(g.at(Ground::over(row[1], 3)) == kLeaves && g.at(Ground::over(row[2], 3)) == kLeaves);
}

TEST_CASE(cell_fall_takes_all_the_leaves_of_a_tree_in_finer_cells) {
    // As in the viewer with deep.depth at 49: a crown of far more cells than
    // kMostCells, all of which goes with its trunk.
    const DeepBall ball{{.radius = 6.371e6, .depth = 49}};
    const Vec3 dir = Vec3{0.3, -0.5, 0.8}.normalized();
    const DeepCellId top = *ball.locate(dir * 6.37e6);
    // Its crown whole, of boughs apart, or hollow and with gaps.
    using procgen::PieceKind;
    for (const auto& [kind, gaps] : {std::pair{PieceKind::Oak, false}, std::pair{PieceKind::Spruce, false},
                                     std::pair{PieceKind::Spruce, true}, std::pair{PieceKind::Oak, true}, std::pair{PieceKind::Willow, true}}) {
        Random random(5);
        const procgen::modelling::Piece tree = procgen::piece_design(kind, random);
        std::unordered_map<DeepCellId, std::uint8_t> cells;
        const auto read = [&](const DeepCellId& id) {
            const auto found = cells.find(id);
            return found != cells.end() ? found->second : id.shell <= top.shell ? kRock : kAir;
        };
        CellFall fall{ball, read, [&](std::span<const CellEdit> edits) {
                          for (const CellEdit& e : edits) cells[e.id] = e.contents;
                      }};
        std::vector<DeepCellId> cut, leaves;
        for (const procgen::PieceCell& c :
             procgen::piece_cells(ball, tree, dir * ball.boundary(top.shell + 1), 1, 0, gaps)) {
            if (c.id.shell <= top.shell) continue;
            cells[c.id] = static_cast<std::uint8_t>(c.material);
            if (is_foliage(c.material)) leaves.push_back(c.id);
            else if (c.id.shell <= top.shell + 2) cut.push_back(c.id);
        }
        CHECK(leaves.size() > (gaps ? 0 : kind == PieceKind::Spruce ? CellFall::kMostCells : 2 * CellFall::kMostCells));
        for (const DeepCellId& id : cut) cells[id] = kAir;
        fall.edited(cut);
        while (!fall.searched()) (void)fall.search(10'000);
        CHECK(std::ranges::none_of(leaves, [&](const DeepCellId& id) { return read(id) != kAir; }));
    }
    // As many as ever in the cells it is for, and in larger ones.
    CHECK(CellFall::most_cells(DeepBall{{.radius = 6.371e6, .depth = 44}}) == CellFall::kMostCells);
    CHECK(CellFall::leaf_reach(DeepBall{{.radius = 6.371e6, .depth = 44}}) == CellFall::kLeafReach);
}

/// A trunk 8 m high and 1.3 m wide, with leaves around its top, on rock, in cells
/// of 8 cm. What is written gets to be in `cells` at once, or by write() if `late`.
struct FineTree {
    const DeepBall ball{{.radius = 6.371e6, .depth = 52}};
    const Vec3 dir = Vec3{0.3, -0.5, 0.8}.normalized();
    const DeepCellId top = *ball.locate(dir * 6.37e6);
    std::unordered_map<DeepCellId, std::uint8_t> cells;
    std::vector<DeepCellId> foot;  ///< the wood under 0.6 m
    std::size_t wood = 0;
    bool late = false;
    std::vector<CellEdit> waiting;
    CellFall fall{ball, [this](const DeepCellId& id) { return read(id); },
                  [this](std::span<const CellEdit> edits) {
                      waiting.insert(waiting.end(), edits.begin(), edits.end());
                      if (!late) write();
                  }};

    explicit FineTree(std::uint8_t trunk = kBark) {
        const Vec3 side = cross(dir, Vec3{0.0, 0.0, 1.0}).normalized(), ahead = cross(dir, side);
        const Vec3 stands = dir * ball.boundary(top.shell + 1);
        for (double z = 0.04; z < 8.0; z += 0.07) {
            const double wide = z > 6.0 ? 1.5 : 0.65;
            for (double x = -wide; x <= wide; x += 0.06) {
                for (double y = -wide; y <= wide; y += 0.06) {
                    const double from = std::hypot(x, y);
                    if (from > wide) continue;
                    const DeepCellId id = *ball.locate(stands + side * x + ahead * y + dir * z);
                    if (id.shell <= top.shell || !cells.try_emplace(id, from <= 0.65 ? trunk : kLeaves).second) continue;
                    if (from <= 0.65) ++wood;
                    if (z < 0.6) foot.push_back(id);
                }
            }
        }
    }
    [[nodiscard]] std::uint8_t read(const DeepCellId& id) const {
        const auto found = cells.find(id);
        return found != cells.end() ? found->second : id.shell <= top.shell ? kRock : kAir;
    }
    void write() {
        for (const CellEdit& e : waiting) cells[e.id] = e.contents;
        waiting.clear();
    }
    /// Cuts its foot, but for what is nearer than this to its middle (m). Returns
    /// how many cells are left there.
    std::size_t cut(double left_m) {
        std::vector<DeepCellId> gone;
        for (const DeepCellId& id : foot) {
            const Vec3 from = ball.quad(id).middle() - dir;
            if (from.length() * 6.37e6 >= left_m) gone.push_back(id);
        }
        for (const DeepCellId& id : gone) cells[id] = kAir;
        fall.edited(gone);
        return foot.size() - gone.size();
    }
    [[nodiscard]] std::size_t wood_left() const {
        return static_cast<std::size_t>(std::ranges::count_if(cells, [](const auto& c) { return c.second == kBark; }));
    }
    [[nodiscard]] double highest_m() const {
        std::uint32_t highest = 0;
        for (const auto& [id, contents] : cells) {
            if (contents == kBark) highest = std::max(highest, id.shell - top.shell);
        }
        return highest * ball.shell_thickness();
    }
    /// Has it all fall. Returns whether anything turned over.
    bool settle() {
        bool turned = false;
        for (int frames = 0; frames < 20'000 && !fall.still(); ++frames) {
            (void)fall.search(4'000);
            (void)fall.step(1.0 / 60.0);
            for (const FallingPiece& piece : fall.falling()) {
                turned = turned || piece.turn.has_value();
                // A frame of the viewer's is long enough for the other thread to go on.
                if (piece.motion == FallingPiece::Motion::Lies) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        return turned;
    }
};

TEST_CASE(cell_fall_brings_down_a_tree_in_fine_cells_and_is_soon_still) {
    // In cells of 8 cm: a tree turns over and lies on the ground, whole, though only
    // some of its cells tell what it meets and it is made of them on another thread.
    FineTree tree;
    CHECK(tree.cut(0.0) == 0);
    CHECK(tree.settle());
    CHECK(tree.fall.still());
    CHECK(tree.highest_m() < 3.0);  // it lies
    const auto lies = static_cast<double>(tree.wood_left()), left = static_cast<double>(tree.wood - tree.foot.size());
    CHECK(lies > 0.85 * left && lies < 1.15 * left);
}

TEST_CASE(cell_fall_brings_down_a_tree_that_a_few_fine_cells_still_join) {
    // Those left are of far more cells than kMostCells with what is over them, and
    // do not bear it; a neck half as wide as the trunk does.
    for (const double left_m : {0.06, 0.12}) {
        FineTree tree;
        CHECK(tree.cut(left_m) > 0);
        CHECK(tree.settle());
        CHECK(tree.fall.still() && tree.highest_m() < 3.0);
    }
    FineTree stands;
    const std::size_t neck = stands.cut(0.35);
    CHECK(!stands.settle());
    CHECK(stands.fall.still());
    CHECK(stands.wood_left() == stands.wood - stands.foot.size() + neck);
}

TEST_CASE(cell_fall_leaves_whole_trees_standing_whatever_their_cells) {
    // Weighed, and pushed by the wind, once some of their bark is taken.
    using procgen::PieceKind;
    for (const int depth : {45, 48, 49, 51}) {
        for (const PieceKind kind : {PieceKind::Oak, PieceKind::Spruce, PieceKind::Palm, PieceKind::Birch}) {
            const DeepBall ball{{.radius = 6.371e6, .depth = depth}};
            const Vec3 dir = Vec3{0.3, -0.5, 0.8}.normalized();
            const DeepCellId top = *ball.locate(dir * 6.37e6);
            Random random(5);
            std::unordered_map<DeepCellId, std::uint8_t> cells;
            std::vector<DeepCellId> low;
            for (const procgen::PieceCell& c : procgen::piece_cells(ball, procgen::piece_design(kind, random),
                                                                    dir * ball.boundary(top.shell + 1), 1, 0, true)) {
                if (c.id.shell <= top.shell) continue;
                cells[c.id] = static_cast<std::uint8_t>(c.material);
                if (!is_foliage(c.material) && c.id.shell == top.shell + 3) low.push_back(c.id);
            }
            CellFall fall{ball,
                          [&](const DeepCellId& id) {
                              const auto found = cells.find(id);
                              return found != cells.end() ? found->second : id.shell <= top.shell ? kRock : kAir;
                          },
                          [&](std::span<const CellEdit> edits) {
                              for (const CellEdit& e : edits) cells[e.id] = e.contents;
                          }};
            // One of them, if it is of many.
            if (low.size() < 4) continue;
            std::ranges::sort(low);
            cells[low.front()] = kAir;
            fall.edited({&low.front(), 1});
            while (!fall.searched()) CHECK(fall.search(10'000).size() < 40);
            CHECK(fall.falling().empty() || fall.falling().front().parts.size() < 40);
        }
    }
}

TEST_CASE(cell_fall_breaks_a_stone_tower_in_fine_cells) {
    // By its blocks: what is of stone comes down in several, and none of it is lost.
    FineTree tower(kRock);
    (void)tower.cut(0.0);
    std::size_t most = 0;
    for (int frames = 0; frames < 20'000 && !tower.fall.still(); ++frames) {
        (void)tower.fall.search(4'000);
        (void)tower.fall.step(1.0 / 60.0);
        std::size_t large = 0;
        for (const FallingPiece& piece : tower.fall.falling()) {
            if (piece.parts.size() > 1'000) ++large;
            if (piece.motion == FallingPiece::Motion::Lies) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        most = std::max(most, large);
    }
    CHECK(tower.fall.still() && most >= 2);
    const auto lies = static_cast<double>(std::ranges::count_if(tower.cells, [&](const auto& c) {
        return c.second == kRock && c.first.shell > tower.top.shell;
    }));
    const auto left = static_cast<double>(tower.wood - tower.foot.size());
    CHECK(lies > 0.85 * left && lies < 1.15 * left);
}

TEST_CASE(cell_body_has_larger_blocks_the_larger_it_is) {
    using fall::Body;
    const DeepBall ball({.depth = 52});
    int before = Body::finer_of(ball);
    CHECK(Body::finer_of(ball, 100'000) == before);
    for (std::size_t parts = 100'000; parts < 1'000'000'000; parts *= 2) {
        const int finer = Body::finer_of(ball, parts);
        const double block_m = std::ldexp(ball.shell_thickness(), finer);
        CHECK(finer >= before && block_m <= Body::kMostBlockM);
        CHECK((parts >> (3 * finer)) <= Body::kMostLumps || 2.0 * block_m > Body::kMostBlockM);
        before = finer;
    }
    CHECK(before > Body::finer_of(ball));
}

TEST_CASE(cell_body_weighs_what_its_cells_do) {
    const FineTree tree;
    std::vector<FallingPiece::Part> parts;
    for (const auto& [id, contents] : tree.cells) parts.push_back({id, contents});
    std::ranges::sort(parts, {}, &FallingPiece::Part::cell);
    const Matters& matters = deep_material_matters();
    const auto body = fall::Body::of(tree.ball, matters, parts);
    double tonnes = 0.0;
    Vec3 middle, whole;
    for (const FallingPiece::Part& part : parts) {
        const double its = matters[part.contents].density * fall::area_of(tree.ball, part.cell) * tree.ball.shell_thickness();
        tonnes += its;
        middle += fall::middle_of(tree.ball, part.cell) * its;
    }
    for (const fall::Body::Lump& lump : body->lumps) whole += lump.middle * lump.tonnes;
    CHECK_NEAR(body->tonnes / tonnes, 1.0, 1e-3);
    CHECK((whole / body->tonnes - middle / tonnes).length() < 0.01);
    CHECK(body->lumps.size() < parts.size() / 20);
    // Parted, each half has its own, in order, and both all.
    std::vector<char> takes;
    for (const fall::Body::Lump& lump : body->lumps) takes.push_back(lump.lowest > tree.top.shell + 50 ? 1 : 0);
    const auto low = body->half(parts, takes, 0), high = body->half(parts, takes, 1);
    CHECK(!low.parts.empty() && !high.parts.empty() && low.parts.size() + high.parts.size() == parts.size());
    CHECK_NEAR(low.body->tonnes + high.body->tonnes, body->tonnes, 1e-6);
    CHECK(std::ranges::is_sorted(high.parts, {}, &FallingPiece::Part::cell));
    CHECK(std::ranges::all_of(high.parts, [&](const FallingPiece::Part& part) { return part.cell.shell > tree.top.shell + 50; }));
}

TEST_CASE(cell_fall_goes_on_before_its_cells_are_written) {
    // Who writes takes its time: the tree falls as if they were, not into itself.
    FineTree tree;
    tree.late = true;
    (void)tree.cut(0.0);
    while (tree.fall.falling().empty()) (void)tree.fall.search(4'000);
    CHECK(!tree.waiting.empty() && tree.read(tree.foot.front()) == kAir);
    bool turns = false;
    for (int frames = 0; frames < 600 && !turns; ++frames) {
        (void)tree.fall.search(4'000);
        (void)tree.fall.step(1.0 / 60.0, false);
        turns = std::ranges::any_of(tree.fall.falling(), [](const FallingPiece& p) { return p.turn && p.turn->angle > 0.2; });
    }
    CHECK(turns);
    tree.write();
    tree.late = false;
    CHECK(tree.settle());
    CHECK(tree.fall.still() && tree.highest_m() < 3.0);
}

TEST_CASE(cell_fall_keeps_waiting_only_those_told_to) {
    Ground g;
    const DeepCellId foot = g.up(0), far = g.beside(g.beside(g.beside(foot, 0), 0), 0);
    for (const DeepCellId& under : {foot, far}) {
        for (std::uint32_t n = 1; n <= 4; ++n) g.put(Ground::over(under, n), kRock);
        g.dig(Ground::over(under, 1));
    }
    (void)g.fall.search(100'000);
    CHECK(g.fall.falling().size() == 2);
    if (g.fall.falling().size() != 2) return;
    const std::uint64_t waits = g.fall.falling().front().number;
    std::size_t stopped = 0;
    for (int i = 0; i < 100; ++i) stopped += g.fall.step(0.02, true, std::array{waits}).size();
    CHECK(stopped == 1 && g.fall.falling().size() == 1);
    CHECK(g.fall.falling().front().number == waits && g.fall.falling().front().fallen == 0.0);
    g.fall.settle();
    CHECK(g.fall.still());
    for (const DeepCellId& under : {foot, far}) CHECK(g.at(Ground::over(under, 3)) == kRock && g.at(Ground::over(under, 4)) == kAir);
}

TEST_CASE(cell_fall_fells_a_trunk_parted_by_leaves) {
    // As a cypress: leaves between the foot of its trunk and the rest.
    Ground g;
    g.put(g.up(1), kBark);
    g.put(g.up(2), kLeaves);
    for (std::uint32_t n = 3; n <= 6; ++n) g.put(g.up(n), kBark);
    const DeepCellId bough = g.beside(g.up(5), 0);
    g.put(bough, kLeaves);
    g.dig(g.up(1));
    CHECK(g.fall.search(100'000).size() == 6);
    CHECK(g.at(g.up(2)) == kAir && g.at(g.up(6)) == kAir && g.at(bough) == kAir);

    // Leaves taken from a tree that stands let nothing else fall.
    Ground stands;
    for (std::uint32_t n = 1; n <= 6; ++n) stands.put(stands.up(n), kBark);
    const DeepCellId in = stands.beside(stands.up(5), 0), out = stands.beside(in, 1);
    CHECK(out != stands.up(5));
    stands.put(in, kLeaves);
    stands.put(Ground::over(in, 1), kLeaves);
    stands.put(out, kLeaves);
    stands.dig(out);
    CHECK(stands.fall.search(100'000).empty() && stands.fall.still());
    CHECK(stands.at(in) == kLeaves && stands.at(stands.up(6)) == kBark);
}

TEST_CASE(cell_fall_takes_twigs_that_stand_on_leaves_alone) {
    // A trunk, and wood within its leaves that touches no other: it holds none of
    // them up. But that of a post holds those nearer to it.
    for (const bool posted : {false, true}) {
        Ground g;
        std::vector<DeepCellId> row{g.top};
        for (std::size_t i = 0; i < 6; ++i) row.push_back(g.beside(row.back(), i % 2));
        for (std::uint32_t n = 1; n <= 8; ++n) g.put(g.up(n), kBark);
        for (std::size_t i = 1; i < row.size(); ++i) {
            for (std::uint32_t n = 6; n <= 8; ++n) g.put(Ground::over(row[i], n), kLeaves);
        }
        const DeepCellId twig = Ground::over(row[4], 7);
        g.put(twig, kBark);
        for (std::uint32_t n = 1; posted && n <= 6; ++n) g.put(Ground::over(row[4], n), kRock);
        g.dig(g.up(1));
        g.dig(g.up(2));
        (void)g.fall.search(100'000);
        CHECK(g.fall.searched());
        CHECK(g.at(twig) == (posted ? kBark : kAir));
        CHECK(g.at(Ground::over(row[1], 7)) == kAir);
        CHECK(g.at(Ground::over(row[3], 7)) == (posted ? kLeaves : kAir));
        CHECK(g.at(Ground::over(row[6], 8)) == (posted ? kLeaves : kAir));
    }
}

TEST_CASE(cell_fall_takes_leaves_that_touch_only_by_an_edge_or_a_corner) {
    // As the last of some boughs do.
    Ground g;
    for (std::uint32_t n = 1; n <= 6; ++n) g.put(g.up(n), kBark);
    const DeepCellId leaf = g.beside(g.up(6), 0);
    g.put(leaf, kLeaves);
    // One over an edge of that, another over an edge of the trunk, and one that
    // leaves of a post hold.
    const DeepCellId far = Ground::over(g.beside(leaf, 1), 1);
    const DeepCellId near = Ground::over(g.beside(g.top, 1), 7);
    const DeepCellId held = Ground::over(g.beside(g.top, 2), 7);
    for (const DeepCellId& id : {far, near, held}) g.put(id, kLeaves);
    const DeepCellId post = g.beside(g.beside(g.top, 2), 2);
    for (std::uint32_t n = 1; n <= 7; ++n) g.put(Ground::over(post, n), kRock);
    CHECK(far != Ground::over(g.top, 7) && far != near && far != held && post != g.top);
    g.dig(g.up(1));
    g.dig(g.up(2));
    (void)g.fall.search(100'000);
    CHECK(g.fall.searched() && g.fall.falling().size() == 1);
    CHECK(g.at(leaf) == kAir && g.at(far) == kAir && g.at(near) == kAir);
    CHECK(g.at(held) == kLeaves);
}

TEST_CASE(cell_fall_leaves_nothing_of_a_birch_in_the_air) {
    // In cells of 32 cm some twigs are joined to the trunk by no more than leaves.
    const DeepBall ball{{.radius = 6.371e6, .depth = 48}};
    for (std::uint64_t seed = 1; seed <= 12; ++seed) {
        const double s = static_cast<double>(seed);
        const Vec3 dir = Vec3{0.3 + 0.013 * s, -0.5 + 0.03 * s, 0.8 - 0.02 * s}.normalized();
        const DeepCellId top = *ball.locate(dir * 6.37e6);
        Random random(seed);
        std::unordered_map<DeepCellId, std::uint8_t> cells;
        std::vector<DeepCellId> cut;
        for (const procgen::PieceCell& c : procgen::piece_cells(ball, procgen::piece_design(procgen::PieceKind::Birch, random),
                                                                dir * ball.boundary(top.shell + 1), seed, 0, true)) {
            if (c.id.shell <= top.shell) continue;
            const bool low = c.id.shell <= top.shell + 2 && !is_foliage(c.material);
            cells[c.id] = low ? kAir : static_cast<std::uint8_t>(c.material);
            if (low) cut.push_back(c.id);
        }
        CHECK(!cut.empty());
        CellFall fall{ball,
                      [&](const DeepCellId& id) {
                          const auto found = cells.find(id);
                          return found != cells.end() ? found->second : id.shell <= top.shell ? kRock : kAir;
                      },
                      [&](std::span<const CellEdit> edits) {
                          for (const CellEdit& e : edits) cells[e.id] = e.contents;
                      }};
        fall.edited(cut);
        while (!fall.searched()) (void)fall.search(10'000);
        CHECK(std::ranges::all_of(cells, [](const auto& c) { return c.second == kAir; }));
    }
}

TEST_CASE(cell_fall_shakes_the_snow_off_a_tree) {
    // A trunk with a bough of leaves two cells long, and snow on them.
    const auto plant_snowy = [](Ground& g) {
        for (std::uint32_t n = 1; n <= 6; ++n) g.put(g.up(n), kBark);
        const DeepCellId in = g.beside(g.up(5), 0), out = g.beside(in, 1);
        CHECK(out != g.up(5));
        g.put(in, kLeaves);
        g.put(out, kLeaves);
        g.put(Ground::over(out, 1), kSnow);
        g.put(Ground::over(out, 2), kSnow);
        return std::pair{in, out};
    };
    const auto snow_in = [](const Ground& g) {
        return std::ranges::count_if(g.cells, [](const auto& c) { return c.second == kSnow; });
    };
    Ground g;
    const auto [in, out] = plant_snowy(g);
    g.dig(g.up(1));
    CHECK(g.fall.search(100'000).size() == 9);  // five of the trunk, two of leaves, two of snow
    CHECK(g.at(in) == kAir && g.at(out) == kAir && g.at(Ground::over(out, 2)) == kAir);
    g.fall.settle();
    CHECK(snow_in(g) == 0);

    // Something put beside the snow of one that stands and taken again: it stays.
    Ground stands;
    const auto [near, far] = plant_snowy(stands);
    stands.dig(Ground::over(far, 3));
    CHECK(stands.fall.search(100'000).empty() && stands.fall.still());
    CHECK(stands.at(near) == kLeaves && snow_in(stands) == 2);
    // Without the leaves between, what is left goes with its snow.
    stands.dig(near);
    CHECK(stands.fall.search(100'000).size() == 3);
    CHECK(stands.at(stands.up(6)) == kBark);

    // Snow on the ground holds the leaves that touch it.
    Ground drift;
    drift.put(drift.up(1), kSnow);
    drift.put(drift.up(2), kLeaves);
    drift.put(drift.up(3), kLeaves);
    drift.dig(drift.up(3));
    CHECK(drift.fall.search(100'000).empty() && drift.at(drift.up(2)) == kLeaves);
}

TEST_CASE(cell_fall_goes_through_leaves_but_not_with_leaves_alone) {
    Ground g;
    g.put(g.up(1), kLeaves);
    g.put(g.up(5), kRock);
    g.put(g.up(6), kRock);
    g.dig(g.up(6));
    g.fall.settle();
    CHECK(g.at(g.up(1)) == kRock && g.at(g.up(2)) == kAir && g.at(g.up(5)) == kAir);

    Ground h;
    h.put(h.up(1), kLeaves);
    h.put(h.up(5), kLeaves);
    h.put(h.up(6), kBark);
    h.dig(h.up(6));
    h.fall.settle();
    CHECK(h.at(h.up(1)) == kLeaves && h.at(h.up(2)) == kLeaves && h.at(h.up(5)) == kAir);
}

TEST_CASE(cell_fall_sinks_rock_and_floats_wood) {
    for (const std::uint8_t material : {kRock, kBark}) {
        Ground g;
        g.sea = g.top.shell + 5;
        for (std::uint32_t n = 8; n <= 10; ++n) g.put(g.up(n), material);
        g.dig(g.up(11));
        g.fall.settle();
        if (material == kRock) {
            CHECK(g.at(g.up(1)) == kRock && g.at(g.up(3)) == kRock && g.at(g.up(4)) != kRock);
            continue;
        }
        // Two of its three cells under water weigh as much as it does.
        CHECK(g.at(g.up(4)) == kBark && g.at(g.up(6)) == kBark && g.at(g.up(3)) == kWater && g.at(g.up(7)) == kAir);
        // And looked at again, it stays.
        const DeepCellId beside = g.beside(g.up(6), 0);
        g.fall.edited({&beside, 1});
        CHECK(g.fall.search(10'000).empty() && g.fall.still());
    }
}

TEST_CASE(cell_bond_tells_what_materials_hold) {
    CHECK(material_bond(kRock, kBark) == Bond::Holds && material_bond(kLeaves, kLeaves) == Bond::Holds);
    CHECK(material_bond(kLeaves, kBark) == Bond::Hangs && material_bond(kBark, kLeaves) == Bond::Hangs);
    CHECK(material_bond(kRock, kAir) == Bond::None && material_bond(kWater, kRock) == Bond::None);
}

namespace {

/// A tree on a ground: a trunk, one cell wide or of the six about a corner,
/// and a crown of leaves about its top.
void plant(Ground& g, std::uint32_t high, bool thick) {
    std::vector<DeepCellId> trunk{g.top};
    if (thick) {
        // Round the corner that it shares with all of them.
        for (std::size_t i = 0; trunk.size() < 6 && i < 12; ++i) {
            const DeepCellId next = g.beside(trunk.back(), i % 2);
            if (std::ranges::find(trunk, next) == trunk.end()) trunk.push_back(next);
        }
    }
    for (const DeepCellId& foot : trunk) {
        for (std::uint32_t n = 1; n <= high; ++n) g.put(Ground::over(foot, n), kBark);
    }
    for (std::uint32_t n = high - 2; n <= high; ++n) {
        for (const DeepCellId& foot : trunk) {
            for (std::size_t e = 0; e < 4; ++e) {
                const DeepCellId leaf = g.beside(Ground::over(foot, n), e);
                if (g.at(leaf) == kAir) g.put(leaf, kLeaves);
            }
        }
    }
}

}  // namespace

TEST_CASE(cell_fall_turns_a_tree_over) {
    for (const bool thick : {false, true}) {
        Ground g;
        plant(g, 12, thick);
        std::size_t wood = 0;
        for (const auto& [cell, contents] : g.cells) wood += contents == kBark;
        std::vector<DeepCellId> cut;
        for (const auto& [cell, contents] : g.cells) {
            if (contents == kBark && cell.shell <= g.top.shell + 2) cut.push_back(cell);
        }
        wood -= cut.size();
        for (const DeepCellId& cell : cut) g.put(cell, kAir);
        // Away from who cut it.
        const Vec3 up = g.ball.quad(g.top).middle();
        const Vec3 here = up * g.ball.boundary(g.top.shell + 1);
        const Vec3 side = cross(up, Vec3{0.0, 0.0, 1.0}).normalized();
        g.fall.keep_from(here + side * 5.0);
        g.fall.edited(cut);
        CHECK(!g.fall.search(100'000).empty());
        std::vector<FallingPiece> stopped;
        double angle = 0.0;
        for (int i = 0; i < 2000 && stopped.empty(); ++i) {
            stopped = g.fall.step(0.02);
            if (g.fall.falling().empty() || !g.fall.falling().front().turn) continue;
            CHECK(g.fall.falling().front().turn->angle >= angle);
            angle = g.fall.falling().front().turn->angle;
        }
        CHECK(stopped.size() == 1);
        if (stopped.empty()) return;
        CHECK(stopped.front().turn && angle > 1.2 && angle < 1.8);
        CHECK(!stopped.front().landed.empty());
        g.fall.settle();
        // All of it low, along the ground, away, and as much as it was.
        double now = 0.0, away = 0.0;
        for (const auto& [cell, contents] : g.cells) {
            if (contents != kBark) continue;
            CHECK(cell.shell <= g.top.shell + (thick ? 4 : 3));
            now += 1.0;
            away += dot(g.ball.quad(cell).middle() * g.ball.boundary(cell.shell) - here, side);
        }
        // One cell wide it lies along twice as many: across two for each side.
        CHECK(now > 0.8 * static_cast<double>(wood) && now < (thick ? 1.2 : 2.4) * static_cast<double>(wood));
        CHECK(away < 0.0);
    }
}

TEST_CASE(cell_fall_leaves_upright_what_has_no_room_to_turn) {
    Ground g;
    plant(g, 10, false);
    // In a shaft that it does not touch.
    const auto touches = [&](const DeepCellId& cell) {
        return cell == g.top || cell == g.beside(g.top, 0) || cell == g.beside(g.top, 1) || cell == g.beside(g.top, 2) ||
               cell == g.beside(g.top, 3);
    };
    std::vector<DeepCellId> ring;
    for (std::size_t e = 0; e < 4; ++e) {
        for (std::size_t f = 0; f < 4; ++f) {
            for (std::size_t h = 0; h < 4; ++h) ring.push_back(g.beside(g.beside(g.beside(g.top, e), f), h));
            ring.push_back(g.beside(g.beside(g.top, e), f));
        }
    }
    for (const DeepCellId& cell : ring) {
        for (std::uint32_t n = 1; n <= 14; ++n) {
            const DeepCellId wall = Ground::over(cell, n);
            if (!touches(cell) && g.at(wall) == kAir) g.put(wall, kRock);
        }
    }
    g.dig(g.up(1));
    g.dig(g.up(2));
    g.fall.settle();
    CHECK(g.fall.still());
    CHECK(g.at(g.up(1)) == kBark && g.at(g.up(8)) == kBark && g.at(g.up(9)) != kBark);
}

TEST_CASE(turned_cells_are_the_same_unturned_and_hold_together_turned) {
    Ground g;
    plant(g, 12, true);
    FallingPiece piece;
    for (const auto& [cell, contents] : g.cells) piece.parts.push_back({cell, contents});
    const Vec3 up = g.ball.quad(g.top).middle();
    Turn turn{.pivot = up * g.ball.boundary(g.top.shell + 1), .axis = cross(up, Vec3{0.0, 0.0, 1.0}).normalized()};
    const std::vector<FallingPiece::Part> same = turned_cells(g.ball, piece, turn);
    CHECK(same.size() == piece.parts.size());
    for (const FallingPiece::Part& part : same) {
        CHECK(g.cells[part.cell] == part.contents);
    }
    double was = 0.0;
    for (const FallingPiece::Part& part : piece.parts) was += part.contents == kBark ? 1.0 : 0.0;
    for (const double angle : {0.4, 0.9, 1.57}) {
        turn.angle = angle;
        double is = 0.0;
        for (const FallingPiece::Part& part : turned_cells(g.ball, piece, turn)) {
            if (part.contents != kBark) continue;
            is += 1.0;
        }
        CHECK(is > 0.85 * was && is < 1.15 * was);
    }
}

TEST_CASE(cell_fall_search_goes_on_and_begins_again) {
    Ground g;
    for (std::uint32_t n = 1; n <= 40; ++n) g.put(g.up(n), kRock);
    g.dig(g.up(1));
    CHECK(g.fall.search(10).empty() && !g.fall.searched());
    // Put back meanwhile: it is held again.
    g.put(g.up(1), kRock);
    g.fall.edited({});
    CHECK(g.fall.search(100'000).empty() && g.fall.still());
    g.dig(g.up(1));
    std::size_t left = 0;
    for (int i = 0; i < 30; ++i) left += g.fall.search(10).size();
    CHECK(left == 39);
}

TEST_CASE(deep_material_matters_are_of_each_material) {
    const Matters matters = deep_material_matters();
    const auto of = [&](DeepMaterial m) { return matters[static_cast<std::uint8_t>(m)]; };
    CHECK(of(DeepMaterial::Air) == Matter{} && of(DeepMaterial::Water).density == 1.0);
    for (std::size_t m = 2; m < kDeepMaterialCount; ++m) {
        const auto material = static_cast<DeepMaterial>(m);
        CHECK(of(material).density > 0.0 && of(material).density < 6.0);
        // Leaves are light and hold nothing; all else does.
        CHECK(is_foliage(material) == (of(material).strength == 0.0));
        CHECK(is_foliage(material) == (of(material).bend == 0.0));
        CHECK(!is_foliage(material) || of(material).density < 0.05);
        if (is_rock(material)) CHECK(of(material).density > 1.0);
    }
    CHECK(of(DeepMaterial::Bark).strength > of(DeepMaterial::Granite).strength);
    CHECK(of(DeepMaterial::Bark).bend > of(DeepMaterial::Granite).bend);
    CHECK(of(own_material(3)) == of(DeepMaterial::Rock));
}

namespace {

/// The cells under a place some metres to a side of the ground's top.
DeepCellId ground_at(const Ground& g, const Vec3& side, double m) {
    const Vec3 up = g.ball.quad(g.top).middle();
    const Vec3 to = (up * g.ball.boundary(g.top.shell + 1) + side * m).normalized();
    DeepCellId cell = *g.ball.locate(to * (g.ball.boundary(g.top.shell) + 0.1));
    return cell;
}

/// A round pillar of some cells, and those of it.
std::set<DeepCellId> pillar(Ground& g, const DeepCellId& foot, int rings, std::uint32_t high, std::uint8_t contents) {
    std::set<DeepCellId> feet{foot};
    for (int ring = 0; ring < rings; ++ring) {
        const std::vector<DeepCellId> now(feet.begin(), feet.end());
        for (const DeepCellId& cell : now) {
            for (std::size_t e = 0; e < 4; ++e) feet.insert(g.beside(cell, e));
        }
    }
    std::set<DeepCellId> all;
    for (const DeepCellId& cell : feet) {
        for (std::uint32_t n = 1; n <= high; ++n) {
            g.put(Ground::over(cell, n), contents);
            all.insert(Ground::over(cell, n));
        }
    }
    return all;
}

/// Cuts the tree at the ground's top so that it falls to a side.
void fell(Ground& g, const Vec3& side) {
    std::vector<DeepCellId> cut;
    const Vec3 up = g.ball.quad(g.top).middle();
    for (const auto& [cell, contents] : g.cells) {
        if (contents != kBark || cell.shell > g.top.shell + 1) continue;
        if ((g.ball.quad(cell).middle() - up).length() * 6.37e6 < 2.5) cut.push_back(cell);
    }
    for (const DeepCellId& cell : cut) g.put(cell, kAir);
    g.fall.keep_from(up * g.ball.boundary(g.top.shell + 1) - side * 50.0);
    g.fall.edited(cut);
}

Vec3 a_side(const Ground& g) { return cross(g.ball.quad(g.top).middle(), Vec3{0.0, 0.0, 1.0}).normalized(); }

/// How many of some cells still hold what they did.
std::size_t standing(const Ground& g, const std::set<DeepCellId>& cells, std::uint8_t contents) {
    return static_cast<std::size_t>(std::ranges::count_if(cells, [&](const auto& c) { return g.at(c) == contents; }));
}

}  // namespace

TEST_CASE(cell_fall_brings_down_what_it_hits_if_it_gives_way) {
    // A tree of 20 cells, and 10 m from it a pillar: a pole a cell wide, one of
    // stone, and one of wood as thick as the tree.
    struct Case {
        int rings;
        std::uint8_t contents;
        bool falls;
    };
    for (const Case& c : {Case{0, kBark, true}, Case{1, kRock, true}, Case{1, kBark, false}}) {
        Ground g;
        plant(g, 20, true);
        const Vec3 side = a_side(g);
        const std::set<DeepCellId> hit = pillar(g, ground_at(g, side, 10.0), c.rings, 14, c.contents);
        const std::size_t was = standing(g, hit, c.contents);
        fell(g, side);
        std::size_t most = 0;
        for (int i = 0; i < 5000 && !g.fall.still(); ++i) {
            (void)g.fall.search(200);
            (void)g.fall.step(1.0 / 60.0);
            most = std::max(most, g.fall.falling().size());
        }
        CHECK(g.fall.still());
        if (c.falls) CHECK(most >= 2);  // it, and the tree
        const std::size_t now = standing(g, hit, c.contents);
        CHECK(c.falls ? now < was / 2 : now == was);
        // What fell is away from the tree that hit it, and low.
        double away = 0.0;
        std::size_t low = 0, all = 0;
        for (const auto& [cell, contents] : g.cells) {
            if (contents != c.contents || cell.shell <= g.top.shell || hit.contains(cell)) continue;
            away += dot(g.ball.quad(cell).middle() - g.ball.quad(*hit.begin()).middle(), side);
            low += cell.shell <= g.top.shell + 5;
            ++all;
        }
        if (c.falls && c.contents == kRock) CHECK(all > 0 && away > 0.0 && low > all * 9 / 10);
    }
}

TEST_CASE(cell_fall_goes_on_from_one_to_the_next) {
    Ground g;
    plant(g, 20, true);
    const Vec3 side = a_side(g);
    std::vector<std::set<DeepCellId>> row;
    for (const double m : {10.0, 22.0}) row.push_back(pillar(g, ground_at(g, side, m), 1, 20, kRock));
    fell(g, side);
    g.fall.settle();
    CHECK(g.fall.still());
    // Each brought down by the one before it, not by the first: that is 18 m high.
    for (const auto& pillar : row) CHECK(standing(g, pillar, kRock) < pillar.size() * 3 / 4);
}

TEST_CASE(cell_fall_breaks_no_ground) {
    // A step of the ground, as wide as it goes, and a mound lower than wide.
    for (const bool mound : {false, true}) {
        Ground g;
        plant(g, 20, true);
        const Vec3 side = a_side(g);
        std::set<DeepCellId> rock;
        if (mound) {
            rock = pillar(g, ground_at(g, side, 8.0), 4, 2, kRock);
        } else {
            rock = pillar(g, ground_at(g, side, 14.0), 14, 6, kRock);
        }
        const std::size_t was = standing(g, rock, kRock);
        fell(g, side);
        g.fall.settle();
        CHECK(standing(g, rock, kRock) == was);
    }
}

TEST_CASE(cell_fall_goes_by_the_matters_it_is_given) {
    // A tree as thick stands (above); with rotten wood, it does not.
    Matters rotten = deep_material_matters();
    rotten[kBark].strength = 2.0;
    Ground g;
    CellFall fall{g.ball,
                  [&](const DeepCellId& id) {
                      const auto found = g.cells.find(id);
                      return found != g.cells.end() ? found->second : g.natural(id);
                  },
                  [&](std::span<const CellEdit> edits) {
                      for (const CellEdit& e : edits) g.cells[e.id] = e.contents;
                  },
                  rotten};
    plant(g, 20, true);
    const Vec3 side = a_side(g);
    const std::set<DeepCellId> next = pillar(g, ground_at(g, side, 10.0), 1, 20, kBark);
    std::vector<DeepCellId> cut;
    for (const auto& [cell, contents] : g.cells) {
        if (contents == kBark && cell.shell == g.top.shell + 1 && !next.contains(cell)) cut.push_back(cell);
    }
    for (const DeepCellId& cell : cut) g.put(cell, kAir);
    fall.keep_from(g.ball.quad(g.top).middle() * g.ball.boundary(g.top.shell + 1) - side * 50.0);
    fall.edited(cut);
    fall.settle();
    CHECK(standing(g, next, kBark) < next.size() / 2);
}

TEST_CASE(cell_fall_takes_what_touches_only_by_an_edge_or_a_corner) {
    // Beside the top of a pillar but a cell higher, over nothing: no side joins
    // them.
    Ground g;
    for (std::uint32_t n = 1; n <= 4; ++n) g.put(g.up(n), kRock);
    const DeepCellId stray = g.beside(g.up(5), 0);
    g.put(stray, kBark);
    // One across a corner.
    DeepCellId corner = g.top;
    for (const std::size_t e : {0u, 1u}) corner = g.beside(corner, e);
    CHECK(corner != g.top && corner != g.beside(g.top, 0) && corner != g.beside(g.top, 1) && corner != g.beside(g.top, 2) &&
          corner != g.beside(g.top, 3));
    const DeepCellId across = Ground::over(corner, 3);
    g.put(across, kBark);
    // And one like it that something else holds.
    const DeepCellId held = g.beside(g.up(5), 1);
    g.put(held, kBark);
    const DeepCellId foot = g.beside(g.top, 1);
    const DeepCellId post = g.beside(foot, 1);  // on the other side of it
    for (std::uint32_t n = 1; n <= 5; ++n) g.put(Ground::over(post, n), kRock);
    g.dig(g.up(1));
    CHECK(g.fall.search(100'000).size() == 5);
    g.fall.settle();
    CHECK(g.at(across) == kAir && g.at(FallingPiece::down(across, 1)) == kBark);
    CHECK(g.at(stray) == kAir && g.at(FallingPiece::down(stray, 1)) == kBark);
    CHECK(g.at(held) == kBark);
}

namespace {

/// The cells of the ground's top within so much of a place, to two sides (m),
/// those turned by so much (radians).
std::vector<DeepCellId> floor_of(const Ground& g, double ahead, double aside, double long_m, double wide_m, double turned = 0.0) {
    const Vec3 up = g.ball.quad(g.top).middle(), side = a_side(g), other = cross(up, side);
    const Vec3 here = up * g.ball.boundary(g.top.shell + 1);
    const auto place = [&](const DeepCellId& id) {
        return g.ball.quad(id).middle() * g.ball.boundary(g.top.shell + 1) - here;
    };
    std::vector<DeepCellId> out, next{g.top};
    std::set<DeepCellId> seen{g.top};
    while (!next.empty()) {
        const DeepCellId cell = next.back();
        next.pop_back();
        const double x = dot(place(cell), side), y = dot(place(cell), other);
        if (x * x + y * y > 400.0) continue;
        const double u = (x - ahead) * std::cos(turned) + (y - aside) * std::sin(turned);
        const double v = (y - aside) * std::cos(turned) - (x - ahead) * std::sin(turned);
        if (std::abs(u) <= 0.5 * long_m && std::abs(v) <= 0.5 * wide_m) out.push_back(cell);
        for (std::size_t e = 0; e < 4; ++e) {
            if (seen.insert(g.beside(cell, e)).second) next.push_back(g.beside(cell, e));
        }
    }
    return out;
}

void build(Ground& g, const std::vector<DeepCellId>& floor, std::uint32_t from, std::uint32_t to, std::uint8_t contents) {
    for (const DeepCellId& cell : floor) {
        for (std::uint32_t n = from; n <= to; ++n) g.put(Ground::over(cell, n), contents);
    }
}

/// Takes the cells of some floors away and has it all fall. How far a piece
/// turned at most, and to where (level).
struct Fallen {
    double angle = 0.0;
    Vec3 ahead;
    std::size_t pieces = 0;            ///< at once, at most
    std::vector<FallingPiece> halves;  ///< the first two it broke into
};
Fallen take(Ground& g, const std::vector<DeepCellId>& floor, std::uint32_t from, std::uint32_t to) {
    std::vector<DeepCellId> cut;
    for (const DeepCellId& cell : floor) {
        for (std::uint32_t n = from; n <= to; ++n) cut.push_back(Ground::over(cell, n));
    }
    for (const DeepCellId& cell : cut) g.put(cell, kAir);
    g.fall.edited(cut);
    Fallen out;
    for (int i = 0; i < 5000 && !g.fall.still(); ++i) {
        (void)g.fall.search(500);
        (void)g.fall.step(1.0 / 60.0);
        out.pieces = std::max(out.pieces, g.fall.falling().size());
        if (out.halves.empty() && g.fall.falling().size() == 2) out.halves = g.fall.falling();
        for (const FallingPiece& piece : g.fall.falling()) {
            if (!piece.turn || piece.turn->angle < out.angle) continue;
            out.angle = piece.turn->angle;
            out.ahead = cross(piece.turn->axis, piece.turn->pivot.normalized());
        }
    }
    CHECK(g.fall.still());
    return out;
}

}  // namespace

TEST_CASE(cell_fall_turns_towers_and_walls_over) {
    // Of stone, 2.5 m wide and 14 high: cut through, it does not stay up.
    Ground tower;
    const std::vector<DeepCellId> foot = floor_of(tower, 0.0, 0.0, 2.5, 2.5);
    build(tower, foot, 1, 16, kRock);
    const Vec3 side = a_side(tower), up = tower.ball.quad(tower.top).middle();
    tower.fall.keep_from(up * tower.ball.boundary(tower.top.shell + 1) - side * 50.0);
    const Fallen fell = take(tower, foot, 1, 1);
    CHECK(fell.angle > 1.2 && dot(fell.ahead, side) > 0.9);
    std::size_t high = 0, all = 0;
    for (const auto& [cell, contents] : tower.cells) {
        if (contents != kRock || cell.shell <= tower.top.shell) continue;
        high += cell.shell > tower.top.shell + 5;
        ++all;
    }
    CHECK(high == 0 && all > foot.size() * 12 && all < foot.size() * 20);

    // A wall goes to one of its faces, not along it, wherever one looks from.
    Ground wall;
    const std::vector<DeepCellId> line = floor_of(wall, 0.0, 0.0, 12.0, 1.4);
    build(wall, line, 1, 9, kRock);
    wall.fall.keep_from(up * wall.ball.boundary(wall.top.shell + 1) - side * 50.0);
    const Fallen over = take(wall, line, 1, 1);
    CHECK(over.angle > 1.2 && std::abs(dot(over.ahead, side)) < 0.6);
}

TEST_CASE(cell_fall_leaves_the_squat_upright) {
    // As high as wide, it comes down a cell as it is.
    Ground g;
    const std::vector<DeepCellId> foot = floor_of(g, 0.0, 0.0, 6.0, 6.0);
    build(g, foot, 1, 7, kRock);
    const Fallen fell = take(g, foot, 1, 1);
    CHECK(fell.angle == 0.0 && fell.pieces == 1);
    for (const DeepCellId& cell : foot) {
        CHECK(g.at(Ground::over(cell, 6)) == kRock && g.at(Ground::over(cell, 7)) == kAir);
    }
}

TEST_CASE(cell_fall_turns_over_what_is_out_of_balance) {
    // A slab of wood two cells thick, held by a block of stone at one end. With the top
    // of that dug away it lands on what is left, and goes to where there is
    // nothing under it, whoever is there.
    Ground g;
    const Vec3 side = a_side(g), up = g.ball.quad(g.top).middle();
    const std::vector<DeepCellId> slab = floor_of(g, 0.0, 0.0, 12.0, 4.0);
    const std::vector<DeepCellId> block = floor_of(g, -4.5, 0.0, 3.0, 4.0);
    build(g, block, 1, 5, kRock);
    build(g, slab, 7, 8, kBark);
    build(g, block, 6, 6, kRock);
    g.fall.keep_from(up * g.ball.boundary(g.top.shell + 1) + side * 50.0);
    const Fallen fell = take(g, block, 6, 6);
    CHECK(fell.angle > 0.2 && dot(fell.ahead, side) > 0.8 && fell.pieces == 1);
    // Its far end is on the ground, or near.
    std::size_t low = 0;
    for (const DeepCellId& cell : floor_of(g, 4.0, 0.0, 6.0, 4.0)) {
        for (std::uint32_t n = 1; n <= 3; ++n) low += g.at(Ground::over(cell, n)) == kBark;
    }
    CHECK(low > 0);
}

TEST_CASE(cell_fall_breaks_what_stops_hard) {
    // A tower cut through at its foot: of stone it breaks as it hits the
    // ground, of wood it does not.
    for (const bool stone : {true, false}) {
        Ground g;
        const std::vector<DeepCellId> foot = floor_of(g, 0.0, 0.0, 2.5, 2.5);
        build(g, foot, 1, 16, stone ? kRock : kBark);
        const Fallen fell = take(g, foot, 1, 1);
        CHECK(fell.angle > 1.2 && (stone ? fell.pieces >= 2 : fell.pieces == 1));
    }
    // With a course of stone in the wood, there and nowhere else.
    Ground g;
    const std::vector<DeepCellId> foot = floor_of(g, 0.0, 0.0, 2.5, 2.5);
    build(g, foot, 1, 16, kBark);
    build(g, foot, 7, 7, kRock);
    const Fallen fell = take(g, foot, 1, 1);
    CHECK(fell.pieces == 2 && fell.halves.size() == 2);
    if (fell.halves.size() != 2) return;
    std::uint32_t top = 0, bottom = 0xFFFFFFFFu;
    for (const FallingPiece::Part& part : fell.halves[0].parts) top = std::max(top, part.cell.shell);
    for (const FallingPiece::Part& part : fell.halves[1].parts) bottom = std::min(bottom, part.cell.shell);
    CHECK(top + 1 == bottom && (top == g.top.shell + 6 || top == g.top.shell + 7));
    CHECK(fell.halves[0].parts.size() + fell.halves[1].parts.size() == foot.size() * 15);
    // They lie apart.
    std::set<DeepCellId> lie;
    for (const auto& [cell, contents] : g.cells) {
        if (cell.shell > g.top.shell && contents != kAir) lie.insert(cell);
    }
    std::size_t largest = 0;
    const std::size_t all = lie.size();
    while (!lie.empty()) {
        std::vector<DeepCellId> next{*lie.begin()};
        lie.erase(lie.begin());
        std::size_t size = 0;
        while (!next.empty()) {
            const DeepCellId cell = next.back();
            next.pop_back();
            ++size;
            std::vector<DeepCellId> around{Ground::over(cell, 1), FallingPiece::down(cell, 1)};
            for (std::size_t e = 0; e < 4; ++e) around.push_back(g.beside(cell, e));
            for (const DeepCellId& other : around) {
                if (lie.erase(other) > 0) next.push_back(other);
            }
        }
        largest = std::max(largest, size);
    }
    CHECK(all > foot.size() * 12 && largest < all * 3 / 4);
}

TEST_CASE(cell_fall_breaks_what_sticks_out) {
    // The slab of cell_fall_turns_over_what_is_out_of_balance(), of stone: what
    // is past the block breaks off and comes straight down; what is on it stays.
    Ground g;
    const std::vector<DeepCellId> slab = floor_of(g, 0.0, 0.0, 12.0, 4.0);
    const std::vector<DeepCellId> block = floor_of(g, -4.5, 0.0, 3.0, 4.0);
    build(g, block, 1, 5, kRock);
    build(g, slab, 7, 8, kRock);
    build(g, block, 6, 6, kRock);
    const Fallen fell = take(g, block, 6, 6);
    CHECK(fell.pieces >= 2);
    std::size_t on = 0, down = 0;
    for (const DeepCellId& cell : block) on += g.at(Ground::over(cell, 6)) == kRock;
    for (const DeepCellId& cell : floor_of(g, 3.0, 0.0, 5.0, 4.0)) down += g.at(Ground::over(cell, 1)) == kRock;
    CHECK(on > block.size() / 2 && down > 10);

    // Over a gap, held at both ends, it breaks in the gap.
    Ground bridge;
    const std::vector<DeepCellId> deck = floor_of(bridge, 0.0, 0.0, 16.0, 3.0);
    std::vector<DeepCellId> ends = floor_of(bridge, -6.5, 0.0, 3.0, 3.0);
    const std::vector<DeepCellId> other = floor_of(bridge, 6.5, 0.0, 3.0, 3.0);
    ends.insert(ends.end(), other.begin(), other.end());
    build(bridge, ends, 1, 5, kRock);
    build(bridge, deck, 6, 7, kRock);
    CHECK(take(bridge, ends, 5, 5).pieces >= 2);
    std::size_t still = 0;
    for (const DeepCellId& cell : floor_of(bridge, 0.0, 0.0, 2.0, 3.0)) still += bridge.at(Ground::over(cell, 5)) == kRock;
    CHECK(still == 0);
}

namespace {

/// A step of rock at one side of the ground's top, so many cells high, and what
/// sticks out of its top, as thick as given, so far (m). How many cells that are
/// past the step stay up.
double stays_out(double out_m, std::uint32_t thick, std::uint8_t contents, bool both_ends = false) {
    Ground g;
    const std::vector<DeepCellId> step = floor_of(g, -6.0, 0.0, 6.0, 8.0);
    build(g, step, 1, 9, kRock);
    if (both_ends) build(g, floor_of(g, out_m, 0.0, 6.0, 8.0), 1, 9, kRock);
    std::vector<DeepCellId> past;
    for (const DeepCellId& cell : floor_of(g, -3.0 + 0.5 * out_m, 0.0, out_m, 5.0)) {
        for (std::uint32_t n = 0; n < thick; ++n) past.push_back(Ground::over(cell, 6 + n));
    }
    std::erase_if(past, [&](const DeepCellId& cell) { return g.at(cell) != kAir; });
    for (const DeepCellId& cell : past) g.put(cell, contents);
    g.fall.edited(past);
    g.fall.settle();
    const auto up = std::ranges::count_if(past, [&](const DeepCellId& cell) { return g.at(cell) == contents; });
    return static_cast<double>(up) / static_cast<double>(past.size());
}

constexpr auto kSoil = static_cast<std::uint8_t>(DeepMaterial::Soil);

}  // namespace

TEST_CASE(cell_fall_lets_down_what_sticks_out_too_far) {
    // A cell thick: by hand, rock bears some 10 m, wood 40, and soil 0.7.
    CHECK(stays_out(5.0, 1, kRock) == 1.0);
    CHECK(stays_out(15.0, 1, kRock) < 0.5);
    CHECK(stays_out(15.0, 1, kBark) == 1.0);
    CHECK(stays_out(3.0, 1, kSoil) < 0.7);
    // Thicker, it bears more.
    CHECK(stays_out(15.0, 4, kRock) == 1.0);
}

TEST_CASE(cell_fall_lets_down_a_roof_too_wide) {
    // Held at both ends, it bears twice as far as at one.
    CHECK(stays_out(14.0, 1, kRock, true) == 1.0);
    // Of soil three cells thick, not 6 m.
    CHECK(stays_out(6.0, 3, kSoil, true) < 0.7);
    CHECK(stays_out(1.2, 3, kSoil, true) == 1.0);
}

TEST_CASE(cell_fall_crumbles_a_neck_too_thin) {
    // A block of rock on one cell in its middle stands; on one at its edge, it
    // breaks it and comes down.
    const auto falls = [](double aside, std::uint8_t contents, std::uint32_t high) {
        Ground g;
        const std::vector<DeepCellId> block = floor_of(g, 0.0, 0.0, 6.0, 6.0);
        const std::vector<DeepCellId> neck = floor_of(g, aside, 0.0, 0.9, 0.9);
        build(g, block, 3, 2 + high, contents);
        const DeepCellId foot = neck.front();
        g.put(Ground::over(foot, 1), contents);
        g.put(Ground::over(foot, 2), contents);
        g.fall.edited(std::vector<DeepCellId>{Ground::over(foot, 1), Ground::over(foot, 2)});
        g.fall.settle();
        return g.at(Ground::over(block.front(), 2 + high)) == kAir;
    };
    CHECK(!falls(0.0, kRock, 6));
    CHECK(falls(-2.5, kRock, 6));
}

TEST_CASE(cell_fall_leaves_a_roof_too_wide_to_follow) {
    // A thick roof on walls far away, and a thin pillar in its middle: its weight
    // is not all for the pillar, though the walls are too far to be looked at.
    Ground g;
    const double wide = 44.0;
    const std::vector<DeepCellId> roof = floor_of(g, 0.0, 0.0, wide, wide);
    build(g, roof, 5, 9, kRock);
    for (const double side : {-1.0, 1.0}) {
        build(g, floor_of(g, side * 0.5 * wide, 0.0, 4.0, wide), 1, 9, kRock);
        build(g, floor_of(g, 0.0, side * 0.5 * wide, wide, 4.0), 1, 9, kRock);
    }
    const DeepCellId foot = floor_of(g, 0.0, 0.0, 0.9, 0.9).front();
    for (std::uint32_t n = 1; n < 5; ++n) g.put(Ground::over(foot, n), kRock);
    CHECK(roof.size() > 1500);
    const DeepCellId beside = floor_of(g, 3.0, 0.0, 0.9, 0.9).front();
    g.fall.edited(std::vector<DeepCellId>{Ground::over(beside, 4), Ground::over(beside, 5)});
    g.fall.settle();
    CHECK(std::ranges::all_of(roof, [&](const DeepCellId& cell) { return g.at(Ground::over(cell, 9)) == kRock; }));
}

TEST_CASE(turned_cells_keep_the_shape_of_a_block) {
    // A block 6 m wide and 5 high, turned some: how much of what it takes up is
    // not in its cells, or is in them and should not, of its volume.
    Ground g;
    const Vec3 up = g.ball.quad(g.top).middle(), side = cross(up, Vec3{0.0, 0.0, 1.0}).normalized(), ahead = cross(side, up);
    const Vec3 foot = up * g.ball.boundary(g.top.shell + 20);
    std::set<DeepCellId> was;
    for (double x = -3.0; x <= 3.0; x += 0.2) {
        for (double y = -3.0; y <= 3.0; y += 0.2) {
            for (double z = 0.1; z < 5.0; z += 0.4) was.insert(*g.ball.locate(foot + side * x + ahead * y + up * z));
        }
    }
    FallingPiece piece;
    for (const DeepCellId& cell : was) piece.parts.push_back({cell, kRock});
    // With whole cells, seven of them wide, it is 0.229, 0.202 and 0.196.
    for (const auto& [degrees, most] : {std::pair{14.0, 0.24}, {35.0, 0.215}, {60.0, 0.21}}) {
        const Turn turn{foot, ahead, degrees * 3.14159265 / 180.0, 0.0};
        std::set<DeepCellId> is;
        for (const FallingPiece::Part& part : turned_cells(g.ball, piece, turn)) is.insert(part.cell);
        std::size_t both = 0, lost = 0, more = 0;
        constexpr double kStep = 0.27;
        for (double x = -9.0; x < 9.0; x += kStep) {
            for (double y = -5.0; y < 5.0; y += kStep) {
                for (double z = -6.0; z < 9.0; z += kStep) {
                    const Vec3 at = foot + side * x + ahead * y + up * z;
                    const bool should = was.contains(*g.ball.locate(turn.turned(at, -turn.angle)));
                    const DeepCellId cell = *g.ball.locate(at);
                    const bool does = is.contains(cell);
                    both += should && does;
                    lost += should && !does;
                    more += does && !should;
                }
            }
        }
        const auto all = static_cast<double>(both + lost);
        CHECK(static_cast<double>(lost + more) < most * all);
        CHECK_NEAR(static_cast<double>(more), static_cast<double>(lost), 0.02 * all);
    }
}

namespace {

/// Just over the ground, some metres to a side.
Vec3 over_ground(const Ground& g, const Vec3& side, double m) {
    const Vec3 up = g.ball.quad(g.top).middle();
    return (up * g.ball.boundary(g.top.shell + 1) + side * m).normalized() * (g.ball.boundary(g.top.shell + 1) + 0.1);
}

}  // namespace

TEST_CASE(cell_fall_blasts_a_crater_by_what_is_there) {
    constexpr auto kSoil = static_cast<std::uint8_t>(DeepMaterial::Soil);
    // Of the ground, by the charge and by its material.
    const auto dug = [&](std::uint8_t of, double kg) {
        Matters matters = deep_material_matters();
        matters[kRock] = matters[of];
        Ground g;
        const CellFall fall{g.ball, [&](const DeepCellId& id) { return g.natural(id); },
                            [](std::span<const CellEdit>) {}, matters};
        const Vec3 place = over_ground(g, a_side(g), 0.0);
        const std::vector<DeepCellId> cells = fall.crater(place, kg);
        double volume = 0.0;
        for (const DeepCellId& cell : cells) {
            const std::array<Vec3, 4> t = g.ball.quad(cell).at;
            const double r = g.ball.boundary(cell.shell);
            volume += 0.5 * cross(t[2] - t[0], t[3] - t[1]).length() * r * r * g.ball.shell_thickness();
            CHECK((t[0] * r - place).length() < 12.0);
        }
        return volume;
    };
    const double soil = dug(kSoil, 50.0), rock = dug(kRock, 50.0), more = dug(kSoil, 400.0);
    // Half a ball of some 2.9 m, and one of 1.5; eight times the charge, twice as wide.
    CHECK(soil > 25.0 && soil < 75.0);
    CHECK(rock > 2.0 && rock < 0.3 * soil);
    CHECK(more > 5.0 * soil && more < 11.0 * soil);
    Ground g;
    CHECK(g.fall.crater(over_ground(g, a_side(g), 0.0), 0.0).empty());
    CHECK(g.fall.crater(Vec3{}, std::nan("")).empty());
    // Nothing else is taken, nor is anything left to do.
    const std::vector<DeepCellId> cells = g.fall.explode(over_ground(g, a_side(g), 0.0), 50.0);
    CHECK(!cells.empty() && !g.fall.searched());
    for (const DeepCellId& cell : cells) CHECK(g.at(cell) == kAir);
    g.fall.settle();
    CHECK(g.fall.still());
    for (const auto& [cell, contents] : g.cells) {
        // But for what was thrown out of it, that lies around.
        CHECK(std::ranges::binary_search(cells, cell) || contents == kRock);
    }
}

TEST_CASE(cell_fall_blasts_spare_what_is_behind_stone) {
    // Soil at one side bare, at the other behind a wall of stone.
    constexpr auto kSoil = static_cast<std::uint8_t>(DeepMaterial::Soil);
    Ground g;
    const Vec3 side = a_side(g);
    std::vector<DeepCellId> bare, behind;
    for (double y = -1.0; y <= 1.0; y += 0.3) {
        const Vec3 up = g.ball.quad(g.top).middle(), across = cross(up, side) * y;
        for (double x = 0.8; x <= 2.0; x += 0.3) {
            for (std::uint32_t n = 1; n <= 3; ++n) {
                g.put(Ground::over(ground_at(g, (side * x + across).normalized(), std::hypot(x, y)), n), kRock);
            }
        }
        for (double x = 2.6; x <= 3.2; x += 0.3) {
            behind.push_back(Ground::over(ground_at(g, (side * x + across).normalized(), std::hypot(x, y)), 1));
            bare.push_back(Ground::over(ground_at(g, (side * -x + across).normalized(), std::hypot(x, y)), 1));
        }
    }
    for (const auto* cells : {&bare, &behind}) {
        for (const DeepCellId& cell : *cells) {
            if (g.at(cell) == kAir) g.put(cell, kSoil);
        }
    }
    const std::vector<DeepCellId> crater = g.fall.crater(over_ground(g, side, 0.0), 50.0);
    const auto taken = [&](const std::vector<DeepCellId>& of) {
        return std::ranges::count_if(of, [&](const DeepCellId& c) { return std::ranges::binary_search(crater, c); });
    };
    CHECK(taken(bare) > 2 * taken(behind));
}

TEST_CASE(cell_fall_blasts_push_over_what_stands) {
    struct Case {
        double kg;
        bool falls;
    };
    // A wall of stone 8 m away, a cell or so thick: out, by its foot, or it stands.
    for (const Case& c : {Case{2.0, false}, Case{500.0, true}}) {
        Ground g;
        const Vec3 side = a_side(g), up = g.ball.quad(g.top).middle();
        const Vec3 along = cross(up, side);
        std::set<DeepCellId> wall;
        for (double y = -3.0; y <= 3.0; y += 0.2) {
            for (double x = 7.8; x <= 8.4; x += 0.2) {
                const DeepCellId foot = ground_at(g, (side * x + along * y).normalized(), std::hypot(x, y));
                for (std::uint32_t n = 1; n <= 7; ++n) wall.insert(Ground::over(foot, n));
            }
        }
        for (const DeepCellId& cell : wall) g.put(cell, kRock);
        // Who watches is behind it: it goes away from the blast all the same.
        g.fall.keep_from(over_ground(g, side, 30.0));
        (void)g.fall.explode(over_ground(g, side, 0.0), c.kg);
        double angle = 0.0;
        Vec3 ahead;
        for (int i = 0; i < 5000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
            for (const FallingPiece& piece : g.fall.falling()) {
                if (piece.motion != FallingPiece::Motion::Turns || piece.turn->angle < angle) continue;
                angle = piece.turn->angle;
                ahead = cross(piece.turn->axis, piece.turn->pivot.normalized());
            }
        }
        CHECK(g.fall.still());
        const std::size_t left = standing(g, wall, kRock);
        CHECK(c.falls ? left < wall.size() / 2 : left == wall.size());
        CHECK(!c.falls || (angle > 0.8 && dot(ahead, side) > 0.8));
    }
}

TEST_CASE(cell_fall_blasts_fell_trees_away) {
    Ground g;
    plant(g, 12, true);
    const Vec3 side = a_side(g);
    const Vec3 up = g.ball.quad(g.top).middle(), foot = up * g.ball.boundary(g.top.shell + 1);
    // Its foot goes with the crater.
    g.fall.keep_from(foot + side * 30.0);
    (void)g.fall.explode(over_ground(g, side, -1.5), 100.0);
    g.fall.settle();
    CHECK(g.fall.still());
    double away = 0.0;
    std::size_t wood = 0, high = 0;
    for (const auto& [cell, contents] : g.cells) {
        if (contents != kBark) continue;
        away += dot(g.ball.quad(cell).middle() * g.ball.boundary(cell.shell) - foot, side);
        high += cell.shell > g.top.shell + 6;
        ++wood;
    }
    CHECK(wood > 20 && high < wood / 4 && away > 0.0);
}

TEST_CASE(cell_fall_blasts_throw_what_they_dig) {
    Ground g;
    const Vec3 side = a_side(g), place = over_ground(g, side, 0.0);
    const std::vector<DeepCellId> crater = g.fall.explode(place, 500.0);
    const std::size_t thrown = g.fall.flying();
    CHECK(thrown > 5 && thrown <= CellFall::kMostThrown && !g.fall.still());
    std::size_t parts = 0;
    for (const FallingPiece& piece : g.fall.falling()) {
        CHECK(piece.motion == FallingPiece::Motion::Flies);
        const Vec3 up = piece.turn->pivot.normalized();
        CHECK(dot(piece.flight->velocity, up) > 0.0);
        for (const FallingPiece::Part& part : piece.parts) {
            CHECK(std::ranges::binary_search(crater, part.cell) && part.contents == kRock);
            ++parts;
        }
    }
    CHECK(parts >= thrown && parts < crater.size());
    // Up, and down again, outside the crater most of them, on the ground.
    double high = 0.0;
    std::size_t landed = 0, lies = 0, outside = 0;
    for (int i = 0; i < 2'000 && !g.fall.still(); ++i) {
        (void)g.fall.search(500);
        for (const FallingPiece& piece : g.fall.step(1.0 / 60.0)) {
            if (!piece.flight) continue;  // what slips into the crater after them
            ++landed;
            for (const FallingPiece::Part& part : piece.landed) {
                CHECK(g.at(part.cell) == kRock && g.at(FallingPiece::down(part.cell, 1)) == kRock);
                ++lies;
                outside += part.cell.shell > g.top.shell;
            }
        }
        for (const FallingPiece& piece : g.fall.falling()) {
            if (!piece.flight) continue;
            high = std::max(high, dot(piece.flight->flown, piece.turn->pivot.normalized()));
            // On the grid, as many whole cells as it has, each of its own, about where it is.
            const std::vector<FallingPiece::Part> in = flown_cells(g.ball, piece);
            std::set<DeepCellId> each;
            for (const FallingPiece::Part& part : in) {
                each.insert(part.cell);
                const Vec3 at = g.ball.quad(part.cell).middle() * g.ball.boundary(part.cell.shell);
                CHECK(part.contents == kRock && (at - piece.turn->pivot - piece.flight->flown).length() < 6.0);
            }
            CHECK(in.size() == piece.parts.size() && each.size() == in.size());
        }
    }
    CHECK(g.fall.still() && landed == thrown && lies == parts);
    CHECK(high > 2.0 && high < 40.0 && 2 * outside > parts);
}

TEST_CASE(cell_fall_stops_what_is_thrown_against_a_wall) {
    Ground g;
    // A ring of stone too high to fly over and too thick to fall: none gets past it.
    const Vec3 side = a_side(g), up = g.ball.quad(g.top).middle(), across = cross(up, side);
    for (double x = -13.0; x <= 13.0; x += 0.3) {
        for (double y = -13.0; y <= 13.0; y += 0.3) {
            const double m = std::hypot(x, y);
            if (m < 9.0 || m > 13.0) continue;
            const DeepCellId foot = ground_at(g, (side * x + across * y).normalized(), m);
            for (std::uint32_t n = 1; n <= 45; ++n) g.put(Ground::over(foot, n), kRock);
        }
    }
    const Vec3 place = over_ground(g, side, 0.0);
    (void)g.fall.explode(place, 100.0);
    CHECK(g.fall.flying() > 0);
    std::size_t lies = 0, most = 0;
    for (int i = 0; i < 3'000 && g.fall.flying() > 0; ++i) {
        (void)g.fall.search(500);
        for (const FallingPiece& piece : g.fall.step(1.0 / 60.0)) {
            if (!piece.flight) continue;
            for (const FallingPiece::Part& part : piece.landed) {
                CHECK((g.ball.quad(part.cell).middle() * g.ball.boundary(part.cell.shell) - place).length() < 13.0);
                ++lies;
            }
        }
        most = std::max(most, g.fall.falling().size() - g.fall.flying());
    }
    CHECK(g.fall.flying() == 0 && lies > 0 && most == 0);
}

TEST_CASE(cell_fall_brings_down_what_thrown_blocks_hit) {
    // Poles a cell wide all around, of a stone so heavy that the air of the
    // blast does not move them: only what it throws does.
    Matters heavy = deep_material_matters();
    heavy[kRock].density = 30.0;
    for (const bool throws : {false, true}) {
        Ground g(heavy);
        const Vec3 side = a_side(g), across = cross(g.ball.quad(g.top).middle(), side);
        std::set<DeepCellId> poles;
        for (int k = 0; k < 20; ++k) {
            const double a = 0.1 * std::numbers::pi * k;
            poles.merge(pillar(g, ground_at(g, side * std::cos(a) + across * std::sin(a), 8.0), 0, 6, kRock));
        }
        const Vec3 place = over_ground(g, side, 0.0);
        const std::vector<DeepCellId> crater = g.fall.crater(place, 100.0);
        const std::vector<FallingPiece::Part> held = g.fall.held_in(crater);
        for (const DeepCellId& cell : crater) g.put(cell, kAir);
        g.fall.edited(crater);
        g.fall.exploded(place, 100.0, throws ? std::span(held) : std::span<const FallingPiece::Part>{});
        bool turned = false;
        for (int i = 0; i < 5'000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
            turned = turned || std::ranges::any_of(g.fall.falling(), [](const FallingPiece& piece) {
                return piece.motion == FallingPiece::Motion::Turns;
            });
        }
        CHECK(g.fall.still() && turned == throws);
        CHECK((standing(g, poles, kRock) < poles.size()) == throws);
    }
}

namespace {

/// Two walls with floors between them, a cell thick, at some heights.
std::vector<DeepCellId> storeys(Ground& g, std::initializer_list<std::uint32_t> floors, std::uint8_t contents) {
    const std::vector<DeepCellId> deck = floor_of(g, 0.0, 0.0, 8.0, 4.0);
    for (const double aside : {-5.0, 5.0}) build(g, floor_of(g, aside, 0.0, 2.5, 4.0), 1, std::max(floors), contents);
    for (const std::uint32_t floor : floors) build(g, deck, floor, floor, contents);
    return deck;
}

std::size_t left_of(const Ground& g, const std::vector<DeepCellId>& deck, std::uint32_t floor, std::uint8_t contents) {
    return static_cast<std::size_t>(
        std::ranges::count_if(deck, [&](const DeepCellId& c) { return g.at(Ground::over(c, floor)) == contents; }));
}

}  // namespace

TEST_CASE(cell_fall_goes_through_floors_that_do_not_bear_it) {
    // A block of stone falls so many cells on the highest of three floors.
    struct Case {
        std::uint8_t of;
        double wide_m;
        std::uint32_t drop;
        bool through;
    };
    for (const Case& c : {Case{kRock, 1.0, 1, false}, Case{kRock, 1.0, 10, true}, Case{kRock, 3.0, 4, true},
                          Case{kBark, 1.0, 10, false}, Case{kBark, 3.0, 4, false}}) {
        Ground g;
        const std::vector<DeepCellId> deck = storeys(g, {4u, 8u, 12u}, c.of);
        const std::vector<DeepCellId> block = floor_of(g, 0.0, 0.0, c.wide_m, c.wide_m);
        build(g, block, 13 + c.drop, 13 + c.drop, kRock);
        g.put(Ground::over(block.front(), 12 + c.drop), c.of);
        g.dig(Ground::over(block.front(), 12 + c.drop));
        std::size_t most = 0;
        for (int i = 0; i < 5'000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
            most = std::max(most, g.fall.falling().size());
        }
        CHECK(g.fall.still() && (most > 1) == c.through);
        // A hole in each, as wide as the block, and the rest of them stays.
        for (const std::uint32_t floor : {4u, 8u, 12u}) {
            const std::size_t left = left_of(g, deck, floor, c.of);
            CHECK(c.through ? left + block.size() <= deck.size() && 2 * left > deck.size() : left == deck.size());
        }
        const std::size_t down = left_of(g, block, 1, kRock);
        CHECK(c.through ? down == block.size() : down == 0);
    }
}

TEST_CASE(cell_fall_crushes_the_tops_of_walls) {
    // Two cells of stone fall so far on a wall 2.5 m thick, or on ground: from
    // low it bears them, from high its top is crushed, but never its foot.
    struct Case {
        std::uint8_t of;
        std::uint32_t drop;
        bool crushed;
    };
    for (const Case& c : {Case{kRock, 1, false}, Case{kRock, 9, true}, Case{kBark, 1, false}}) {
        Ground g;
        const std::vector<DeepCellId> wall = floor_of(g, 0.0, 0.0, 2.0, 5.0);
        build(g, wall, 1, 8, c.of);
        build(g, wall, 9 + c.drop, 10 + c.drop, kRock);
        g.put(Ground::over(wall.front(), 8 + c.drop), kRock);
        g.dig(Ground::over(wall.front(), 8 + c.drop));
        for (int i = 0; i < 5'000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
        }
        CHECK(g.fall.still());
        std::size_t high = 0;  // of the wall and what fell, how much is left
        for (std::uint32_t n = 1; n <= 20; ++n) high += left_of(g, wall, n, c.of) + (c.of == kRock ? 0 : left_of(g, wall, n, kRock));
        CHECK(c.crushed ? high < 9 * wall.size() : high == 10 * wall.size());
        for (std::uint32_t n = 1; n <= 2; ++n) CHECK(left_of(g, wall, n, c.of) == wall.size());
    }
}

TEST_CASE(cell_fall_has_trees_sink_roofs) {
    // A tree of 20 cells beside a house 7 m wide: closed, or only a roof on
    // posts; of stone, or of wood, that holds it.
    struct Case {
        std::uint8_t of;
        bool closed;
        std::uint32_t high;
        double turned = 0.0;  ///< hit at a corner
    };
    for (const Case& c : {Case{kRock, true, 3}, Case{kRock, true, 5}, Case{kRock, true, 4, 0.5}, Case{kRock, true, 4, 0.8},
                          Case{kRock, false, 3}, Case{kBark, true, 3}}) {
        Ground g;
        plant(g, 20, true);
        const std::vector<DeepCellId> roof = floor_of(g, 10.5, 0.0, 7.0, 7.0, c.turned);
        const std::vector<DeepCellId> in = floor_of(g, 10.5, 0.0, 5.0, 5.0, c.turned);
        std::vector<DeepCellId> walls;
        if (c.closed) {
            std::ranges::copy_if(roof, std::back_inserter(walls),
                                 [&](const DeepCellId& cell) { return std::ranges::find(in, cell) == in.end(); });
        } else {
            for (const double x : {7.5, 13.5}) {
                for (const double y : {-3.0, 3.0}) std::ranges::copy(floor_of(g, x, y, 1.4, 1.4), std::back_inserter(walls));
            }
        }
        build(g, walls, 1, c.high, c.of);
        build(g, roof, c.high + 1, c.high + 1, c.of);
        std::set<DeepCellId> over, under;
        for (const DeepCellId& cell : roof) over.insert(Ground::over(cell, c.high + 1));
        for (const DeepCellId& cell : walls) {
            for (std::uint32_t n = 1; n <= c.high; ++n) under.insert(Ground::over(cell, n));
        }
        fell(g, a_side(g));
        for (int i = 0; i < 5'000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
        }
        CHECK(g.fall.still());
        const std::size_t left = standing(g, over, c.of);
        // Of the walls, only some of their tops at most.
        CHECK(c.of == kBark ? left == over.size() : left + 5 <= over.size() && 2 * left > over.size());
        CHECK(standing(g, under, c.of) * 20 >= under.size() * 19);
    }
}

TEST_CASE(cell_fall_lands_thrown_blocks_through_a_roof) {
    for (const std::uint8_t of : {kRock, kBark}) {
        Ground g;
        const std::vector<DeepCellId> deck = storeys(g, {4u}, of);
        // As if blown up in the air over it.
        std::vector<FallingPiece::Part> held;
        for (const DeepCellId& cell : floor_of(g, 0.0, 0.0, 3.0, 2.0)) held.push_back({Ground::over(cell, 18), kRock});
        g.fall.exploded(over_ground(g, a_side(g), 0.0) + g.ball.quad(g.top).middle() * 14.0, 0.01, held);
        CHECK(g.fall.flying() > 0);
        for (int i = 0; i < 5'000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
        }
        CHECK(g.fall.still());
        const std::size_t left = left_of(g, deck, 4, of);
        CHECK(of == kBark ? left == deck.size() : left < deck.size() && 2 * left > deck.size());
    }
}

TEST_CASE(cell_fall_lands_thrown_blocks_on_walls) {
    // On the top of one, from high over it: that gives if it is of stone.
    for (const std::uint8_t of : {kRock, kBark}) {
        Ground g;
        const std::vector<DeepCellId> wall = floor_of(g, 0.0, 0.0, 2.0, 7.0);
        build(g, wall, 1, 6, of);
        std::vector<FallingPiece::Part> held;
        for (const DeepCellId& cell : wall) held.push_back({Ground::over(cell, 26), kRock});
        g.fall.exploded(over_ground(g, a_side(g), 0.0) + g.ball.quad(g.top).middle() * 20.0, 0.001, held);
        CHECK(g.fall.flying() > 0);
        for (int i = 0; i < 5'000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
        }
        CHECK(g.fall.still());
        std::size_t left = 0;
        for (std::uint32_t n = 1; n <= 6; ++n) {
            left += static_cast<std::size_t>(std::ranges::count_if(wall, [&](const DeepCellId& c) { return g.at(Ground::over(c, n)) != kAir; }));
        }
        CHECK(of == kBark ? left == 6 * wall.size() : left < 6 * wall.size());
        CHECK(left_of(g, wall, 1, of) == wall.size());
    }
}

TEST_CASE(cell_fall_blasts_lift_roofs) {
    // A charge in a house 7 m wide: shut in, its gas has the roof of stone off;
    // a small one has not, nor any if it is open all around, or of wood.
    struct Case {
        std::uint8_t of;
        double kg;
        bool shut;
        bool lifts;
    };
    for (const Case& c : {Case{kRock, 0.5, true, false}, Case{kRock, 10.0, true, true}, Case{kRock, 60.0, true, true},
                          Case{kRock, 10.0, false, false}, Case{kBark, 10.0, true, false}}) {
        Ground g;
        const std::vector<DeepCellId> roof = floor_of(g, 0.0, 0.0, 7.0, 7.0), in = floor_of(g, 0.0, 0.0, 5.0, 5.0);
        std::vector<DeepCellId> walls;
        if (c.shut) {
            std::ranges::copy_if(roof, std::back_inserter(walls),
                                 [&](const DeepCellId& cell) { return std::ranges::find(in, cell) == in.end(); });
        } else {
            for (const double x : {-3.0, 3.0}) {
                for (const double y : {-3.0, 3.0}) std::ranges::copy(floor_of(g, x, y, 1.4, 1.4), std::back_inserter(walls));
            }
        }
        build(g, walls, 1, 4, c.of);
        build(g, roof, 5, 5, c.of);
        (void)g.fall.explode(over_ground(g, a_side(g), 0.0), c.kg);
        double rises = 0.0;
        for (int i = 0; i < 5'000 && !g.fall.still(); ++i) {
            (void)g.fall.search(500);
            (void)g.fall.step(1.0 / 60.0);
            for (const FallingPiece& piece : g.fall.falling()) {
                const std::uint32_t shell = piece.parts.front().cell.shell;
                if (piece.flight && shell == g.top.shell + 5) rises = std::max(rises, dot(piece.flight->flown, piece.turn->pivot.normalized()));
            }
        }
        CHECK(g.fall.still());
        const std::size_t left = left_of(g, roof, 5, c.of);
        CHECK(c.lifts ? 3 * left < 2 * roof.size() && rises > 0.5 : left == roof.size());
    }
}

TEST_CASE(cell_fall_blasts_knock_floors_down) {
    // On the higher of two floors, with a wall all around it and a roof: that
    // under it goes down, and the ground under a charge on it stays as dug.
    Ground g;
    const std::vector<DeepCellId> all = floor_of(g, 0.0, 0.0, 9.0, 9.0), in = floor_of(g, 0.0, 0.0, 7.0, 7.0);
    std::vector<DeepCellId> walls;
    std::ranges::copy_if(all, std::back_inserter(walls),
                         [&](const DeepCellId& cell) { return std::ranges::find(in, cell) == in.end(); });
    build(g, walls, 1, 10, kRock);
    for (const std::uint32_t floor : {5u, 11u}) build(g, all, floor, floor, kRock);
    const std::vector<DeepCellId> crater = g.fall.explode(over_ground(g, a_side(g), 0.0) + g.ball.quad(g.top).middle() * 6.5, 10.0);
    const auto dug = static_cast<std::size_t>(
        std::ranges::count_if(crater, [&](const DeepCellId& c) { return c.shell == g.top.shell + 5; }));
    g.fall.settle();
    CHECK(left_of(g, in, 5, kRock) + dug < in.size() / 2);
    CHECK(left_of(g, in, 1, kRock) > in.size() / 2);
    for (const DeepCellId& cell : all) CHECK(g.at(cell) == kRock);
}

TEST_CASE(cell_fall_throws_wood_to_float_and_stone_to_sink) {
    for (const std::uint8_t of : {kBark, kRock}) {
        Ground g;
        g.sea = g.top.shell + 6;
        const Vec3 side = a_side(g);
        // A raft on the water, of which some is blown up.
        for (double x = -3.0; x <= 3.0; x += 0.3) {
            for (double y = -3.0; y <= 3.0; y += 0.3) {
                const Vec3 to = side * x + cross(g.ball.quad(g.top).middle(), side) * y;
                g.put(Ground::over(ground_at(g, to.normalized(), to.length()), 7), of);
            }
        }
        (void)g.fall.explode(over_ground(g, side, 0.0) + g.ball.quad(g.top).middle() * 6.0, 20.0);
        std::size_t lies = 0;
        for (int i = 0; i < 5'000 && g.fall.flying() > 0; ++i) {
            (void)g.fall.search(500);
            for (const FallingPiece& piece : g.fall.step(1.0 / 60.0)) {
                if (!piece.flight) continue;
                for (const FallingPiece::Part& part : piece.landed) {
                    CHECK(of == kBark ? part.cell.shell >= g.sea : part.cell.shell < g.sea);
                    ++lies;
                }
            }
        }
        CHECK(g.fall.flying() == 0 && lies > 0);
    }
}

TEST_CASE(cell_locator_finds_as_the_ball_does) {
    // One place after another, near and far, on the corners and the sides too.
    for (const int depth : {12, 45, 52}) {
        const DeepBall ball{{.radius = 6.371e6, .depth = depth}};
        fall::Locator locator(ball);
        Random random(3);
        Vec3 place = Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6;
        for (int i = 0; i < 20'000; ++i) {
            const double far = i % 500 == 0 ? 1e6 : i % 20 == 0 ? 300.0 : 0.5;
            const auto by = [&] { return (random.uniform(-0.5, 0.5)) * far; };
            place = (place + Vec3{by(), by(), by()}).normalized() * (6.37e6 + by() * 1e-3);
            const auto cell = ball.locate(place);
            CHECK(locator.locate(place) == cell);
            if (!cell || i % 10 != 0) continue;
            const SphericalQuad quad = ball.quad(*cell);
            for (std::size_t k = 0; k < 4; ++k) {
                const Vec3 corner = quad.at[k] * 6.37e6, side = (quad.at[k] + quad.at[(k + 1) % 4]).normalized() * 6.37e6;
                CHECK(locator.locate(corner) == ball.locate(corner) && locator.locate(side) == ball.locate(side));
            }
        }
    }
}

TEST_CASE(cells_around_are_those_that_share_a_corner) {
    for (const int depth : {3, 4, 7, 12, 45, 52}) {
        const DeepBall ball{{.radius = 6.371e6, .depth = depth}};
        Random random(7);
        std::size_t within = 0;
        for (int i = 0; i < 300; ++i) {
            DeepCellId cell;
            cell.shell = ball.num_shells() - 1;
            cell.depth = static_cast<std::uint8_t>(ball.shell_depth(cell.shell));
            cell.base = static_cast<std::uint8_t>(random.below(static_cast<std::uint64_t>(quad_bases(cell.depth))));
            cell.path = random.below(std::uint64_t{1} << quad_bits(cell.depth));
            const auto got = fall::cells_around_within(cell);
            if (!got) continue;
            ++within;
            // Of all within two sides of it, by where their corners are.
            const auto its = ball.quad(cell).at;
            const double same = 0.1 * (its[0] - its[1]).length();
            std::set<DeepCellId> want{cell};
            for (const DeepCellId& beside : fall::cells_beside(ball, cell)) {
                for (const DeepCellId& next : fall::cells_beside(ball, beside)) {
                    for (const DeepCellId& near : {beside, next}) {
                        const auto of = ball.quad(near).at;
                        if (near.shell == cell.shell && std::ranges::any_of(its, [&](const Vec3& a) {
                                return std::ranges::any_of(of, [&](const Vec3& b) { return (a - b).length() < same; });
                            })) {
                            want.insert(near);
                        }
                    }
                }
            }
            CHECK(std::set<DeepCellId>(got->begin(), got->end()) == want);
        }
        CHECK(depth < 7 || within > 100);
    }
}

TEST_CASE(cells_beside_are_the_neighbours_of_the_ball) {
    // All over it, on the edges of the bases and where bands begin and end too.
    for (const int depth : {0, 1, 2, 3, 7, 12, 45, 52}) {
        const DeepBall ball{{.radius = 6.371e6, .depth = depth}};
        Random random(5);
        const auto check = [&](const DeepCellId& cell) {
            std::vector<DeepCellId> want;
            for (const ChunkCell& next : neighbour_cells(ball, ball.cell_of(cell))) want.push_back(ball.first_cell(next));
            const auto got = fall::cells_beside(ball, cell);
            CHECK(std::ranges::equal(got, want));
        };
        for (int i = 0; i < 3000; ++i) {
            DeepCellId cell;
            cell.shell = static_cast<std::uint32_t>(random.below(ball.num_shells()));
            cell.depth = static_cast<std::uint8_t>(ball.shell_depth(cell.shell));
            const auto [first, end] = ball.band(cell.depth);
            if (i % 4 == 1) cell.shell = first;
            if (i % 4 == 2) cell.shell = end - 1;
            cell.base = static_cast<std::uint8_t>(random.below(static_cast<std::uint64_t>(quad_bases(cell.depth))));
            const std::uint64_t all = (std::uint64_t{1} << quad_bits(cell.depth)) - 1;
            cell.path = random.below(all + 1);
            // On one edge of the base or another, or at a corner of it.
            if (i % 3 == 1) cell.path &= random.below(2) == 0 ? 0x5555555555555555ull : 0xAAAAAAAAAAAAAAAAull;
            if (i % 3 == 2) cell.path |= (random.below(2) == 0 ? 0x5555555555555555ull : 0xAAAAAAAAAAAAAAAAull) & all;
            check(cell);
        }
    }
}

TEST_CASE(cell_maps_hold_what_maps_do) {
    const DeepBall ball{{.radius = 6.371e6, .depth = 45}};
    const DeepCellId middle = *ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6);
    Random random(7);
    fall::CellMap<int> cells;
    std::map<DeepCellId, int> want;
    const auto same = [&] {
        CHECK(cells.size() == want.size() && cells.empty() == want.empty());
        std::map<DeepCellId, int> all;
        cells.each([&](const DeepCellId& cell, int value) { all.emplace(cell, value); });
        CHECK(all == want);
    };
    for (int i = 0; i < 40'000; ++i) {
        DeepCellId cell = middle;
        cell.path ^= random.below(1u << 12);
        cell.shell += static_cast<std::uint32_t>(random.below(40));
        const int value = static_cast<int>(random.below(1000));
        switch (random.below(4)) {
            case 0: {
                const auto [its, first] = cells.try_emplace(cell, value);
                const auto [found, added] = want.try_emplace(cell, value);
                CHECK(first == added && *its == found->second);
                break;
            }
            case 1: cells.set(cell, value); want.insert_or_assign(cell, value); break;
            case 2: cells.erase(cell); want.erase(cell); break;
            default: {
                const int* its = cells.find(cell);
                const auto found = want.find(cell);
                CHECK((its != nullptr) == (found != want.end()));
                if (its != nullptr && found != want.end()) CHECK(*its == found->second);
            }
        }
    }
    same();
    fall::CellMap<int> moved = std::move(cells);
    cells = std::move(moved);
    same();
    CHECK(moved.empty() && !moved.contains(middle));
    cells.clear();
    want.clear();
    same();
    cells.set(middle, 1);
    CHECK(cells.size() == 1 && cells.contains(middle));
}
