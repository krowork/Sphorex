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

TEST_CASE(cell_outline_grid_is_a_hexagon_around_a_cell) {
    const DeepBall& ball = metre_ball();
    const DeepCellId id = some_cell();
    const auto grid = grid_around(ball, id);
    // Four cells meet at some corners and eight at the others: 16 in the first
    // hexagon and 48 in the second, with 81 edges, as in a flat grid.
    CHECK(grid.size() == 81);
    // It has no notch: 18 of them are of its rim, with all the rest on a side.
    const SphericalTri middle = ball.triangle(id);
    const Vec3 up = (middle.a + middle.b + middle.c).normalized();
    std::size_t rim = 0;
    for (const Segment& line : grid) {
        const Vec3 out = (line[1] - line[0]).cross(up);
        bool left = false, right = false;
        for (const Segment& other : grid) {
            for (const Vec3& end : other) {
                const double side = (end - line[0]).dot(out);
                left = left || side < -0.05;
                right = right || side > 0.05;
            }
        }
        if (!left || !right) ++rim;
    }
    CHECK(rim == 18);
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

TEST_CASE(cell_outline_grid_fades_away_from_its_middle) {
    const DeepBall& ball = metre_ball();
    const DeepCellId id = some_cell();
    const SphericalTri t = ball.triangle(id);
    const Vec3 centre = (t.a + t.b + t.c).normalized() * ball.boundary(id.shell);
    const auto pieces = faded_by_depth(grid_around(ball, id), centre, 0.1);
    double least = 1.0, most = 0.0;
    for (const FadedSegment& piece : pieces) {
        least = std::min(least, piece.strength);
        most = std::max(most, piece.strength);
        for (const FadedSegment& other : pieces) {
            const auto far = [&](const FadedSegment& p) { return ((p.line[0] + p.line[1]) * 0.5 - centre).length(); };
            if (far(piece) > far(other) + 1e-6) CHECK(piece.strength < other.strength);
        }
    }
    CHECK(most > 0.99 && least >= 0.1 && least < 0.2);
    // Fainter with a power, but for the ends.
    const auto fainter = faded_by_depth(grid_around(ball, id), centre, 0.1, 2.0);
    CHECK(fainter.size() == pieces.size());
    for (std::size_t k = 0; k < pieces.size(); ++k) {
        CHECK(fainter[k].strength <= pieces[k].strength + 1e-12 && fainter[k].strength >= 0.1);
    }
}

TEST_CASE(cell_outline_cuts_lines_into_dashes) {
    const std::vector<Segment> lines{{Vec3{1.0, 2.0, 3.0}, Vec3{1.0, 2.0, 4.0}}, {Vec3{}, Vec3{0.01, 0.0, 0.0}}};
    const auto dashes = dashed(lines);
    CHECK(dashes.size() > 4);
    // From one end to the other, of one length, as the gaps.
    const std::size_t count = dashes.size() - 2;  // the short line has two
    CHECK_NEAR((dashes[0][0] - lines[0][0]).length(), 0.0, 1e-12);
    CHECK_NEAR((dashes[count - 1][1] - lines[0][1]).length(), 0.0, 1e-12);
    const double length = (dashes[0][1] - dashes[0][0]).length();
    CHECK(length > 0.8 * kDashM && length < 1.25 * kDashM);
    for (std::size_t k = 0; k < count; ++k) {
        CHECK_NEAR((dashes[k][1] - dashes[k][0]).length(), length, 1e-12);
        if (k > 0) CHECK_NEAR((dashes[k][0] - dashes[k - 1][1]).length(), length, 1e-12);
    }
    CHECK(dashed({}).empty());
}

TEST_CASE(cell_outline_faces_cover_a_shape_once) {
    const DeepBall& ball = metre_ball();
    const DeepCellId id = some_cell();
    const SphericalTri t = ball.triangle(id);
    const Vec3 up = (t.a + t.b + t.c).normalized();
    const double bottom = ball.boundary(id.shell), top = ball.boundary(id.shell + 1);
    // Straight from over it, its top alone; from under it, its bottom.
    const auto over = faces_seen(ball, id, CellShape::Normal, up * (top + 2.0));
    CHECK(over.size() == 1 && over[0].size() == 3);
    for (const Vec3& corner : over[0]) CHECK_NEAR(corner.length(), top, 1e-6);
    CHECK(faces_seen(ball, id, CellShape::Normal, up * (bottom - 2.0)).size() == 1);

    // In the window, those seen cover its silhouette once: the hull of its
    // corners, as it is convex.
    const Vec3 middle = up * (0.5 * (bottom + top));
    DeepCamera camera{middle};
    camera.turn(0.4, -0.6);
    camera.eye = middle - camera.frame().ahead * 4.0;
    using Point = std::array<double, 2>;
    const auto turn = [](const Point& a, const Point& b, const Point& c) {
        return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    };
    const auto area = [&](const std::vector<Point>& points) {  // of a convex one
        double sum = 0.0;
        for (std::size_t k = 2; k < points.size(); ++k) sum += 0.5 * turn(points[0], points[k - 1], points[k]);
        return sum;
    };
    for (int s = 0; s < kCellShapes; ++s) {
        const auto shape = static_cast<CellShape>(s);
        double covered = 0.0;
        for (const std::vector<Vec3>& face : faces_seen(ball, id, shape, camera.eye)) {
            const double of = area(in_window(camera, face, 800.0, 600.0));
            CHECK(of <= 0.0);  // anticlockwise, the window's y going down
            covered -= of;
        }
        std::vector<Point> points;
        for (const Segment& line : cell_outline(ball, id, shape, camera.eye)) {
            const auto at = in_window(camera, line, 800.0, 600.0);
            CHECK(at.has_value());
            if (at) points.insert(points.end(), at->begin(), at->end());
        }
        std::ranges::sort(points);
        double silhouette = 0.0;
        for (const double side : {1.0, -1.0}) {
            std::vector<Point> chain;
            for (const Point& p : points) {
                while (chain.size() > 1 && side * turn(chain[chain.size() - 2], chain.back(), p) <= 0.0) chain.pop_back();
                chain.push_back(p);
            }
            silhouette += std::abs(area(chain));
        }
        CHECK(covered > 1000.0 && std::abs(covered - silhouette) < 1e-3 * silhouette);
    }

    // One that goes behind the eye is cut, and one all behind is not seen.
    const DeepCamera::Frame frame = camera.frame();
    const Vec3 ahead = camera.eye + frame.ahead, behind = camera.eye - frame.ahead;
    CHECK(in_window(camera, std::vector<Vec3>{ahead, ahead + frame.right, behind}, 800.0, 600.0).size() == 4);
    CHECK(in_window(camera, std::vector<Vec3>{behind, behind + frame.right, behind + frame.up}, 800.0, 600.0).empty());
}
