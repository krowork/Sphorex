// Which cell of the ball a place is in, asked for one place after another near
// it: DeepBall::locate() goes down from the top of the ball each time, and this
// from a quad that held the last.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/quad_grid.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace sphorex::terrain::fall {

/// For one thread. The ball must outlive it.
class Locator {
public:
    explicit Locator(const DeepBall& ball) : ball_(ball) {}

    /// As DeepBall::locate().
    [[nodiscard]] std::optional<DeepCellId> locate(const Vec3& place) {
        const double r = place.length();
        const std::optional<std::uint32_t> shell = ball_.shell_of(r);
        if (!shell) return std::nullopt;
        const int depth = ball_.shell_depth(*shell);
        if (r <= 0.0 || quad_bits(depth) / 2 <= kLarger[0]) return ball_.locate(place);
        const Vec3 dir = (place / r).normalized();  // to the bit as quad_holding() has it
        for (std::size_t k = 0; k < held_.size(); ++k) {
            const int over = depth - 2 * kLarger[k];
            if (held_[k].depth == over && is_within(held_[k].in.quad, dir)) continue;
            // In the one before, or from the top.
            const QuadHolding in =
                k == 0 ? quad_holding(dir, over) : quad_holding(held_[k - 1].in, dir, kLarger[k - 1] - kLarger[k]);
            if (!is_within(in.quad, dir)) return ball_.locate(place);
            held_[k] = {in, over};
        }
        const QuadPath in = quad_holding(held_.back().in, dir, kLarger.back()).path;
        DeepCellId id;
        id.shell = *shell;
        id.depth = static_cast<std::uint8_t>(depth);
        id.base = in.base;
        id.path = in.path;
        return id;
    }

private:
    /// The quads kept are so many quarterings larger than a cell.
    static constexpr std::array<int, 2> kLarger = {9, 3};
    /// A place this near a side, for the size of the quad, is located from the
    /// top: one on a side goes to one of the two, always the same.
    static constexpr double kBySide = 1e-6;

    [[nodiscard]] static bool is_within(const SphericalQuad& quad, const Vec3& dir) {
        for (std::size_t e = 0; e < 4; ++e) {
            const Vec3 &a = quad.at[e], &b = quad.at[(e + 1) % 4];
            // From the corner, for so small a quad not to be lost in the rounding.
            const Vec3 along = b - a;
            if (dot(cross(a, along), dir - a) <= kBySide * along.length_squared()) return false;
        }
        return true;
    }

    /// Those that held the last place, the larger first.
    struct Held {
        QuadHolding in;
        int depth = -1;
    };
    const DeepBall& ball_;
    std::array<Held, 2> held_;
};

}  // namespace sphorex::terrain::fall
