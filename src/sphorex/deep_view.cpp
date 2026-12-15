#include "sphorex/deep_view.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace sphorex {

namespace {

/// Below this half angle (rad) a chunk's distance is taken from a sphere
/// around it: acos, which nearest_distance() rests on, keeps only about
/// 1e-8 rad there, 60 m on the Earth.
constexpr double kSmallAngle = 1e-3;

/// A chunk being walked, with its triangle.
struct Node {
    ChunkKey key;
    SphericalTri tri;
};

/// The half angle of the cone from the origin through a triangle, around
/// normalize(a + b + c).
std::pair<Vec3, double> cone_of(const SphericalTri& tri) {
    const Vec3 axis = (tri.a + tri.b + tri.c).normalized();
    double angle = 0.0;
    for (const Vec3& v : {tri.a, tri.b, tri.c}) angle = std::max(angle, angle_between(axis, v));
    return {axis, angle};
}

}  // namespace

double chunk_distance(const Vec3& eye, const ChunkBounds& b) {
    const auto [axis, angle] = cone_of(b.tri);
    if (angle >= kSmallAngle) return nearest_distance(eye, cone_patch(axis, angle, b.r_inner, b.r_outer));
    // A sphere around the corners, grown by how far the outer cap bulges
    // over its flat triangle.
    const Vec3 centre = axis * (0.5 * (b.r_inner + b.r_outer));
    double radius = 0.0;
    for (const Vec3& v : {b.tri.a, b.tri.b, b.tri.c}) {
        for (const double r : {b.r_inner, b.r_outer}) radius = std::max(radius, (v * r - centre).length());
    }
    radius += b.r_outer * (1.0 - std::cos(angle));
    return std::max(0.0, (eye - centre).length() - radius);
}

ChunkSelection::ChunkSelection(DeepBall ball, ChunkClassifier classify)
    : ball_(std::move(ball)), classify_(std::move(classify)) {}

ChunkChanges ChunkSelection::update(const Vec3& eye, const LodSettings& settings, const View* view) {
    if (!(settings.pixels_per_radian > 0.0) || !(settings.pixels > 0.0) || !(settings.hysteresis >= 0.0)) {
        throw std::invalid_argument(
            "ChunkSelection::update: pixels_per_radian and pixels must be positive, hysteresis not negative");
    }
    visited_ = 0;
    std::vector<Node> stack;
    for (int d = 0; d <= ball_.depth(); ++d) {
        if (ball_.band(d).first == ball_.band(d).second) continue;
        for (std::uint32_t g = 0; g < ball_.band_chunks(d, kMaxChunkLevel); ++g) {
            for (int base = 0; base < CellId::kNumBaseTriangles; ++base) {
                const ChunkKey key{0, g, static_cast<std::uint8_t>(base), static_cast<std::uint8_t>(d),
                                   static_cast<std::uint8_t>(kMaxChunkLevel)};
                stack.push_back({key, base_triangle(base)});
            }
        }
    }

    const double h = ball_.shell_thickness();
    std::vector<std::pair<ChunkKey, double>> selected;
    std::unordered_set<ChunkKey> split;
    while (!stack.empty()) {
        const Node node = std::move(stack.back());
        stack.pop_back();
        ++visited_;
        const ChunkKey& key = node.key;
        // As DeepBall::bounds(), with the triangle carried down.
        ChunkBounds b{key, node.tri, 0, 0, 0.0, 0.0};
        const auto [band_first, band_end] = ball_.band(key.depth);
        const std::uint64_t per = std::uint64_t{kChunkLayers} << key.level;
        b.first_shell = static_cast<std::uint32_t>(band_first + key.group * per);
        b.end_shell = static_cast<std::uint32_t>(std::min<std::uint64_t>(b.first_shell + per, band_end));
        b.r_inner = ball_.boundary(b.first_shell);
        b.r_outer = ball_.boundary(b.end_shell);

        if (view != nullptr) {
            const auto [axis, angle] = cone_of(b.tri);
            if (!view->sees(cone_patch(axis, angle, b.r_inner, b.r_outer))) continue;
        }
        if (classify_ && classify_(b) == ChunkFill::Uniform) continue;

        // How large its cells are, and how large they may be from there.
        const double cells = static_cast<double>(CellId::kNumBaseTriangles) * std::ldexp(1.0, key.cell_depth());
        const double width = b.r_outer * std::sqrt(4.0 * kPi / cells);
        const double thickness = static_cast<double>(std::min<std::uint64_t>(std::uint64_t{1} << key.level,
                                                                              b.end_shell - b.first_shell)) * h;
        const double distance = chunk_distance(eye, b);
        double allowed = settings.pixels * distance / settings.pixels_per_radian;
        if (split_.contains(key)) allowed /= 1.0 + settings.hysteresis;
        if (key.level == 0 || std::max(width, thickness) <= allowed) {
            selected.emplace_back(key, distance);
            continue;
        }
        split.insert(key);
        const std::vector<ChunkKey> children = ball_.child_chunks(key);
        const int extra = children.front().triangle_depth() - key.triangle_depth();
        const std::vector<SphericalTri> tris = subdivide(node.tri, extra);
        for (const ChunkKey& child : children) {
            const auto j = static_cast<std::size_t>(child.path & ((std::uint64_t{1} << extra) - 1));
            stack.push_back({child, tris[j]});
        }
    }

    std::sort(selected.begin(), selected.end());
    std::vector<ChunkKey> now;
    now.reserve(selected.size());
    for (const auto& [key, distance] : selected) now.push_back(key);

    ChunkChanges changes;
    std::set_difference(chunks_.begin(), chunks_.end(), now.begin(), now.end(), std::back_inserter(changes.removed));
    std::vector<std::pair<double, ChunkKey>> added;
    auto old = chunks_.begin();
    for (const auto& [key, distance] : selected) {
        while (old != chunks_.end() && *old < key) ++old;
        if (old == chunks_.end() || *old != key) added.emplace_back(distance, key);
    }
    std::sort(added.begin(), added.end());
    changes.added.reserve(added.size());
    for (const auto& [distance, key] : added) changes.added.push_back(key);

    chunks_ = std::move(now);
    split_ = std::move(split);
    return changes;
}

}  // namespace sphorex
