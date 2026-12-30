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

/// The triangles under a cell and under those of its shell that touch it,
/// across its sides or at a corner alone, each edge once: a piece of the grid,
/// to see where a cell put there would be.
[[nodiscard]] std::vector<Segment> grid_around(const DeepBall& ball, const DeepCellId& id);

/// The outline of a ball as the eye sees it, a circle; empty with the eye in
/// the ball.
[[nodiscard]] std::vector<Segment> ball_outline(const Vec3& centre, double radius, const Vec3& eye);

/// A piece of a line, and how strongly it is drawn (0 … 1).
struct FadedSegment {
    Segment line;
    double strength = 1.0;
};
/// Lines in short pieces that fade with their distance to the eye, so that
/// their depth shows: from 1 at the nearest point of them all to
/// kFarStrength at the farthest, however near or far they are. All 1 if they
/// are as far as each other, as those of a ball_outline().
[[nodiscard]] std::vector<FadedSegment> faded_by_depth(std::span<const Segment> lines, const Vec3& eye);
inline constexpr double kFarStrength = 0.3;

/// Where a line is seen in a window of this size (pixels), cut where it goes
/// behind the eye; none if it is all behind.
[[nodiscard]] std::optional<WindowSegment> in_window(const DeepCamera& camera, const Segment& line, double width,
                                                     double height);

}  // namespace sphorex::viewer
