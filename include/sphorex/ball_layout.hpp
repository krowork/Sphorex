// Sphorex — how a ball is cut into shells whose cells are about as thick as
// they are wide: how many shells, and which depth each one has.
//
// A DeepBall (whose cells are too many to hold) lays its shells out this way:
// M shells of thickness R/M, each at the depth whose mean edge at its middle
// radius is nearest to that thickness, down to a core of 48 pyramids at
// depth 0, about as thick as their outer edges are long (1.27 to 1). BallShells holds that layout for one ball.
#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace sphorex {

/// The finest depth of a ball whose cells are not CellIds (DeepBall): its
/// edges, 1.2e-8 rad, are still millions of times what a unit vector of
/// doubles resolves, and its paths fit in 64 bits.
inline constexpr int kMaxDeepDepth = 52;

/// Mean arc length (radians) of the edges of the unit triangles at depth
/// `depth` (each triangle's three edges, over every triangle). It is exact up
/// to depth 11 and, finer, scaled from depth 10 or 11 by 2^(−k/2) for k
/// depths more, which agrees to under 1e-4: about 0.834·2^(−depth/2). Throws
/// std::invalid_argument unless 0 ≤ depth ≤ kMaxDeepDepth.
[[nodiscard]] double mean_edge_angle(int depth);

/// Shells of a ball whose outermost shell, at depth `depth`, has cells as
/// thick as they are wide: round(1/mean_edge_angle(depth) + ½), at least 1.
/// Throws as mean_edge_angle().
[[nodiscard]] std::uint32_t ball_shell_count(int depth);

/// The first shell at each depth 0 … depth of such a ball, and its shell
/// count last (depth + 2 values, never decreasing): shell s is at the depth
/// whose mean edge at its middle radius, (s + ½)·h, is nearest to the shell
/// thickness h by ratio, but shell 0 is at depth 0 and the last shell at
/// `depth`. A depth may have no shells. Throws as mean_edge_angle().
[[nodiscard]] std::vector<std::uint32_t> ball_depth_starts(int depth);

/// The shells of a ball of radius R and outermost depth `depth`, and the
/// depth of each: ball_shell_count(depth) shells of thickness h, linear in
/// [0, R], in bands of one depth from ball_depth_starts(depth).
class BallShells {
public:
    /// Throws std::invalid_argument if the radius is not positive and finite
    /// or the depth is not in [0, kMaxDeepDepth].
    BallShells(double radius, int depth);

    [[nodiscard]] double radius() const noexcept { return radius_; }
    /// Depth of the outermost shell, the finest.
    [[nodiscard]] int depth() const noexcept { return depth_; }
    [[nodiscard]] std::uint32_t num_shells() const noexcept { return starts_.back(); }
    /// h = R/M.
    [[nodiscard]] double shell_thickness() const noexcept { return radius_ / num_shells(); }
    /// Radius of shell boundary k (0..num_shells()): R·k/M, and R at the top.
    /// Throws std::out_of_range if k > num_shells().
    [[nodiscard]] double boundary(std::uint32_t k) const;
    /// Shell holding radius r: shell s is [boundary(s), boundary(s + 1)), the
    /// last includes R (with a relative tolerance of 1e-12). nullopt outside.
    [[nodiscard]] std::optional<std::uint32_t> shell_of(double r) const;

    /// Depth of a shell's cells: 0 in shell 0, depth() in the last one and
    /// never lower than in the shell under it. Throws std::out_of_range if
    /// there is no such shell.
    [[nodiscard]] int shell_depth(std::uint32_t shell) const;
    /// The shells at a depth (its band), [first, end); empty for a depth that
    /// has none. Its end is the first shell finer than the depth. Throws
    /// std::out_of_range unless 0 ≤ depth ≤ depth().
    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> band(int depth) const;
    /// ball_depth_starts(depth()): the first shell of each band, and
    /// num_shells() last.
    [[nodiscard]] const std::vector<std::uint32_t>& starts() const noexcept { return starts_; }

    friend bool operator==(const BallShells&, const BallShells&) = default;

private:
    double radius_;
    int depth_;
    std::vector<std::uint32_t> starts_;
};

}  // namespace sphorex
