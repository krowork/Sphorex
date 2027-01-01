// Sphorex — the cells of a DeepBall that a ray goes through, one by one.
//
// A DeepRay goes from each cell to the next through the face the ray leaves
// it by, so that it passes over none, however little of it the ray cuts: by
// points along it, those cut near a corner would be missed.
//
// A cell lies between two spheres around the ball's centre and four planes
// through it, one for each edge of its quad. Where the ray crosses each is
// worked out, and the nearest it crosses outwards is where it leaves. The cell
// across an edge is found by its place in the grid (quad_across()), and the
// one over or under it by its shell; only where the depth of the shells
// changes is it looked up by the place.
//
// Precision. The planes are taken from differences of the corners (see
// DeepBall), so on a planet a crossing is within nanometres of its place. A
// cell the ray cuts by less than that may be passed over, or given with its
// entry and its exit at one place. The ray always goes on: it crosses a plane
// one way only, and down to the spheres only until it is nearest the centre.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/quad_grid.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace sphorex {

class DeepRay {
public:
    /// From a point, towards a direction (any length but 0). One from out of
    /// the ball begins where it enters it. The ball must outlive it.
    DeepRay(const DeepBall& ball, const Vec3& from, const Vec3& direction);

    /// The cell it is in; none once it is out of the ball.
    [[nodiscard]] const std::optional<DeepCellId>& cell() const noexcept { return cell_; }
    /// How far from its start it enters the cell (0 in the first, if it starts
    /// in the ball) and leaves it: that is where it enters the next.
    [[nodiscard]] double enters() const noexcept { return enters_; }
    [[nodiscard]] double leaves() const noexcept { return leaves_; }
    /// The point so far along it.
    [[nodiscard]] Vec3 at(double distance) const noexcept { return from_ + along_ * distance; }
    /// Goes on to the next cell. Does nothing out of the ball.
    void next();

private:
    /// The faces of a cell: its quad's edges (0 to 3), then these.
    static constexpr int kUnder = 4, kOver = 5, kNoFace = -1;

    /// Is in the cell of this shell that holds the point at enters_.
    void look_up(std::uint32_t shell);
    /// Takes the planes of the quad's edges.
    void take_planes(const SphericalQuad& quad);
    /// Finds where it leaves the cell, and by which face.
    void find_exit();

    const DeepBall& ball_;
    Vec3 from_, along_;
    double height_ = 0.0;   ///< of from_, from the ball's centre
    double nearest_ = 0.0;  ///< how far along it is nearest the centre
    std::optional<DeepCellId> cell_;
    double enters_ = 0.0, leaves_ = 0.0;
    int came_by_ = kNoFace;  ///< the edge of the quad it came in by, if by one
    int goes_by_ = kNoFace;
    /// How far along it crosses the plane of each edge; infinity if it does
    /// not go out by it.
    std::array<double, 4> crosses_{};
};

}  // namespace sphorex
