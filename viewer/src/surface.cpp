#include "surface.hpp"

#include "refine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

namespace sphorex::viewer {

namespace {

/// Shells under the top of what is drawn of a column.
std::uint32_t drawn_shells(const Scene& scene, std::size_t column) {
    std::uint32_t shells = scene.planet_cells->num_shells();
    while (shells > 0 && !drawn_solid(scene.settings, cell_kind(scene, column, shells - 1))) --shells;
    return shells;
}

/// Shells under the top of the open water of a column at least `deep` cells
/// deep, and under its bottom; none if it has not that much. `top` is
/// drawn_shells() of the column.
std::optional<std::pair<std::uint32_t, std::uint32_t>> deep_water(const Scene& scene, std::size_t column,
                                                                   std::uint32_t deep, std::uint32_t top) {
    using procgen::CellKind;
    std::uint32_t bottom = top;
    while (bottom > 0) {
        const CellKind kind = cell_kind(scene, column, bottom - 1);
        const bool open = kind == CellKind::Sea || kind == CellKind::River || kind == CellKind::Lake;
        if (!open || !drawn_solid(scene.settings, kind)) break;
        --bottom;
    }
    if (top - bottom < deep) return std::nullopt;
    return std::pair{top, bottom};
}

/// Shells under what can be stood on in a column: the bottom of deep water.
std::uint32_t ground_shells(const Scene& scene, std::size_t column) {
    const std::uint32_t top = drawn_shells(scene, column);
    const auto water = deep_water(scene, column, Walker::kDeepShells, top);
    return water ? water->second : top;
}

}  // namespace

bool surface_fits(const ViewSettings& settings) { return settings.planet && is_whole(settings); }

std::vector<std::size_t> land_columns(const Scene& scene) {
    std::vector<std::size_t> land;
    const auto& columns = scene.models.planet->columns();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (scene.models.planet->water_shells(columns[c]) > 0) continue;
        const std::uint32_t shells = drawn_shells(scene, c);
        if (shells == 0) continue;
        const procgen::CellKind top = cell_kind(scene, c, shells - 1);
        if (top != procgen::CellKind::River && top != procgen::CellKind::Lake) land.push_back(c);
    }
    return land;
}

Walker::Walker(const Scene& scene, std::size_t column)
    : up_(scene.models.planet->columns()[column].surface.tri.vertex_centroid().normalized()) {
    settle(scene);
}

void Walker::settle(const Scene& scene) {
    measure(scene);
    feet_ = ground(scene, up_);
    rise_ = lag_ = 0.0;
    surface_ = water_surface(scene, up_);
    in_water_ = surface_ > feet_;
    on_ground_ = !in_water_;
    body_ = in_water_ ? swim_height_ : eye_height_;
}

void Walker::measure(const Scene& scene) {
    const RadialLayers& layers = scene.models.planet->grid().layers();
    const double width = scene.settings.radius * std::sqrt(4.0 * kPi / static_cast<double>(scene.geometry.cells_per_shell));
    shell_ = (layers.boundary(layers.num_shells()) - layers.boundary(0)) / layers.num_shells();
    // The cells are far larger than a person: enough to see over a step of
    // the ground, and some columns around.
    eye_height_ = std::max(0.2 * width, 1.5 * shell_);
    body_radius_ = std::min(0.25 * eye_height_, 0.2 * width);
    // Low enough in the water to dive under it where it is kDeepShells deep.
    swim_height_ = std::min(eye_height_, 0.6 * shell_);
}

namespace {

/// Whether a direction is well inside a cell: not on its edge, where
/// column_at() decides which cell it is in, but in no other.
bool well_inside(const SphericalTri& tri, const Vec3& dir) {
    constexpr double kInside = 1e-9;  // far over the rounding of either test
    return tri.contains(dir, -kInside);
}


}  // namespace

std::optional<std::size_t> Walker::column_at(const Scene& scene, const Vec3& dir) const {
    const auto& columns = scene.models.planet->columns();
    const int depth = scene.models.planet->grid().depth();
    if (last_depth_ == depth && last_column_ < columns.size() && well_inside(columns[last_column_].surface.tri, dir)) {
        return last_column_;
    }
    last_column_ = scene.models.planet->column_at(dir);
    last_depth_ = depth;
    return last_column_;
}

std::uint32_t Walker::standing_shells(const Scene& scene, std::size_t column, const Vec3& dir) const {
    const std::uint32_t shells = ground_shells(scene, column);
    if (finer_ <= 0 || shells == 0) return shells;
    const terrain::VoxelPlanet& planet = *scene.models.planet;
    const SphericalTri cell = surface_triangle(locate_surface(dir, planet.grid().depth() + finer_));
    const int finer = static_cast<int>(shells) + finer_rock(planet, column, cell);
    return static_cast<std::uint32_t>(std::clamp(finer, 1, static_cast<int>(planet.grid().layers().num_shells())));
}

void Walker::set_finer(const Scene& scene, int extra) {
    extra = std::max(extra, 0);
    if (extra == finer_) return;
    finer_ = extra;
    const double floor = ground(scene, up_);
    if (floor > feet_) {
        set_feet(floor);
        rise_ = 0.0;
        on_ground_ = !in_water_;
    } else if (floor < feet_ && on_ground_) {
        on_ground_ = false;  // onto it
    }
}

double Walker::ground(const Scene& scene, const Vec3& up) const {
    const RadialLayers& layers = scene.models.planet->grid().layers();
    std::uint32_t shells = 0;
    auto count = [&](std::optional<std::size_t> column, const Vec3& dir) {
        if (column) shells = std::max(shells, standing_shells(scene, *column, dir));
    };
    // The column under the middle, and those under the body's edge that are
    // not that one: most of the body is over its middle's.
    const std::optional<std::size_t> middle = column_at(scene, up);
    count(middle, up);
    const SphericalTri* own = middle ? &scene.models.planet->columns()[*middle].surface.tri : nullptr;
    const TangentFrame frame = tangent_frame(up);
    // The same at any height: else, falling beside a wall, the body would grow
    // into it and land on its top.
    const double reach = body_radius_ / layers.boundary(0);
    constexpr int kAround = 8;
    for (int i = 0; i < kAround; ++i) {
        const double a = 2.0 * kPi * i / kAround;
        const Vec3 edge = up + (frame.east * std::cos(a) + frame.north * std::sin(a)) * reach;
        // On finer cells, under each edge of the body.
        if (finer_ > 0 || !own || !well_inside(*own, edge)) count(scene.models.planet->column_at(edge), edge);
    }
    return layers.boundary(shells);
}

double Walker::water_surface(const Scene& scene, const Vec3& up) const {
    const RadialLayers& layers = scene.models.planet->grid().layers();
    const auto column = column_at(scene, up);
    const auto water = column ? deep_water(scene, *column, kDeepShells, drawn_shells(scene, *column)) : std::nullopt;
    return water ? layers.boundary(water->first) : 0.0;
}

void Walker::set_feet(double radius) {
    lag_ += feet_ - radius;
    feet_ = radius;
    keep_eye_up();
}

void Walker::keep_eye_up() {
    // Steps up one after another (a long frame climbing a slope) add up their
    // lags: the eye stays over the feet, a quarter of the body at least.
    lag_ = std::max(lag_, -0.75 * body_);
}

void Walker::set_in_water(bool in_water) {
    if (in_water == in_water_) return;
    in_water_ = in_water;
    const double body = in_water ? swim_height_ : eye_height_;
    lag_ += body_ - body;
    body_ = body;
    keep_eye_up();
    if (in_water) on_ground_ = false;
}

void Walker::step(const Scene& scene, const Vec3& way, double distance) {
    // Straight ahead or, along a wall, as close to it as can be.
    constexpr double kTurn = kPi / 12.0;
    const Vec3 side = cross(up_, way);
    double climb = on_ground_ ? (kClimbShells + 0.2) * shell_ : 0.01 * shell_;
    // Out of the water, onto what is not much higher.
    if (in_water_) climb = std::max(climb, surface_ + (kClimbShells + 0.2) * shell_ - feet_);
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

void Walker::move(const Scene& scene, const Vec3& way, bool jump, double seconds, bool run, double swim) {
    constexpr double kSpeed = 5.0;        // walking, in eye heights per second
    constexpr double kSwimFactor = 0.5;   // swimming over walking
    constexpr double kSwimShells = 4.0;   // up or down, per second
    constexpr double kFloatShells = 1.5;  // up to the surface, per second
    constexpr double kWaterDrag = 6.0;    // per second
    constexpr double kJumpSeconds = 0.8;  // up and down again
    constexpr double kLagRate = 14.0;     // per second
    const double height = (kJumpShells + 0.3) * shell_;
    const double gravity = 8.0 * height / (kJumpSeconds * kJumpSeconds);
    seconds = std::clamp(seconds, 0.0, 0.1);  // a long frame does not go far
    swim = std::clamp(swim, -1.0, 1.0);

    lag_ *= std::exp(-kLagRate * seconds);
    if (jump && on_ground_ && !in_water_) {
        rise_ = 0.5 * gravity * kJumpSeconds;
        on_ground_ = false;
    }

    // In steps short enough not to go through anything.
    const Vec3 flat = way - up_ * dot(way, up_);
    const double walking = kSpeed * (run ? kRunFactor : 1.0) * eye_height_ * std::min(1.0, flat.length());
    const int steps = std::max(1, static_cast<int>(std::ceil(std::max(walking * seconds / body_radius_, seconds / 0.02))));
    const double dt = seconds / steps;
    for (int i = 0; i < steps; ++i) {
        const double speed = in_water_ ? kSwimFactor * walking : walking;
        if (speed > 0.0) {
            const Vec3 ahead = flat - up_ * dot(flat, up_);
            step(scene, ahead.normalized(), speed * dt);
        }
        surface_ = water_surface(scene, up_);
        // In the water once the feet are well under its surface.
        set_in_water(surface_ > 0.0 && feet_ < surface_ - (in_water_ ? 0.0 : 0.3 * shell_));
        if (in_water_) {
            // Afloat with the eye a little over the surface; no higher.
            const double afloat = surface_ + 0.15 * shell_ - swim_height_;
            const double wanted = swim != 0.0 ? swim * kSwimShells * shell_ : feet_ < afloat ? kFloatShells * shell_ : 0.0;
            rise_ += (wanted - rise_) * (1.0 - std::exp(-kWaterDrag * dt));
            feet_ += rise_ * dt;
            if (feet_ > afloat && rise_ > 0.0) {
                feet_ = std::max(afloat, feet_ - rise_ * dt);
                rise_ = 0.0;
            }
            const double floor = ground(scene, up_);
            if (feet_ < floor) {
                set_feet(floor);
                rise_ = std::max(rise_, 0.0);
            }
            continue;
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
