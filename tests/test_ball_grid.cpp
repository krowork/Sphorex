// Tests of the ball grid: shells of one thickness, depths that drop towards
// the centre, and the cells across their boundaries.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <set>
#include <vector>

using namespace sphorex;
using namespace sphorex_test;

namespace {

/// Mean edge of the triangles of one base triangle at a depth, measured.
double measured_mean_edge(int depth) {
    double sum = 0.0;
    const std::vector<SphericalTri> tris = subdivide(base_triangle(0), depth);
    for (const SphericalTri& t : tris) {
        for (const double e : t.edge_lengths()) sum += e;
    }
    return sum / (3.0 * static_cast<double>(tris.size()));
}

}  // namespace

TEST_CASE(mean_edge_angle_matches_the_triangles) {
    for (int d = 0; d <= 14; ++d) {
        CHECK_NEAR(mean_edge_angle(d) / measured_mean_edge(d), 1.0, 1e-4);
    }
    CHECK_NEAR(mean_edge_angle(0), kPi / 4.0, 1e-12);  // (45° + 54.7° + 35.3°) / 3
    for (int d = 1; d <= kMaxDeepDepth; ++d) CHECK(mean_edge_angle(d) < mean_edge_angle(d - 1));
    CHECK_NEAR(mean_edge_angle(30) * std::pow(2.0, 15.0), 0.834, 0.002);
    CHECK_THROWS(mean_edge_angle(-1));
    CHECK_NEAR(mean_edge_angle(kMaxDeepDepth) * std::pow(2.0, 26.0), 0.834, 0.002);
    CHECK_THROWS(mean_edge_angle(kMaxDeepDepth + 1));
}

TEST_CASE(ball_depth_starts_pick_the_nearest_edges) {
    // Shell by shell, as the rule says: the depth whose mean edge at the
    // middle radius is nearest by ratio, with the core at 0 and the top at
    // the ball's depth.
    for (int n = 0; n <= 26; ++n) {
        const std::uint32_t m = ball_shell_count(n);
        const std::vector<std::uint32_t> starts = ball_depth_starts(n);
        CHECK(starts.size() == static_cast<std::size_t>(n) + 2);
        CHECK(starts.front() == 0 && starts.back() == m);
        CHECK(std::is_sorted(starts.begin(), starts.end()));
        for (std::uint32_t s = 0; s < m; s += std::max(1u, m / 3000)) {
            const double wanted = std::log(1.0 / (static_cast<double>(s) + 0.5));
            int best = 0;
            for (int d = 1; d <= n; ++d) {
                if (std::abs(std::log(mean_edge_angle(d)) - wanted) < std::abs(std::log(mean_edge_angle(best)) - wanted)) {
                    best = d;
                }
            }
            if (s + 1 == m) best = n;
            const auto next = std::upper_bound(starts.begin(), starts.end(), s);
            CHECK(static_cast<int>(next - starts.begin()) - 1 == best);
        }
    }
}

TEST_CASE(ball_shells_bands_and_radii) {
    for (const int n : {0, 1, 5, 14, 30, kMaxDeepDepth}) {
        const BallShells shells(3.0, n);
        const std::uint32_t m = shells.num_shells();
        CHECK(m == ball_shell_count(n));
        CHECK(shells.starts() == ball_depth_starts(n));
        CHECK(shells.boundary(0) == 0.0 && shells.boundary(m) == 3.0);
        CHECK_THROWS(shells.boundary(m + 1));
        // Each depth's band holds the shells at that depth, and ends where
        // they get finer.
        std::uint32_t next = 0;
        for (int d = 0; d <= n; ++d) {
            const auto [first, end] = shells.band(d);
            CHECK(first == next && end >= first);
            for (const std::uint32_t s : {first, end - 1}) {
                if (end > first) CHECK(shells.shell_depth(s) == d);
            }
            next = end;
        }
        CHECK(next == m);
        CHECK_THROWS(shells.band(-1));
        CHECK_THROWS(shells.band(n + 1));
        CHECK_THROWS(shells.shell_depth(m));
        // shell_of() agrees with boundary() to the bit.
        for (std::uint32_t s = 0; s < m; s += std::max(1u, m / 500)) {
            CHECK(shells.shell_of(shells.boundary(s)) == s);
            CHECK(shells.shell_of(std::nextafter(shells.boundary(s + 1), 0.0)) == s);
        }
        CHECK(shells.shell_of(3.0) == m - 1);
        CHECK(!shells.shell_of(3.1) && !shells.shell_of(-1e-300) && !shells.shell_of(std::nan("")));
    }
    CHECK_THROWS(BallShells(0.0, 3));
    CHECK_THROWS(BallShells(std::numeric_limits<double>::infinity(), 3));
    CHECK_THROWS(BallShells(1.0, -1));
    CHECK_THROWS(BallShells(1.0, kMaxDeepDepth + 1));
}

TEST_CASE(ball_grid_and_deep_ball_share_their_shells) {
    for (int n = 0; n <= 14; ++n) {
        const BallGrid grid({.radius = 2.0, .depth = n});
        const DeepBall ball({.radius = 2.0, .depth = n});
        CHECK(grid.shells() == ball.shells());
        CHECK(grid.shells() == BallShells(2.0, n));
        for (std::uint32_t k = 0; k <= grid.num_shells(); ++k) {
            CHECK(grid.layers().boundary(k) == grid.shells().boundary(k));
        }
    }
}

TEST_CASE(ball_grid_shells_and_depths) {
    for (int n = 0; n <= 14; ++n) {
        const BallGrid grid({.radius = 2.0, .depth = n});
        const std::uint32_t m = grid.num_shells();
        CHECK(std::abs(static_cast<double>(m) - 1.0 / mean_edge_angle(n)) <= 1.0);
        CHECK_NEAR(grid.shell_thickness() * m, 2.0, 1e-12);
        CHECK(grid.layers().r_min() == 0.0);
        CHECK(grid.shell_depth(0) == 0);
        CHECK(grid.shell_depth(m - 1) == n);
        std::size_t total = 0;
        for (std::uint32_t s = 0; s < m; ++s) {
            if (s > 0) CHECK(grid.shell_depth(s) >= grid.shell_depth(s - 1));
            CHECK(grid.first_index(s) == total);
            total += grid.shell_cell_count(s);
        }
        CHECK(grid.cell_count() == total);
        CHECK(grid.first_index(m) == total);
        CHECK_THROWS(grid.shell_depth(m));
    }
    CHECK(BallGrid({.depth = 12}).num_shells() == 77u);
    CHECK(BallGrid({.depth = 23}).num_shells() <= CellId::kMaxShells);
    CHECK_THROWS(BallGrid({.depth = 24}));
    CHECK_THROWS(BallGrid({.radius = 0.0}));
    CHECK_THROWS(BallGrid({.radius = -1.0}));
    CHECK_THROWS(BallGrid({.depth = -1}));
}

TEST_CASE(ball_grid_cells_are_as_thick_as_they_are_wide) {
    // Out of the core, every shell's cells are within a fourth root of two of
    // as thick as their mean edge at the middle radius (the depths step by
    // √2), apart from rounding at the surface.
    for (int n = 2; n <= 16; ++n) {
        const BallGrid grid({.radius = 1.0, .depth = n});
        for (std::uint32_t s = 1; s < grid.num_shells(); ++s) {
            const double middle = (static_cast<double>(s) + 0.5) * grid.shell_thickness();
            const double ratio = grid.shell_thickness() / (middle * mean_edge_angle(grid.shell_depth(s)));
            CHECK(ratio > 0.8 && ratio < 1.25);
        }
    }
}

TEST_CASE(ball_grid_cells_fill_the_ball) {
    const BallGrid grid({.radius = 3.0, .depth = 6});
    const std::vector<VolumeCell> cells = grid.cells();
    CHECK(cells.size() == grid.cell_count());
    CHECK(std::is_sorted(cells.begin(), cells.end(),
                         [](const VolumeCell& a, const VolumeCell& b) { return a.id < b.id; }));
    double volume = 0.0;
    std::vector<bool> seen(grid.cell_count(), false);
    for (const VolumeCell& c : cells) {
        CHECK(grid.is_cell(c.id));
        volume += c.volume();
        const std::size_t i = grid.index(c.id);
        CHECK(!seen[i]);
        seen[i] = true;
        CHECK(grid.cell_id(i) == c.id);
        const VolumeCell again = grid.cell(c.id);
        CHECK(again.r_inner == c.r_inner && again.r_outer == c.r_outer);
        CHECK((again.tri.a - c.tri.a).length() < 1e-15);
        CHECK(c.tri.orientation() > 0.0);
    }
    CHECK(std::all_of(seen.begin(), seen.end(), [](bool b) { return b; }));
    CHECK_NEAR(volume, 4.0 / 3.0 * kPi * 27.0, 1e-10);
    // The core is 48 pyramids meeting at the centre.
    CHECK(grid.shell_cell_count(0) == 48u);
    CHECK(grid.cell(grid.cell_id(0)).r_inner == 0.0);
    CHECK_THROWS(grid.cell_id(grid.cell_count()));
}

TEST_CASE(ball_grid_rejects_cells_of_other_depths) {
    const BallGrid grid({.depth = 8});
    const std::uint32_t last = grid.num_shells() - 1;
    CHECK(grid.is_cell(CellId::make(0, 0, 8, 0, last)));
    CHECK(!grid.is_cell(CellId::make(0, 0, 7, 0, last)));
    CHECK(!grid.is_cell(CellId::make(0, 0, 8, 0, 0)));
    CHECK(!grid.is_cell(CellId::make(0, 0, 0, 0, last + 1)));
    CHECK(!grid.is_cell(CellId{}));
    CHECK_THROWS(grid.cell(CellId::make(0, 0, 8, 0, 0)));
    CHECK_THROWS(grid.index(CellId::make(0, 0, 8, 0, 0)));
    CHECK_THROWS(grid.outer_neighbors(CellId{}));
}

TEST_CASE(ball_grid_point_to_cell) {
    const BallGrid grid({.radius = 2.0, .depth = 9});
    std::mt19937_64 rng(7);
    std::uniform_real_distribution<double> radius(0.0, 2.0);
    for (const Vec3& dir : random_directions(4000, 11)) {
        const Vec3 p = dir * radius(rng);
        const std::optional<CellId> id = grid.point_to_cell(p);
        CHECK(id.has_value());
        if (!id) continue;
        CHECK(grid.is_cell(*id));
        CHECK(grid.cell(*id).contains(p, 1e-12));
    }
    const std::optional<CellId> centre = grid.point_to_cell({0.0, 0.0, 0.0});
    CHECK(centre && centre->shell() == 0 && centre->depth() == 0);
    CHECK(grid.point_to_cell({0.0, 2.0, 0.0}).has_value());
    CHECK(!grid.point_to_cell({0.0, 2.1, 0.0}).has_value());
}

TEST_CASE(ball_grid_radial_neighbours) {
    const BallGrid grid({.radius = 1.0, .depth = 7});
    for (const VolumeCell& c : grid.cells()) {
        const std::vector<CellId> outer = grid.outer_neighbors(c.id);
        const std::vector<CellId> inner = grid.inner_neighbors(c.id);
        CHECK(outer.empty() == (c.id.shell() + 1 == grid.num_shells()));
        CHECK(inner.empty() == (c.id.shell() == 0));
        CHECK(std::is_sorted(outer.begin(), outer.end()));
        for (const CellId& o : outer) {
            CHECK(grid.is_cell(o));
            CHECK(o.shell() == c.id.shell() + 1);
            const std::vector<CellId> back = grid.inner_neighbors(o);
            CHECK(std::find(back.begin(), back.end(), c.id) != back.end());
        }
        if (!outer.empty()) {
            // Finer neighbours cover the face exactly; a coarser one holds it.
            const double own = c.tri.area();
            double area = 0.0;
            for (const CellId& o : outer) area += grid.cell(o).tri.area();
            if (outer.size() > 1) {
                CHECK_NEAR(area, own, 1e-12);
            } else {
                CHECK(area >= own - 1e-12);
                CHECK(grid.cell(outer[0]).tri.contains(c.tri.centroid()));
            }
        }
    }
}
