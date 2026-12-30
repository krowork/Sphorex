// Tests of a field over the sphere: continuous, bilinear in its cells,
// and within its bounds over any quad of the grid.
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <array>
#include <cmath>
#include <memory>
#include <random>
#include <vector>

using namespace sphorex;
using namespace sphorex_test;

namespace {

std::shared_ptr<const SurfaceMesh> mesh_of(int depth) { return std::make_shared<const SurfaceMesh>(depth); }

/// A field that is not linear: each vertex a smooth function of its place.
SphereField wavy(const std::shared_ptr<const SurfaceMesh>& mesh) {
    std::vector<double> values;
    for (const Vec3& v : mesh->vertices()) values.push_back(std::sin(3.0 * v.x) + v.y * v.z + 0.5 * v.z);
    return {mesh, values};
}

Vec3 point_in(const SphericalQuad& quad, double x, double y) {
    const std::array<double, 4> w = SphericalQuad::Place{x, y}.weights();
    return (quad.at[0] * w[0] + quad.at[1] * w[1] + quad.at[2] * w[2] + quad.at[3] * w[3]).normalized();
}

}  // namespace

TEST_CASE(sphere_field_holds_its_vertices_and_cells) {
    const auto mesh = mesh_of(4);
    const SphereField flat = SphereField::of_cells(mesh, std::vector<double>(mesh->size(), 2.5));
    for (const Vec3& dir : random_directions(50, 1)) CHECK_NEAR(flat.at(dir), 2.5, 1e-12);
    CHECK_NEAR(flat.min(), 2.5, 1e-12);
    CHECK_NEAR(flat.max(), 2.5, 1e-12);

    const SphereField field = wavy(mesh);
    for (std::size_t v = 0; v < mesh->vertices().size(); v += 7) {
        CHECK_NEAR(field.at(mesh->vertices()[v]), field.values()[v], 1e-9);
    }
    CHECK_THROWS(SphereField(mesh, std::vector<double>(3, 0.0)));
    CHECK_THROWS(SphereField(nullptr, {}));
    CHECK_THROWS(SphereField::of_cells(mesh, std::vector<double>(3, 0.0)));
}

TEST_CASE(sphere_field_is_continuous) {
    const SphereField field = wavy(mesh_of(5));
    for (const Vec3& dir : random_directions(300, 2)) {
        const Vec3 near = (dir + Vec3{1e-7, -2e-7, 1.5e-7}).normalized();
        CHECK(std::abs(field.at(dir) - field.at(near)) < 1e-4);
    }
}

TEST_CASE(sphere_field_is_within_its_range) {
    const SphereField field = wavy(mesh_of(5));
    std::mt19937_64 rng(3);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (const Vec3& dir : random_directions(30, 4)) {
        for (const int d : {0, 1, 2, 4, 5, 6, 7, 9, 20, 30}) {
            const SphericalQuad quad = surface_quad(locate_surface(dir, d));
            const auto [lo, hi] = field.range(quad, d);
            CHECK(lo <= hi);
            for (int k = 0; k < 40; ++k) {
                const double value = field.at(point_in(quad, unit(rng), unit(rng)));
                CHECK(value >= lo - 1e-9 && value <= hi + 1e-9);
            }
            // All but exact where it is a part of one cell, almost along its
            // axes: all but reached at its corners.
            if (d >= field.depth() && (d - field.depth()) % 2 == 0) {
                double reached_lo = 1e9, reached_hi = -1e9;
                for (const Vec3& c : quad.at) {
                    reached_lo = std::min(reached_lo, field.at(c));
                    reached_hi = std::max(reached_hi, field.at(c));
                }
                CHECK_NEAR(lo, reached_lo, 0.005);
                CHECK_NEAR(hi, reached_hi, 0.005);
            }
        }
    }
    const auto [lo, hi] = field.range(path_quad(0, 0, 0), 0);
    CHECK(lo >= field.min() && hi <= field.max());
    CHECK_THROWS(field.range(path_quad(0, 0, 0), -1));
}

TEST_CASE(sphere_field_ranges_chunks_of_a_deep_ball) {
    const SphereField field = wavy(mesh_of(7));
    const DeepBall ball({.radius = 6.4e6, .depth = 45});
    std::mt19937_64 rng(5);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (const Vec3& dir : random_directions(20, 6)) {
        const DeepCellId id = *ball.locate(dir * (6.4e6 - 1.0));
        for (int level = 0; level <= 22; level += 3) {
            const ChunkBounds b = ball.bounds(ball.chunk_of(id, level));
            const auto [lo, hi] = field.range(b.quad, b.key.quad_depth());
            for (int k = 0; k < 60; ++k) {
                const double value = field.at(point_in(b.quad, unit(rng), unit(rng)));
                CHECK(value >= lo - 1e-9 && value <= hi + 1e-9);
            }
        }
    }
}
