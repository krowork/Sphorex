// Tests of which parts of a scene the camera sees (no window or GPU required).
#include "culling.hpp"
#include "scene_layers.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

/// A view from `eye` towards `target`, with a square window this wide (tangent of half its angle).
View look(const Vec3& eye, const Vec3& target, double half, double opaque) {
    const Vec3 ahead = (target - eye).normalized();
    const Vec3 right = cross(ahead, Vec3{0.0, 0.0, 1.0}).normalized();
    const Vec3 up = cross(right, ahead);
    // Clip x, y and w of a point; z is not used.
    const std::array<Vec3, 4> rows{right / half, up / half, Vec3{}, ahead};
    std::array<float, 16> clip{};
    for (std::size_t r = 0; r < 4; ++r) {
        clip[r] = static_cast<float>(rows[r].x);
        clip[4 + r] = static_cast<float>(rows[r].y);
        clip[8 + r] = static_cast<float>(rows[r].z);
        clip[12 + r] = static_cast<float>(-dot(rows[r], eye));
    }
    return View(eye, clip, opaque);
}

/// Whether a point is in the window and no ball of radius `opaque` hides it.
bool point_in_sight(const View& view, const Vec3& p, double opaque) {
    for (const auto& [a, b, c, d] : view.sides) {
        if (dot({a, b, c}, p) + d < 0.0) return false;
    }
    const Vec3 way = p - view.eye;
    const double t = std::clamp(-dot(view.eye, way) / way.length_squared(), 0.0, 1.0);
    return (view.eye + way * t).length() >= opaque;
}

Scene whole_grid() {
    ViewSettings s;
    s.depth = 7;
    s.num_shells = 2;
    return build_scene(s);
}

}  // namespace

TEST_CASE(patches_hold_their_triangles) {
    const Scene scene = whole_grid();
    constexpr std::size_t kFloats = 9 * 50;
    bool held = true;
    for (std::size_t first = 0; first + kFloats <= scene.positions.size(); first += kFloats) {
        const auto part = std::span(scene.positions).subspan(first, kFloats);
        const Patch patch = triangle_patch(part);
        const Patch cone = cone_patch(patch.direction, patch.angle, 0.9, 1.0);
        for (std::size_t i = 0; i < kFloats; i += 3) {
            const Vec3 p{part[i], part[i + 1], part[i + 2]};
            held = held && (p - patch.center).length() <= patch.radius + 1e-9 && p.length() <= patch.highest + 1e-9 &&
                   dot(p.normalized(), patch.direction) >= std::cos(patch.angle) - 1e-9;
            for (const double r : {0.9, 0.95, 1.0}) {
                held = held && (p.normalized() * r - cone.center).length() <= cone.radius + 1e-6;
            }
        }
    }
    CHECK(held);
    // Triangles around the origin are in every direction.
    const std::array<float, 9> around{1.0f, 0.0f, 0.0f, -1.0f, 0.1f, 0.0f, 0.0f, -1.0f, 0.0f};
    CHECK(triangle_patch(around).angle > 3.14);
}

TEST_CASE(nothing_in_sight_is_culled) {
    const Scene scene = whole_grid();
    const double opaque = opaque_radius(scene);
    constexpr std::size_t kFloats = 9 * 64;
    for (const double distance : {1.02, 1.5, 4.0}) {
        for (const double half : {0.1, 0.5}) {
            const Vec3 eye = Vec3{0.5, -0.7, 0.4}.normalized() * distance;
            const View view = look(eye, {0.0, 0.2, 0.1}, half, opaque);
            std::size_t seen = 0, patches = 0;
            bool none_lost = true;
            for (std::size_t first = 0; first < scene.positions.size(); first += kFloats) {
                const std::size_t count = std::min(kFloats, scene.positions.size() - first);
                const auto part = std::span(scene.positions).subspan(first, count);
                ++patches;
                if (view.sees(triangle_patch(part))) {
                    ++seen;
                    continue;
                }
                for (std::size_t i = 0; i < count; i += 3) {
                    none_lost = none_lost && !point_in_sight(view, {part[i], part[i + 1], part[i + 2]}, opaque);
                }
            }
            CHECK(none_lost);
            CHECK(seen > 0 && seen < patches * 6 / 10);  // the far side, at least, is
        }
    }
}

TEST_CASE(only_a_whole_ball_hides_its_far_side) {
    const Scene scene = whole_grid();
    const double opaque = opaque_radius(scene);
    CHECK(opaque > 0.99 && opaque < 1.0);
    ViewSettings s = scene.settings;
    s.cut = HemisphereCut::PositiveX;
    CHECK(!is_whole(s) && opaque_radius(build_scene(s)) == 0.0);
    s = scene.settings;
    s.explode = 0.2;
    CHECK(!is_whole(s) && opaque_radius(build_scene(s)) == 0.0);
    // The far side, seen through where there is no ball, or from within it.
    const Patch far_side = cone_patch({-1.0, 0.0, 0.0}, 0.1, 0.99, 1.0);
    CHECK(!look({3.0, 0.0, 0.0}, {}, 0.5, opaque).sees(far_side));
    CHECK(look({3.0, 0.0, 0.0}, {}, 0.5, 0.0).sees(far_side));
    CHECK(look({0.5, 0.0, 0.0}, {}, 0.5, opaque).sees(far_side));
    // What stands high enough shows over the horizon.
    const Vec3 over{std::cos(1.5), std::sin(1.5), 0.0};
    CHECK(!look({3.0, 0.0, 0.0}, {}, 0.5, opaque).sees(cone_patch(over, 0.01, 0.99, 1.0)));
    CHECK(look({3.0, 0.0, 0.0}, {}, 0.5, opaque).sees(cone_patch(over, 0.01, 0.99, 1.2)));
}

TEST_CASE(cloud_blocks_split_the_faces_by_columns) {
    ViewSettings s;
    s.planet = true;
    apply_planet_grid_defaults(s);
    s.depth = 6;
    s.config.climate.grid_depth = 2;
    Scene scene = build_scene(s);
    CHECK(update_clouds(scene, 10.0, 10.0));
    const std::size_t columns = scene.planet->columns().size();
    const std::size_t block_columns = cloud_block_columns(columns);
    CHECK(block_columns == 2 && cloud_block_columns(48) == 1 && cloud_block_columns(48u << 14) == 512);
    const CloudFaces& clouds = scene.cloud_layer;
    for (const CloudFaces* faces : {&clouds, &std::as_const(scene.cloud_layer.rain)}) {
        CHECK(faces->blocks.size() * block_columns == columns);
        CHECK(faces->blocks.back().caps_end == faces->caps.size());
        CHECK(faces->blocks.back().walls_end == faces->walls.size());
        bool right = true;
        std::uint32_t cap = 0, wall = 0;
        for (std::size_t b = 0; b < faces->blocks.size(); ++b) {
            const CloudFaces::Block& block = faces->blocks[b];
            auto in_block = [&](const CloudFace& face) {
                return static_cast<std::size_t>(face.column) / block_columns == b && face.first >= block.first &&
                       face.end <= block.end;
            };
            for (; cap < block.caps_end; ++cap) right = right && in_block(faces->caps[cap]);
            for (; wall < block.walls_end; ++wall) right = right && in_block(faces->walls[wall]);
        }
        CHECK(right);
    }
}
