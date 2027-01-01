#include "sphorex/deep_ray.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace sphorex {

namespace {

constexpr double kNever = std::numeric_limits<double>::infinity();

/// A ray that nears a plane by less than this for each metre it goes runs
/// along it: the planes' normals are known to about 1e-9, and the two cells
/// that share one must agree on which way the ray crosses it. Over 100 m it
/// strays a micrometre from its cell.
constexpr double kAlong = 1e-8;

}  // namespace

DeepRay::DeepRay(const DeepBall& ball, const Vec3& from, const Vec3& direction)
    : ball_(ball), from_(from), along_(direction.normalized()), height_(from.length()), nearest_(-dot(from, along_)) {
    std::optional<std::uint32_t> shell = ball.shell_of(height_);
    if (!shell) {
        const double square = nearest_ * nearest_ - (height_ - ball.radius()) * (height_ + ball.radius());
        // Also none from a place or towards a direction that is no number.
        if (!(square >= 0.0) || !(nearest_ > 0.0)) return;
        enters_ = std::max(0.0, nearest_ - std::sqrt(square));
        shell = ball.num_shells() - 1;
    }
    look_up(*shell);
}

void DeepRay::look_up(std::uint32_t shell) {
    const int depth = ball_.shell_depth(shell);
    const QuadHolding in = quad_holding(at(enters_), depth);
    cell_ = DeepCellId{.path = in.path.path,
                       .shell = shell,
                       .base = in.path.base,
                       .depth = static_cast<std::uint8_t>(depth)};
    came_by_ = kNoFace;
    take_planes(in.quad);
    find_exit();
}

void DeepRay::take_planes(const SphericalQuad& quad) {
    for (int e = 0; e < 4; ++e) {
        const auto [a, b] = quad.edge(e);
        const Vec3 inwards = cross(a, b - a).normalized();
        const double nears = -dot(inwards, along_);
        // From a point of the plane as high as the start, not from the centre.
        crosses_[static_cast<std::size_t>(e)] =
            e == came_by_ || nears < kAlong ? kNever : dot(inwards, from_ - a * height_) / nears;
    }
}

void DeepRay::find_exit() {
    leaves_ = kNever;
    goes_by_ = kNoFace;
    const auto leave = [&](double where, int face) {
        if (where < leaves_) {
            leaves_ = where;
            goes_by_ = face;
        }
    };
    for (int e = 0; e < 4; ++e) leave(crosses_[static_cast<std::size_t>(e)], e);
    // Half of the ray within a sphere, squared: less than 0 if it misses it.
    const auto half_within = [&](double radius) {
        return nearest_ * nearest_ - (height_ - radius) * (height_ + radius);
    };
    const std::uint32_t shell = cell_->shell;
    leave(nearest_ + std::sqrt(std::max(0.0, half_within(ball_.boundary(shell + 1)))), kOver);
    if (shell > 0 && enters_ < nearest_) {
        const double square = half_within(ball_.boundary(shell));
        if (square > 0.0) leave(nearest_ - std::sqrt(square), kUnder);
    }
    // By rounding, it may be a little behind.
    leaves_ = std::max(leaves_, enters_);
}

void DeepRay::next() {
    if (!cell_) return;
    enters_ = leaves_;
    if (goes_by_ < kUnder) {
        const QuadAcross across = quad_across({cell_->base, cell_->path}, cell_->depth, goes_by_);
        cell_->base = across.quad.base;
        cell_->path = across.quad.path;
        came_by_ = across.edge;
        take_planes(path_quad(cell_->base, cell_->depth, cell_->path));
        find_exit();
        return;
    }
    if (goes_by_ == kOver && cell_->shell + 1 == ball_.num_shells()) {
        cell_.reset();
        return;
    }
    const std::uint32_t shell = goes_by_ == kOver ? cell_->shell + 1 : cell_->shell - 1;
    if (ball_.shell_depth(shell) != cell_->depth) {
        look_up(shell);
        return;
    }
    // Of the same quad: its planes are as they were.
    cell_->shell = shell;
    find_exit();
}

}  // namespace sphorex
