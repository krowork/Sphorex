// The outline of the cell that the mouse acts on.
#include "test_framework.hpp"

#include "scene/cell_outline.hpp"

#include <algorithm>
#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

const DeepBall& metre_ball() {
    static const DeepBall ball({6.371e6, 45});
    return ball;
}

DeepCellId some_cell() {
    return *metre_ball().locate(Vec3{0.5, 0.3, 0.7}.normalized() * (metre_ball().radius() - 100.0));
}

}  // namespace

TEST_CASE(cell_outline_has_each_edge_of_a_shape_once) {
    const DeepBall& ball = metre_ball();
    const DeepCellId id = some_cell();
    CHECK(cell_outline(ball, id, CellShape::Normal, {}).size() == 9);
    // A pyramid on a quad, and a tetrahedron.
    CHECK(cell_outline(ball, id, CellShape::TopA, {}).size() == 8);
    CHECK(cell_outline(ball, id, CellShape::BottomC, {}).size() == 8);
    CHECK(cell_outline(ball, id, CellShape::TopAB, {}).size() == 6);
    CHECK(cell_outline(ball, id, CellShape::WetTopCA, {}).size() == 6);
    for (const Segment& line : cell_outline(ball, id, CellShape::Normal, {})) {
        const double length = (line[1] - line[0]).length();
        CHECK(length > 0.3 && length < 3.0);
    }
}

TEST_CASE(cell_outline_leaves_out_what_the_eye_does_not_see) {
    const DeepBall& ball = metre_ball();
    const DeepCellId id = some_cell();
    const SphericalTri t = ball.triangle(id);
    const Vec3 up = (t.a + t.b + t.c).normalized();
    const double top = ball.boundary(id.shell + 1);
    const auto all = [](const Vec3&) { return true; };
    // Straight from over it, its top alone.
    const auto over = cell_outline(ball, id, CellShape::Normal, up * (top + 2.0), all);
    CHECK(over.size() == 3);
    for (const Segment& line : over) CHECK_NEAR(line[0].length(), top, 1e-6);
    // Aslant, a side too, unless it is in the ground.
    const Vec3 aside = up * (top + 2.0) + ((t.a + t.b).normalized() - up).normalized() * 5.0;
    CHECK(cell_outline(ball, id, CellShape::Normal, aside, all).size() > 3);
    const auto over_ground = [&](const Vec3& p) { return p.length() > top; };
    CHECK(cell_outline(ball, id, CellShape::Normal, aside, over_ground).size() == 3);
}

TEST_CASE(outlines_are_seen_where_they_are_in_the_window) {
    DeepCamera camera;
    camera.eye = Vec3{0.5, 0.3, 0.7}.normalized() * 6.371e6;
    const DeepCamera::Frame frame = camera.frame();
    const Vec3 ahead = camera.eye + frame.ahead * 10.0;
    // From the middle to the top edge.
    const auto line = in_window(camera, {ahead, ahead + frame.up * (10.0 * std::tan(0.5 * camera.fovy))}, 1200, 800);
    CHECK(line.has_value());
    CHECK_NEAR((*line)[0][0], 600.0, 1e-3);
    CHECK_NEAR((*line)[0][1], 400.0, 1e-3);
    CHECK_NEAR((*line)[1][0], 600.0, 1e-3);
    CHECK_NEAR((*line)[1][1], 0.0, 1e-3);
    // Behind the eye, nothing; through it, the part ahead.
    const Vec3 behind = camera.eye - frame.ahead * 5.0 + frame.right;
    CHECK(!in_window(camera, {behind, behind + frame.up}, 1200, 800));
    const auto cut = in_window(camera, {behind, ahead}, 1200, 800);
    CHECK(cut && (*cut)[0][0] > 600.0 && std::isfinite((*cut)[0][0]));
    CHECK_NEAR((*cut)[1][0], 600.0, 1e-3);
    // A ball ahead is a circle around the middle; none from inside.
    const auto circle = ball_outline(ahead, 1.5, camera.eye);
    CHECK(!circle.empty());
    for (const Segment& part : circle) {
        const auto seen = in_window(camera, part, 1200, 800);
        const double wide = 400.0 / std::tan(0.5 * camera.fovy) * std::tan(std::asin(0.15));
        CHECK(seen.has_value());
        CHECK_NEAR(std::hypot((*seen)[0][0] - 600.0, (*seen)[0][1] - 400.0), wide, 1e-2);
    }
    CHECK(ball_outline(ahead, 11.0, camera.eye).empty());
}

TEST_CASE(outlines_fade_with_their_depth) {
    const Vec3 eye{1.0, 2.0, 3.0};
    for (const double away : {2.0, 10.0}) {
        // The same however far: from the nearest end to the farthest.
        const Segment line{eye + Vec3{away, 0.0, 0.0}, eye + Vec3{away + 1.0, 0.0, 0.0}};
        const auto pieces = faded_by_depth(std::vector<Segment>{line}, eye);
        CHECK(pieces.size() > 4);
        CHECK(pieces.front().strength > 0.9 && pieces.front().strength <= 1.0);
        CHECK(pieces.back().strength < kFarStrength + 0.1 && pieces.back().strength >= kFarStrength);
        for (std::size_t k = 1; k < pieces.size(); ++k) CHECK(pieces[k].strength < pieces[k - 1].strength);
        CHECK((pieces.front().line[0] - line[0]).length() < 1e-12);
        CHECK((pieces.back().line[1] - line[1]).length() < 1e-12);
    }
    // A ball's circle is all as far.
    for (const FadedSegment& piece : faded_by_depth(ball_outline(eye + Vec3{5.0, 0.0, 0.0}, 0.2, eye), eye)) {
        CHECK_NEAR(piece.strength, 1.0, 1e-9);
    }
    CHECK(faded_by_depth({}, eye).empty());
}

TEST_CASE(cell_outline_grid_has_the_cells_that_touch_one_at_its_height) {
    const DeepBall& ball = metre_ball();
    const DeepCellId id = some_cell();
    const auto grid = grid_around(ball, id);
    // Four cells meet at one of its corners and eight at the others: 15 in all,
    // with 28 edges under them.
    CHECK(grid.size() == 28);
    const double bottom = ball.boundary(id.shell);
    for (const Segment& line : grid) {
        for (const Vec3& end : line) CHECK_NEAR(end.length(), bottom, 1e-3);
    }
    // Those of its own and of the ones across its sides are there.
    std::vector<ChunkCell> cells = neighbour_cells(ball, ball.cell_of(id));
    cells.resize(3);
    cells.push_back(ball.cell_of(id));
    for (const ChunkCell& cell : cells) {
        const SphericalTri t = ball.triangle(ball.first_cell(cell));
        for (const Segment& line : {Segment{t.a, t.b}, Segment{t.b, t.c}, Segment{t.c, t.a}}) {
            CHECK(std::ranges::any_of(grid, [&](const Segment& other) {
                const auto same = [&](std::size_t from, std::size_t to) {
                    return (line[0] * bottom - other[from]).length() < 1e-3 &&
                           (line[1] * bottom - other[to]).length() < 1e-3;
                };
                return same(0, 1) || same(1, 0);
            }));
        }
    }
}
