// Sphorex Viewer — the outline of a cell of a DeepBall as an eye sees it, to
// mark the one that the mouse would take away or put. Free of any windowing
// dependency.
#pragma once

#include "scene/deep_camera.hpp"

#include <sphorex/sphorex.hpp>

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace sphorex::viewer {

/// A line from a point to another.
using Segment = std::array<Vec3, 2>;
/// A line in the window, in pixels from its top left corner.
using WindowSegment = std::array<std::array<double, 2>, 2>;

/// The edges of a cell with a shape (cell_shape.hpp), each once: all of them
/// or, given `open`, only those of the faces turned to the eye that are open:
/// `open` is asked of a point just out of each.
[[nodiscard]] std::vector<Segment> cell_outline(const DeepBall& ball, const DeepCellId& id, CellShape shape,
                                                const Vec3& eye, const std::function<bool(const Vec3&)>& open = {});

/// The faces of a cell with a shape that are turned to the eye, each by its
/// corners in order: of a convex one, they cover it once.
[[nodiscard]] std::vector<std::vector<Vec3>> faces_seen(const DeepBall& ball, const DeepCellId& id, CellShape shape,
                                                        const Vec3& eye);

/// The triangles under a cell and those of its shell around it, each edge
/// once: a piece of the grid, to see where a cell put there would be. They are
/// kGridRings rings, each of the cells that touch those within it, across their
/// sides or at a corner alone, and of the one left in a notch between them, so
/// that they make a hexagon.
inline constexpr int kGridRings = 2;
[[nodiscard]] std::vector<Segment> grid_around(const DeepBall& ball, const DeepCellId& id);

/// The outline of a ball as the eye sees it, a circle; empty with the eye in
/// the ball.
[[nodiscard]] std::vector<Segment> ball_outline(const Vec3& centre, double radius, const Vec3& eye);

/// Lines cut into dashes of about kDashM, with gaps as long between them; each
/// line begins and ends with one.
[[nodiscard]] std::vector<Segment> dashed(std::span<const Segment> lines);
inline constexpr double kDashM = 0.06;

/// A piece of a line, and how strongly it is drawn (0 … 1).
struct FadedSegment {
    Segment line;
    double strength = 1.0;
};
/// Lines in short pieces that fade with their distance to the eye, so that
/// their depth shows: from 1 at the nearest point of them all to
/// `far` at the farthest, however near or far they are. All 1 if they
/// are as far as each other, as those of a ball_outline(). Given another point
/// for the eye, they fade away from it. `power` over 1: the faster at first,
/// and the fainter far away.
inline constexpr double kFarStrength = 0.3;
[[nodiscard]] std::vector<FadedSegment> faded_by_depth(std::span<const Segment> lines, const Vec3& eye,
                                                       double far = kFarStrength, double power = 1.0);

/// Where a line is seen in a window of this size (pixels), cut where it goes
/// behind the eye; none if it is all behind.
[[nodiscard]] std::optional<WindowSegment> in_window(const DeepCamera& camera, const Segment& line, double width,
                                                     double height);
/// Where a flat face with these corners is seen, likewise cut: its corners in
/// the window, anticlockwise as it is seen; empty if it is all behind.
[[nodiscard]] std::vector<std::array<double, 2>> in_window(const DeepCamera& camera, std::span<const Vec3> face,
                                                           double width, double height);

}  // namespace sphorex::viewer
