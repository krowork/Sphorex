// Tests of the cells that fall once nothing holds them up.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(DeepMaterial::Water);
constexpr auto kRock = static_cast<std::uint8_t>(DeepMaterial::Rock);
constexpr auto kBark = static_cast<std::uint8_t>(DeepMaterial::Bark);
constexpr auto kLeaves = static_cast<std::uint8_t>(DeepMaterial::Leaves);

/// Level ground of rock up to a shell, and what is put over it.
struct Ground {
    DeepBall ball{{.radius = 6.371e6, .depth = 45}};
    DeepCellId top;  ///< a cell of the top of the ground
    std::map<DeepCellId, std::pair<std::uint8_t, CellShape>> cells;
    std::uint32_t sea = 0;  ///< over the ground up to this shell there is water
    CellFall fall{ball,
                  [this](const DeepCellId& id) {
                      const auto found = cells.find(id);
                      if (found != cells.end()) return found->second;
                      return std::pair{natural(id), CellShape::Normal};
                  },
                  [this](std::span<const CellEdit> edits) {
                      for (const CellEdit& e : edits) cells[e.id] = {e.contents, e.shape};
                  }};

    Ground() : top(*ball.locate(Vec3{0.3, -0.5, 0.8}.normalized() * 6.37e6)) {}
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
        return found != cells.end() ? found->second.first : natural(id);
    }
    void put(const DeepCellId& id, std::uint8_t contents, CellShape shape = CellShape::Normal) {
        cells[id] = {contents, shape};
    }
    void dig(const DeepCellId& id) {
        put(id, kAir);
        fall.edited({&id, 1});
    }
};

}  // namespace

TEST_CASE(cell_fall_lets_down_what_a_pillar_held) {
    Ground g;
    for (std::uint32_t n = 1; n <= 6; ++n) g.put(g.up(n), kRock);
    // A cell beside its top, held by it, with a slope.
    const DeepCellId arm = g.beside(g.up(6), 0);
    g.put(arm, kBark, CellShape::TopAB);
    g.dig(g.up(2));
    const std::vector<DeepCellId> left = g.fall.search(10'000);
    CHECK(left.size() == 5);  // four of the pillar over the one dug, and the arm
    CHECK(g.fall.falling().size() == 1);
    CHECK(g.at(g.up(6)) == kAir && g.at(arm) == kAir && g.at(g.up(1)) == kRock);

    const std::vector<FallingPiece> none = g.fall.step(0.1);
    CHECK(none.empty());
    CHECK_NEAR(g.fall.falling().front().fallen * g.ball.shell_thickness(), 0.0981, 1e-9);
    std::vector<FallingPiece> stopped;
    for (int i = 0; i < 100 && stopped.empty(); ++i) stopped = g.fall.step(0.02);
    CHECK(stopped.size() == 1 && g.fall.still());
    if (stopped.empty()) return;
    CHECK_NEAR(stopped.front().fallen, 1.0, 0.0);
    for (std::uint32_t n = 1; n <= 5; ++n) CHECK(g.at(g.up(n)) == kRock);
    CHECK(g.at(g.up(6)) == kAir);
    // As it was, a cell down.
    CHECK((g.cells[FallingPiece::down(arm, 1)] == std::pair{kBark, CellShape::TopAB}));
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
    CHECK(pit.fall.search(1'000).empty() && pit.fall.searched());
}

TEST_CASE(cell_fall_brings_down_what_hangs_from_a_roof) {
    Ground g;
    // A cell of rock in a hollow under the ground, held only from over it.
    const DeepCellId hung = FallingPiece::down(g.top, 10);
    for (std::uint32_t n = 1; n <= 4; ++n) g.put(FallingPiece::down(hung, n), kAir);
    for (std::size_t e = 0; e < 3; ++e) g.put(g.beside(hung, e), kAir);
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

TEST_CASE(cell_bond_tells_the_sides_that_touch) {
    using S = CellShape;
    const std::array<std::size_t, 2> ab{0, 1}, ba{1, 0};
    CHECK(side_contact(S::Normal, ab, S::Normal, ba));
    // Its foot there: only a line. One corner of it: a triangle.
    CHECK(!side_contact(S::TopAB, ab, S::Normal, ab) && !side_contact(S::BottomAB, ab, S::Normal, ab));
    CHECK(side_contact(S::TopA, ab, S::Normal, ab) && side_contact(S::TopC, ab, S::TopC, ab));
    // One under the slant and the other over it, against two across it.
    CHECK(!side_contact(S::TopA, ab, S::BottomB, ab));
    CHECK(side_contact(S::TopA, ab, S::TopB, ab) && side_contact(S::TopA, ab, S::BottomA, ab));

    // Of the ball's cells, either way, by each side: with its foot at one
    // side, a slope is apart from what is there and joined to the other two.
    Ground g;
    for (const DeepCellId& cell : {g.top, g.beside(g.top, 0), g.beside(g.beside(g.top, 1), 2)}) {
        for (const CellShape shape : {S::TopAB, S::TopBC, S::TopCA, S::BottomAB, S::BottomBC, S::BottomCA}) {
            int apart = 0;
            for (std::size_t e = 0; e < 3; ++e) {
                const DeepCellId next = g.beside(cell, e);
                const Bond bond = cell_bond(g.ball, cell, {kRock, shape}, next, {kRock, S::Normal});
                CHECK(bond == cell_bond(g.ball, next, {kRock, S::Normal}, cell, {kRock, shape}));
                apart += bond == Bond::None;
                // SphericalTri::edge(): b–c, c–a, a–b, or as they are named.
                const SphericalTri t = g.ball.triangle(cell), u = g.ball.triangle(next);
                const std::array<Vec3, 3> corners{t.a, t.b, t.c};
                bool foot = true;
                for (std::size_t k = 0; k < 3; ++k) {
                    if ((collapsed_corners(shape) >> k & 1u) == 0) continue;
                    const double cell_size = (t.a - t.b).length();
                    const bool shared = std::min({(u.a - corners[k]).length(), (u.b - corners[k]).length(),
                                                  (u.c - corners[k]).length()}) < 0.1 * cell_size;
                    foot = foot && shared;
                }
                CHECK(foot == (bond == Bond::None));
            }
            CHECK(apart == 1);
            const DeepCellId over = Ground::over(cell, 1);
            CHECK(cell_bond(g.ball, cell, {kRock, shape}, over, {kRock, S::Normal}) == Bond::Holds);
        }
    }
}

TEST_CASE(cell_fall_lets_go_what_does_not_touch) {
    // On a pillar's side, a slope with its foot to it, or its back.
    int fell = 0;
    for (const CellShape shape : {CellShape::TopAB, CellShape::TopBC, CellShape::TopCA}) {
        Ground g;
        for (std::uint32_t n = 1; n <= 5; ++n) g.put(g.up(n), kRock);
        const DeepCellId arm = g.beside(g.up(5), 0);
        g.put(arm, kRock);
        g.fall.edited({&arm, 1});
        CHECK(g.fall.search(100'000).empty());
        g.put(arm, kRock, shape);
        g.fall.edited({&arm, 1});
        fell += static_cast<int>(g.fall.search(100'000).size());
        CHECK(g.at(g.up(5)) == kRock);
    }
    CHECK(fell == 1);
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
    for (int i = 0; i < 20; ++i) left += g.fall.search(10).size();
    CHECK(left == 39);
}
