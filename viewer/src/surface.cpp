#include "surface.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sphorex::viewer {

namespace {

/// Shells under the top of what is drawn of a column.
std::uint32_t drawn_shells(const Scene& scene, std::size_t column) {
    std::uint32_t shells = scene.planet_cells->num_shells();
    while (shells > 0 && !drawn_solid(scene.settings, cell_kind(scene, column, shells - 1))) --shells;
    return shells;
}

}  // namespace

bool surface_fits(const ViewSettings& settings) { return settings.planet && is_whole(settings); }

std::vector<std::size_t> land_columns(const Scene& scene) {
    std::vector<std::size_t> land;
    const auto& columns = scene.planet->columns();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (scene.planet->water_shells(columns[c]) > 0) continue;
        const std::uint32_t shells = drawn_shells(scene, c);
        if (shells == 0) continue;
        const procgen::CellKind top = cell_kind(scene, c, shells - 1);
        if (top != procgen::CellKind::River && top != procgen::CellKind::Lake) land.push_back(c);
    }
    return land;
}

Walker::Walker(const Scene& scene, std::size_t column)
    : up_(scene.planet->columns()[column].surface.tri.vertex_centroid().normalized()) {
    settle(scene);
}

void Walker::settle(const Scene& scene) {
    measure(scene);
    feet_ = ground(scene, up_);
    rise_ = lag_ = 0.0;
    on_ground_ = true;
}

void Walker::measure(const Scene& scene) {
    const RadialLayers& layers = scene.planet->grid().layers();
    const double width = scene.settings.radius * std::sqrt(4.0 * kPi / static_cast<double>(scene.cells_per_shell));
    shell_ = (layers.boundary(layers.num_shells()) - layers.boundary(0)) / layers.num_shells();
    // The cells are far larger than a person: enough to see over a step of
    // the ground, and some columns around.
    eye_height_ = std::max(0.2 * width, 1.5 * shell_);
    body_radius_ = std::min(0.25 * eye_height_, 0.2 * width);
}

double Walker::ground(const Scene& scene, const Vec3& up) const {
    const ViewSettings& s = scene.settings;
    const RadialLayers& layers = scene.planet->grid().layers();
    const double radius = 0.5 * (layers.boundary(0) + layers.boundary(layers.num_shells()));
    std::uint32_t shells = 0;
    auto look = [&](const Vec3& towards) {
        const auto id = point_to_cell(towards.normalized() * radius, s.depth, s.num_shells, s.radial_mode, s.r_min, s.radius);
        const auto column = id ? scene.planet->column_index(*id) : std::nullopt;
        if (column) shells = std::max(shells, drawn_shells(scene, *column));
    };
    look(up);
    const TangentFrame frame = tangent_frame(up);
    // The same at any height: else, falling beside a wall, the body would grow
    // into it and land on its top.
    const double reach = body_radius_ / layers.boundary(0);
    constexpr int kAround = 8;
    for (int i = 0; i < kAround; ++i) {
        const double a = 2.0 * kPi * i / kAround;
        look(up + (frame.east * std::cos(a) + frame.north * std::sin(a)) * reach);
    }
    return layers.boundary(shells);
}

void Walker::set_feet(double radius) {
    lag_ += feet_ - radius;
    feet_ = radius;
}

void Walker::step(const Scene& scene, const Vec3& way, double distance) {
    // Straight ahead or, along a wall, as close to it as can be.
    constexpr double kTurn = kPi / 12.0;
    const Vec3 side = cross(up_, way);
    const double climb = on_ground_ ? (kClimbShells + 0.2) * shell_ : 0.01 * shell_;
    for (const int turn : {0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5}) {
        const double angle = turn * kTurn;
        const Vec3 ahead = way * std::cos(angle) + side * std::sin(angle);
        const Vec3 next = (up_ + ahead * (distance * std::cos(angle) / feet_)).normalized();
        const double height = ground(scene, next);
        if (height > feet_ + climb) continue;
        up_ = next;
        if (on_ground_) {
            if (height >= feet_ - climb) set_feet(height);
            else on_ground_ = false;
        }
        return;
    }
}

void Walker::move(const Scene& scene, const Vec3& way, bool jump, double seconds, bool run) {
    constexpr double kSpeed = 5.0;        // walking, in eye heights per second
    constexpr double kJumpSeconds = 0.8;  // up and down again
    constexpr double kLagRate = 14.0;     // per second
    const double height = (kJumpShells + 0.3) * shell_;
    const double gravity = 8.0 * height / (kJumpSeconds * kJumpSeconds);
    seconds = std::clamp(seconds, 0.0, 0.1);  // a long frame does not go far

    lag_ *= std::exp(-kLagRate * seconds);
    if (jump && on_ground_) {
        rise_ = 0.5 * gravity * kJumpSeconds;
        on_ground_ = false;
    }

    // In steps short enough not to go through anything.
    const Vec3 flat = way - up_ * dot(way, up_);
    const double speed = kSpeed * (run ? kRunFactor : 1.0) * eye_height_ * std::min(1.0, flat.length());
    const int steps = std::max(1, static_cast<int>(std::ceil(std::max(speed * seconds / body_radius_, seconds / 0.02))));
    const double dt = seconds / steps;
    for (int i = 0; i < steps; ++i) {
        if (speed > 0.0) {
            const Vec3 ahead = flat - up_ * dot(flat, up_);
            step(scene, ahead.normalized(), speed * dt);
        }
        if (on_ground_) continue;
        feet_ += rise_ * dt - 0.5 * gravity * dt * dt;
        rise_ -= gravity * dt;
        const double floor = ground(scene, up_);
        if (feet_ <= floor) {
            feet_ = floor;
            rise_ = 0.0;
            on_ground_ = true;
        }
    }
}

}  // namespace sphorex::viewer
