// Sphorex — a grid of the whole ball, down to its centre, whose cells are
// about as thick as they are wide everywhere.
//
// A Grid has one depth: its cells widen with the radius, so cells as thick as
// they are wide need shells that thicken with it, and never reach the centre.
// A BallGrid keeps them all about the same size instead:
//   * M shells of the same thickness h = R/M from the centre to R.
//   * Each shell has its own depth: the one whose mean edge at the shell's
//     middle radius is nearest to h. The depth drops by one each time the
//     radius shrinks by √2, from `depth` in the outermost shell down to 0.
//   * Shell 0 is the core [0, h] at depth 0: 48 pyramids meeting at the
//     centre.
// M is the shell count that makes the outermost shell's cells as thick as
// they are wide: about 1/mean_edge_angle(depth).
//
// Cells of one shell share their depth, so a cell has three edge neighbours
// in its shell (edge_neighbors()), and across a shell boundary it meets one
// cell of a coarser shell or the 2^k cells of a shell k depths finer that
// cover its triangle (overlapping()).
#pragma once

#include "sphorex/cell_id.hpp"
#include "sphorex/grid.hpp"
#include "sphorex/types.hpp"

#include <cstddef>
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

struct BallGridConfig {
    double radius = 1.0;  ///< R
    int depth = 0;        ///< depth of the outermost shell

    friend bool operator==(const BallGridConfig&, const BallGridConfig&) = default;
};

/// The ball of radius R in cells about as thick as they are wide, from the
/// centre to R (see the top of this header).
class BallGrid {
public:
    /// Throws std::invalid_argument if the radius is not positive and finite,
    /// the depth is out of range or it needs more than CellId::kMaxShells
    /// shells (depths finer than 23).
    explicit BallGrid(const BallGridConfig& config = {});

    [[nodiscard]] const BallGridConfig& config() const noexcept { return config_; }
    [[nodiscard]] double radius() const noexcept { return config_.radius; }
    /// Depth of the outermost shell, the finest.
    [[nodiscard]] int depth() const noexcept { return config_.depth; }
    /// The shells: linear in [0, R].
    [[nodiscard]] const RadialLayers& layers() const noexcept { return layers_; }
    [[nodiscard]] std::uint32_t num_shells() const noexcept { return layers_.num_shells(); }
    /// h = R/M.
    [[nodiscard]] double shell_thickness() const noexcept { return config_.radius / num_shells(); }

    /// Depth of the cells of a shell: 0 in shell 0, depth() in the last one
    /// and never lower than in the shell under it. Throws std::out_of_range
    /// if there is no such shell.
    [[nodiscard]] int shell_depth(std::uint32_t shell) const;
    /// 48·2^shell_depth(shell).
    [[nodiscard]] std::size_t shell_cell_count(std::uint32_t shell) const;
    /// Every cell of every shell.
    [[nodiscard]] std::size_t cell_count() const noexcept { return first_.back(); }

    /// Is `id` a cell of this grid: valid, in an existing shell and at the
    /// shell's depth?
    [[nodiscard]] bool is_cell(CellId id) const noexcept;
    /// The volumetric cell of an ID. Throws std::out_of_range unless
    /// is_cell(id).
    [[nodiscard]] VolumeCell cell(CellId id) const;
    /// Every cell, sorted by CellId.
    [[nodiscard]] std::vector<VolumeCell> cells() const;

    /// Position of a cell among all of them, shell by shell from the centre
    /// and, within a shell, by surface_index(): for arrays with one value per
    /// cell. Throws std::out_of_range unless is_cell(id).
    [[nodiscard]] std::size_t index(CellId id) const;
    /// The cell at position `index`, the inverse of index(). Throws
    /// std::out_of_range if index >= cell_count().
    [[nodiscard]] CellId cell_id(std::size_t index) const;
    /// index() of the first cell of a shell; first_index(num_shells()) is
    /// cell_count(). Throws std::out_of_range if shell > num_shells().
    [[nodiscard]] std::size_t first_index(std::uint32_t shell) const;

    /// The cell holding a point, or nullopt if |p| > R (with the tolerance of
    /// RadialLayers::shell_of()). The centre is in the core cell towards +X.
    [[nodiscard]] std::optional<CellId> point_to_cell(const Vec3& point) const;

    /// The cells of shell `shell` whose triangles overlap the triangle of
    /// cell `id`: its own column's cell if the shell has its depth, the one
    /// coarser cell holding its triangle, or the 2^k cells k depths finer
    /// that cover it, in increasing order. Throws std::out_of_range unless
    /// is_cell(id) and the shell exists.
    [[nodiscard]] std::vector<CellId> overlapping(CellId id, std::uint32_t shell) const;
    /// The cells across the outer face of `id` (none in the last shell).
    [[nodiscard]] std::vector<CellId> outer_neighbors(CellId id) const;
    /// The cells across the inner face of `id` (none in the core, whose
    /// cells meet at the centre).
    [[nodiscard]] std::vector<CellId> inner_neighbors(CellId id) const;

private:
    BallGridConfig config_;
    RadialLayers layers_;
    std::vector<int> depths_;          ///< per shell
    std::vector<std::size_t> first_;   ///< per shell, and the total last
};

}  // namespace sphorex
