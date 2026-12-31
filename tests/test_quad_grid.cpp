// Tests of the quads: the two triangles of each, how they nest, and what is
// across their edges.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <vector>
#include <cstddef>
#include <array>
#include <algorithm>
#include <sphorex/sphorex.hpp>

#include <cmath>
#include <cstdint>
#include <random>
#include <set>

using namespace sphorex;
using namespace sphorex_test;

TEST_CASE(quad_grid_pairs_the_triangles_of_a_depth) {
    for (int depth = 0; depth <= 8; ++depth) {
        std::set<QuadPath> quads;
        for (int base = 0; base < kBaseTriangles; ++base) {
            for (std::uint64_t path = 0; path < (std::uint64_t{1} << depth); ++path) {
                const TrianglePath triangle{static_cast<std::uint8_t>(base), path};
                const QuadPath quad = quad_of(triangle, depth);
                quads.insert(quad);
                const auto both = triangles_of(quad, depth);
                CHECK(both[0] == triangle || both[1] == triangle);
                // Its corners are the triangle's, to the bit.
                const SphericalTri half = path_quad(quad.base, depth, quad.path).halves()[both[0] == triangle ? 0 : 1];
                const SphericalTri same = path_triangle(base, depth, path);
                CHECK(half.a == same.a && half.b == same.b && half.c == same.c);
            }
        }
        CHECK(quads.size() == (std::size_t{24} << depth));
        CHECK(quads.size() == static_cast<std::size_t>(quad_bases(depth)) << quad_bits(depth));
        double area = 0.0;
        for (const QuadPath& quad : quads) area += path_quad(quad.base, depth, quad.path).area();
        CHECK_NEAR(area, 4.0 * kPi, 1e-9);
    }
}

TEST_CASE(quad_grid_neighbours_share_their_edges) {
    std::mt19937_64 rng(3);
    for (const int depth : {0, 1, 2, 5, 8, 21, 44, 45, 52, 54}) {
        for (int i = 0; i < 500; ++i) {
            const QuadPath quad{static_cast<std::uint8_t>(rng() % static_cast<unsigned>(quad_bases(depth))),
                                rng() & ((std::uint64_t{1} << quad_bits(depth)) - 1)};
            const SphericalQuad at = path_quad(quad.base, depth, quad.path);
            for (int e = 0; e < 4; ++e) {
                const QuadAcross next = quad_across(quad, depth, e);
                CHECK(next.quad != quad);
                const auto [from, to] = at.edge(e);
                const auto [there, back] = path_quad(next.quad.base, depth, next.quad.path).edge(next.edge);
                CHECK(from == back && to == there);
                const QuadAcross again = quad_across(next.quad, depth, next.edge);
                CHECK(again.quad == quad && again.edge == e);
            }
        }
    }
}

TEST_CASE(quad_grid_quarters_are_the_quads_two_depths_finer) {
    for (const int depth : {0, 1, 2, 3}) {
        for (int base = 0; base < quad_bases(depth); ++base) {
            const SphericalQuad whole = path_quad(base, depth, 0);
            const auto quarters = whole.quarters();
            double area = 0.0;
            for (std::uint64_t digit = 0; digit < 4; ++digit) {
                CHECK(quarters[digit].at == path_quad(base, depth + 2, digit).at);
                CHECK(quarters[digit].apex == path_quad(base, depth + 2, digit).apex);
                area += quarters[digit].area();
            }
            CHECK_NEAR(area, whole.area(), 1e-12);
        }
    }
}

TEST_CASE(quad_grid_finds_the_quad_that_holds_a_direction) {
    for (const Vec3& dir : random_directions(300, 11)) {
        for (const int depth : {0, 1, 2, 7, 12, 31, 44, 45, 52, 54}) {
            const QuadHolding in = quad_holding(dir, depth);
            CHECK(fine_contains(in.quad, dir));
            CHECK(in.quad.at == path_quad(in.path.base, depth, in.path.path).at);
            if (depth < 2) continue;
            const QuadHolding over = quad_holding(dir, depth - 2);
            CHECK(over.path == (QuadPath{in.path.base, in.path.path >> 2}));
            CHECK(quad_holding(over, dir, 1).path == in.path);
        }
    }
}

TEST_CASE(quad_grid_places_are_bilinear_and_one_across_an_edge) {
    std::mt19937_64 rng(12);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const auto point = [](const SphericalQuad& q, double x, double y) {
        const std::array<double, 4> w = SphericalQuad::Place{x, y}.weights();
        return (q.at[0] * w[0] + q.at[1] * w[1] + q.at[2] * w[2] + q.at[3] * w[3]).normalized();
    };
    for (const Vec3& dir : random_directions(200, 13)) {
        for (const int depth : {0, 1, 4, 9, 17, 26}) {
            const QuadHolding in = quad_holding(dir, depth);
            const double eps = 1e-9 + 1e-15 * std::ldexp(1.0, depth);
            // There and back.
            const double x = unit(rng), y = unit(rng);
            const SphericalQuad::Place place = in.quad.place(point(in.quad, x, y));
            CHECK_NEAR(place.x, x, eps);
            CHECK_NEAR(place.y, y, eps);
            for (std::size_t k = 0; k < 4; ++k) CHECK_NEAR(in.quad.place(in.quad.at[k]).weights()[k], 1.0, eps);
            // On an edge only its ends weigh, as much from both sides.
            for (int e = 0; e < 4; ++e) {
                const auto [from, to] = in.quad.edge(e);
                const Vec3 on = (from * x + to * (1.0 - x)).normalized();
                const QuadAcross next = quad_across(in.path, depth, e);
                const auto here = in.quad.place(on).weights();
                const auto there = path_quad(next.quad.base, depth, next.quad.path).place(on).weights();
                CHECK_NEAR(here[static_cast<std::size_t>(e)], x, eps);
                CHECK_NEAR(here[static_cast<std::size_t>((e + 1) % 4)], 1.0 - x, eps);
                CHECK_NEAR(there[static_cast<std::size_t>(next.edge)], 1.0 - x, eps);
            }
        }
    }
}

TEST_CASE(quad_grid_parts_lie_within_the_places_of_their_corners) {
    std::mt19937_64 rng(14);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (const Vec3& dir : random_directions(100, 15)) {
        for (const int depth : {0, 1, 4, 5}) {
            for (const int finer : {1, 2, 3, 6}) {
                const QuadPath part = quad_holding(dir, depth + finer).path;
                const auto over = quads_over(part, depth + finer, depth);
                if (finer < 3) CHECK((over[0] == over[1]) == (finer == 2));
                const auto halves = path_quad(part.base, depth + finer, part.path).halves();
                for (std::size_t h = 0; h < 2; ++h) {
                    const SphericalQuad outer = path_quad(over[h].base, depth, over[h].path);
                    const SphericalTri& t = halves[h];
                    double left = 1.0, right = 0.0, low = 1.0, high = 0.0;
                    for (const Vec3& corner : {t.a, t.b, t.c}) {
                        CHECK(outer.halves()[0].contains(corner, 1e-12) || outer.halves()[1].contains(corner, 1e-12));
                        const SphericalQuad::Place p = outer.place(corner);
                        left = std::min(left, p.x);
                        right = std::max(right, p.x);
                        low = std::min(low, p.y);
                        high = std::max(high, p.y);
                    }
                    for (int i = 0; i < 20; ++i) {
                        const Vec3 at = (t.a * unit(rng) + t.b * unit(rng) + t.c * unit(rng)).normalized();
                        const SphericalQuad::Place p = outer.place(at);
                        CHECK(p.x >= left - 1e-9 && p.x <= right + 1e-9 && p.y >= low - 1e-9 && p.y <= high + 1e-9);
                    }
                }
            }
        }
    }
}

TEST_CASE(quad_grid_reaches_every_quad_that_shares_some_area) {
    for (const int from : {1, 2, 5}) {
        for (const int to : {0, 1, 3, 6, 8}) {
            for (const Vec3& dir : random_directions(10, 16)) {
                const QuadHolding in = quad_holding(dir, from);
                const std::vector<QuadHolding> reached = quads_reached(in.path, in.quad, from, to);
                std::set<QuadPath> expected, got;
                for (const Vec3& at : random_directions(4000, 17)) {
                    if (quad_holding(at, from).path == in.path) expected.insert(quad_holding(at, to).path);
                }
                for (const QuadHolding& q : reached) {
                    got.insert(q.path);
                    CHECK(q.quad.at == path_quad(q.path.base, to, q.path.path).at);
                }
                CHECK(got.size() == reached.size());
                CHECK(std::ranges::includes(got, expected));
                const int finer = to - from;
                if (finer <= 0) CHECK(got.size() <= 2);
                if (finer % 2 == 0) CHECK(got.size() == (finer > 0 ? std::size_t{1} << finer : 1u));
            }
        }
    }
}
