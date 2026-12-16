// Sphorex — how a ball is cut into shells whose cells are about as thick as
// they are wide: how many shells, and which depth each one has.
//
// Both BallGrid (whose cells are CellIds) and DeepBall (whose cells are too
// many to hold) lay their shells out this way: M shells of thickness R/M,
// each at the depth whose mean edge at its middle radius is nearest to that
// thickness (see ball_grid.hpp).
#pragma once

#include <cstdint>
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

}  // namespace sphorex
