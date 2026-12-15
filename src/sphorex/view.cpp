#include "sphorex/view.hpp"

#include "sphorex/cell_id.hpp"
#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace sphorex {

namespace {

/// Slack for the rounding of the GPU's floats (rad, and share of the radius).
constexpr double kSlack = 1e-5;

double angle_to(const Vec3& unit, const Vec3& p) {
    const double length = p.length();
    return length > 0.0 ? std::acos(std::clamp(dot(unit, p) / length, -1.0, 1.0)) : std::numbers::pi;
}

Vec3 vertex(std::span<const float> positions, std::size_t i) {
    return {positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]};
}

}  // namespace

Patch point_patch(std::span<const float> positions) {
    Patch patch;
    const std::size_t count = positions.size() / 3;
    if (count == 0) return patch;
    Vec3 sum, low = vertex(positions, 0), high = low;
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 p = vertex(positions, i);
        const double length = p.length();
        if (length > 0.0) sum = sum + p / length;
        patch.highest = std::max(patch.highest, length);
        patch.lowest = i == 0 ? length : std::min(patch.lowest, length);
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    if (sum.length() > 0.0) patch.direction = sum.normalized();
    patch.center = 0.5 * (low + high);
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 p = vertex(positions, i);
        patch.angle = std::max(patch.angle, angle_to(patch.direction, p));
        patch.radius = std::max(patch.radius, (p - patch.center).length());
    }
    // A cone wider than half the space does not hold the triangles between its points.
    if (patch.angle >= 0.5 * std::numbers::pi) patch.angle = std::numbers::pi;
    return patch;
}

Patch cone_patch(const Vec3& direction, double angle, double lowest, double highest) {
    Patch patch{direction, angle, highest, lowest, {}, 0.0};
    const double middle = 0.5 * (lowest + highest);
    patch.center = direction * middle;
    // The farthest points from the centre are on the rim, at either radius.
    for (const double r : {lowest, highest}) {
        const double squared = r * r + middle * middle - 2.0 * r * middle * std::cos(angle);
        patch.radius = std::max(patch.radius, std::sqrt(std::max(0.0, squared)));
    }
    return patch;
}

View::View(const Vec3& eye_in, std::span<const float, 16> clip, double opaque) : eye(eye_in), opaque_radius(opaque) {
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const std::size_t row = i / 2;  // x, then y
        const double sign = i % 2 == 0 ? 1.0 : -1.0;
        std::array<double, 4>& side = sides[i];
        for (std::size_t k = 0; k < 4; ++k) {
            side[k] = static_cast<double>(clip[4 * k + 3]) + sign * static_cast<double>(clip[4 * k + row]);
        }
        const double length = Vec3{side[0], side[1], side[2]}.length();
        for (double& x : side) x /= length;
    }
}

bool View::sees(const Patch& patch) const {
    for (const auto& [a, b, c, d] : sides) {
        if (dot({a, b, c}, patch.center) + d < -patch.radius - kSlack * patch.highest) return false;
    }
    const double distance = eye.length();
    if (opaque_radius <= 0.0 || distance <= opaque_radius || patch.highest <= opaque_radius) return true;
    // Over the horizon: the sight line that grazes the ball reaches the
    // patch's top no farther round than this.
    const double horizon = std::acos(opaque_radius / distance) + std::acos(opaque_radius / patch.highest);
    return angle_to(patch.direction, eye) - patch.angle <= horizon + kSlack;
}

double pixels_per_radian(double fovy, double pixels) { return pixels / (2.0 * std::tan(0.5 * fovy)); }

int detail_level(std::span<const double> cell_angles, double radius, double distance, double pixels_per_radian,
                 double pixels) {
    if (!(distance > 0.0)) return 0;
    int level = 0;
    for (std::size_t i = 1; i < cell_angles.size(); ++i) {
        if (cell_angles[i] * radius / distance * pixels_per_radian <= pixels) level = static_cast<int>(i);
    }
    return level;
}

int refine_depths(double cell_angle, double step, double radius, double distance, double pixels_per_radian,
                  double pixels, int most) {
    if (!(distance > 0.0)) return std::max(most, 0);
    if (step / distance * pixels_per_radian < pixels) return 0;
    // Each depth halves their area.
    double size = cell_angle * radius / distance * pixels_per_radian;
    int depths = 0;
    while (depths < most && size > pixels) {
        size /= std::numbers::sqrt2;
        ++depths;
    }
    return depths;
}

void limit_refinement(std::span<int> extra, std::span<const double> distance, std::size_t cells,
                      std::size_t budget) {
    if (distance.size() != extra.size()) throw std::invalid_argument("limit_refinement: one distance per patch");
    std::vector<std::size_t> refined;
    std::size_t total = 0;
    for (std::size_t p = 0; p < extra.size(); ++p) {
        if (extra[p] <= 0) continue;
        refined.push_back(p);
        total += cells << extra[p];
    }
    // Farthest first.
    std::ranges::sort(refined, [&](std::size_t a, std::size_t b) { return distance[a] > distance[b]; });
    // One depth less from each in turn, then again, as long as they are over.
    while (total > budget && !refined.empty()) {
        for (std::size_t i = 0; i < refined.size() && total > budget; ++i) {
            int& e = extra[refined[i]];
            if (e <= 0) continue;
            // cells·2^e less cells·2^(e−1); from 1 to 0, all of its cells.
            total -= e == 1 ? cells << 1 : cells << (e - 1);
            --e;
        }
        std::erase_if(refined, [&](std::size_t p) { return extra[p] <= 0; });
    }
}

Vec3 nearest_point(const Vec3& eye, const Patch& patch) {
    const double e = eye.length();
    if (e <= 0.0) return eye;
    const Vec3 up = eye / e;
    // The nearest points are on the side of the cone towards the eye, `off`
    // from it (or anywhere in it, if the eye is within its angle).
    const double towards = angle_to(patch.direction, eye);
    Vec3 side = up;
    double off = 0.0;
    if (patch.angle < std::numbers::pi && towards > patch.angle) {
        off = towards - patch.angle;
        // From the axis, `angle` of the way to the eye's direction.
        side = (patch.direction * std::sin(off) + up * std::sin(patch.angle)) / std::sin(towards);
    }
    // Along that side, the distance to the eye is least at the foot of the
    // perpendicular from the eye, within the radii.
    return side * std::clamp(e * std::cos(off), patch.lowest, patch.highest);
}

double nearest_distance(const Vec3& eye, const Patch& patch) { return (nearest_point(eye, patch) - eye).length(); }

double detail_pixels(double seen) { return kDetailPixels / std::clamp(seen, kLeastSeen, 1.0); }

std::vector<int> coarse_depths(int depth) {
    std::vector<int> depths;
    if (depth < kCoarseFromDepth) return depths;
    for (int d = depth - 2; d >= kCoarsestDepth; d -= 2) depths.push_back(d);
    return depths;
}

std::vector<double> coarse_means(std::span<const double> values, int shift) {
    if (shift < 0 || shift >= 64 || values.size() % (std::size_t{1} << shift) != 0) {
        throw std::invalid_argument("coarse_means: needs whole runs of 2^shift values");
    }
    const std::size_t run = std::size_t{1} << shift;
    std::vector<double> means(values.size() / run);
    for (std::size_t j = 0; j < means.size(); ++j) {
        double sum = 0.0;
        std::size_t count = 0;
        for (const double x : values.subspan(j * run, run)) {
            if (std::isnan(x)) continue;
            sum += x;
            ++count;
        }
        means[j] = count > 0 ? sum / static_cast<double>(count) : std::numeric_limits<double>::quiet_NaN();
    }
    return means;
}

std::uint32_t shell_stride(const RadialLayers& layers, double cell_length) {
    const std::uint32_t shells = layers.num_shells();
    std::uint32_t stride = 1;
    for (std::uint32_t wider = 2; wider <= shells; wider *= 2) {
        // The thickest run of `wider` shells, from a multiple of it.
        double thickest = 0.0;
        for (std::uint32_t k = 0; k < shells; k += wider) {
            thickest = std::max(thickest, layers.boundary(std::min(k + wider, shells)) - layers.boundary(k));
        }
        if (thickest > cell_length) break;
        stride = wider;
    }
    return stride;
}

std::uint32_t nearest_boundary_index(const RadialLayers& layers, double r, std::uint32_t stride) {
    if (stride == 0) throw std::invalid_argument("nearest_boundary: stride must be at least 1");
    const std::uint32_t shells = layers.num_shells();
    // The last of the boundaries every `stride` at or under r, then the next one.
    std::uint32_t low = 0, high = (shells - 1) / stride;  // in strides; high·stride < shells
    if (layers.boundary(high * stride) <= r) {
        low = high;
    } else {
        while (high - low > 1) {
            const std::uint32_t middle = low + (high - low) / 2;
            (layers.boundary(middle * stride) <= r ? low : high) = middle;
        }
    }
    const std::uint32_t above = std::min((low + 1) * stride, shells);
    return r - layers.boundary(low * stride) <= layers.boundary(above) - r ? low * stride : above;
}

double nearest_boundary(const RadialLayers& layers, double r, std::uint32_t stride) {
    if (stride == 0) throw std::invalid_argument("nearest_boundary: stride must be at least 1");
    if (std::isnan(r)) return r;
    return layers.boundary(nearest_boundary_index(layers, r, stride));
}

std::array<std::uint32_t, 2> group_shells(const RadialLayers& layers, std::uint32_t first, std::uint32_t end,
                                          std::uint32_t stride) {
    if (first >= end) return {first, end};
    const std::uint32_t shells = layers.num_shells();
    std::uint32_t low = nearest_boundary_index(layers, layers.boundary(std::min(first, shells)), stride);
    std::uint32_t high = nearest_boundary_index(layers, layers.boundary(std::min(end, shells)), stride);
    if (high <= low) {
        // One stride deep, from the boundary under it, or under the top.
        high = std::min(low + stride, shells);
        if (high <= low) low = (shells - 1) / stride * stride;
    }
    return {low, high};
}

CoarseLevel coarse_level(int depth, int grid_depth) {
    if (depth < 0 || depth >= grid_depth || grid_depth > CellId::kMaxDepth) {
        throw std::invalid_argument("coarse_level: needs 0 <= depth < grid_depth <= 40");
    }
    const SurfaceTiling tiling(depth);
    CoarseLevel level;
    level.depth = depth;
    level.shift = grid_depth - depth;
    level.tris.reserve(tiling.size());
    level.across.reserve(tiling.size());
    for (std::size_t j = 0; j < tiling.size(); ++j) {
        level.tris.push_back(tiling.tri(j));
        level.across.push_back(tiling.neighbors(j));
    }
    return level;
}

}  // namespace sphorex
