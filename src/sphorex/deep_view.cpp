#include "sphorex/deep_view.hpp"

#include <algorithm>
#include <array>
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

/// A chunk being walked, with its quad.
struct Node {
    ChunkKey key;
    SphericalQuad quad;
    bool hidden = false;  ///< out of the view: walked only for what was split to stay so
};

/// chunk_distance(), with the chunk's cone.
double distance_to(const Vec3& eye, const ChunkBounds& b, const Cone& cone) {
    if (cone.angle >= kSmallAngle) return nearest_distance(eye, cone_patch(cone.axis, cone.angle, b.r_inner, b.r_outer));
    // A sphere around the corners, grown by how far the outer cap bulges
    // over its flat triangles.
    const Vec3 centre = cone.axis * (0.5 * (b.r_inner + b.r_outer));
    double radius = 0.0;
    for (const Vec3& v : b.quad.at) {
        for (const double r : {b.r_inner, b.r_outer}) radius = std::max(radius, (v * r - centre).length());
    }
    radius += b.r_outer * (1.0 - std::cos(cone.angle));
    return std::max(0.0, (eye - centre).length() - radius);
}

/// The chunks the walk starts from: those of the coarsest level, one per
/// base quad over each group of each band.
std::vector<Node> roots(const DeepBall& ball) {
    std::vector<Node> out;
    for (int d = 0; d <= ball.depth(); ++d) {
        const auto [first, end] = ball.band(d);
        if (first == end) continue;
        for (std::uint32_t g = 0; g < ball.band_chunks(d, kMaxChunkLevel); ++g) {
            for (int base = 0; base < quad_bases(d); ++base) {
                const ChunkKey key{0, g, static_cast<std::uint8_t>(base), static_cast<std::uint8_t>(d),
                                   static_cast<std::uint8_t>(kMaxChunkLevel)};
                out.push_back({key, path_quad(base, d & 1, 0)});
            }
        }
    }
    return out;
}

/// How large a chunk's cells are: the larger of the side of a square of
/// their mean outer face and their thickness.
double cell_size(const DeepBall& ball, const ChunkBounds& b) {
    const ChunkKey& key = b.key;
    const double cells = std::ldexp(24.0, key.cell_depth());
    const double width = b.r_outer * std::sqrt(4.0 * kPi / cells);
    const double thickness = static_cast<double>(std::min<std::uint64_t>(std::uint64_t{1} << key.level,
                                                                          b.end_shell - b.first_shell)) *
                             ball.shell_thickness();
    return std::max(width, thickness);
}

/// What changed from the chunks `before` to those selected, both sorted:
/// those that went out, and those that came in, the nearest first.
ChunkChanges changes_from(const std::vector<ChunkKey>& before, const std::vector<ChunkKey>& now,
                          const std::vector<SelectedChunk>& selected) {
    ChunkChanges changes;
    std::set_difference(before.begin(), before.end(), now.begin(), now.end(), std::back_inserter(changes.removed));
    std::vector<std::pair<double, ChunkKey>> added;
    auto old = before.begin();
    for (const SelectedChunk& chunk : selected) {
        const ChunkKey& key = chunk.bounds.key;
        while (old != before.end() && *old < key) ++old;
        if (old == before.end() || *old != key) added.emplace_back(chunk.distance, key);
    }
    std::sort(added.begin(), added.end());
    changes.added.reserve(added.size());
    for (const auto& [distance, key] : added) changes.added.push_back(key);
    return changes;
}

}  // namespace

Cone cone_of(const SphericalQuad& quad) {
    const Vec3 axis = quad.middle();
    double angle = 0.0;
    for (const Vec3& v : quad.at) angle = std::max(angle, angle_between(axis, v));
    return {axis, angle};
}

Patch chunk_patch(const ChunkBounds& b) {
    const Cone cone = cone_of(b.quad);
    return cone_patch(cone.axis, cone.angle, b.r_inner, b.r_outer);
}

double chunk_distance(const Vec3& eye, const ChunkBounds& b) { return distance_to(eye, b, cone_of(b.quad)); }

double coarser_at(const LodSettings& settings, double distance) noexcept {
    if (distance <= settings.full_m) return 1.0;
    return std::min(settings.far_coarser, distance / std::max(settings.full_m, 1e-9));
}

ChunkSelection::ChunkSelection(DeepBall ball, ChunkClassifier classify)
    : ball_(std::move(ball)), classify_(std::move(classify)) {}

ChunkChanges ChunkSelection::update(const Vec3& eye, const LodSettings& settings, const View* view) {
    if (!(settings.pixels_per_radian > 0.0) || !(settings.pixels > 0.0) || !(settings.hysteresis >= 0.0)) {
        throw std::invalid_argument(
            "ChunkSelection::update: pixels_per_radian and pixels must be positive, hysteresis not negative");
    }
    if (!(settings.far_coarser >= 1.0) || !(settings.full_m >= 0.0)) {
        throw std::invalid_argument("ChunkSelection::update: far_coarser must be at least 1, full_m not negative");
    }
    visited_ = 0;
    std::vector<Node> stack = roots(ball_);
    std::vector<SelectedChunk> selected;
    std::unordered_set<ChunkKey> split;
    while (!stack.empty()) {
        const Node node = std::move(stack.back());
        stack.pop_back();
        ++visited_;
        const ChunkKey& key = node.key;
        const ChunkBounds b = ball_.bounds(key, node.quad);
        const Cone cone = cone_of(b.quad);
        // Of what goes out of the view, what was split is kept so while it is
        // near enough: else it would come back coarser than it went.
        const bool hidden =
            node.hidden || (view != nullptr && !view->sees(cone_patch(cone.axis, cone.angle, b.r_inner, b.r_outer)));
        if (hidden && !split_.contains(key)) continue;
        if (classify_ && classify_(b) == ChunkFill::Uniform) continue;

        // How large its cells may look from there.
        const double distance = distance_to(eye, b, cone);
        double allowed = settings.pixels * coarser_at(settings, distance) * distance / settings.pixels_per_radian;
        if (split_.contains(key)) allowed /= 1.0 + settings.hysteresis;
        if (key.level == 0 || cell_size(ball_, b) <= allowed) {
            if (!hidden) selected.push_back({b, cone, distance});
            continue;
        }
        split.insert(key);
        const std::vector<ChunkKey> children = ball_.child_chunks(key);
        const bool quartered = children.front().quad_depth() > key.quad_depth();
        const std::array<SphericalQuad, 4> quarters = node.quad.quarters();
        for (const ChunkKey& child : children) {
            stack.push_back({child, quartered ? quarters[child.path & 3u] : node.quad, hidden});
        }
    }

    std::sort(selected.begin(), selected.end(),
              [](const SelectedChunk& x, const SelectedChunk& y) { return x.bounds.key < y.bounds.key; });
    std::vector<ChunkKey> now;
    now.reserve(selected.size());
    for (const SelectedChunk& chunk : selected) now.push_back(chunk.bounds.key);
    ChunkChanges changes = changes_from(chunks_, now, selected);
    chunks_ = std::move(now);
    selected_ = std::move(selected);
    split_ = std::move(split);
    return changes;
}

}  // namespace sphorex
