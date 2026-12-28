// The outline of a cell: see cell_outline.hpp.
#include "scene/cell_outline.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace sphorex::viewer {

namespace {

/// A face is open if what is this far out of its middle is, in cells.
constexpr double kJustOut = 0.05;
/// The lines a ball's circle is drawn with.
constexpr int kCircleLines = 64;
/// The pieces each line that fades is drawn in.
constexpr int kFadePieces = 16;
/// Lines whose distances differ by less than this (m) do not fade.
constexpr double kLeastDepthM = 1e-3;
/// Lines are cut this near the eye (m).
constexpr double kNearestM = 0.02;

}  // namespace

std::vector<Segment> cell_outline(const DeepBall& ball, const DeepCellId& id, CellShape shape, const Vec3& eye,
                                  const std::function<bool(const Vec3&)>& open) {
    const SphericalTri t = ball.triangle(id);
    const double inner = ball.boundary(id.shell), outer = ball.boundary(id.shell + 1);
    // The prism's corners, a, b, c of the bottom and then of the top; a
    // collapsed one of the shape is the other on its upright edge.
    const std::array<Vec3, 6> corners{t.a * inner, t.b * inner, t.c * inner, t.a * outer, t.b * outer, t.c * outer};
    const CellHeights heights = cell_heights(shape);
    const auto low = [&](std::size_t k) { return k + 3u * heights.bottom[k]; };
    const auto high = [&](std::size_t k) { return k + 3u * heights.top[k]; };
    std::vector<std::vector<std::size_t>> faces{{low(0), low(1), low(2)}, {high(0), high(1), high(2)}};
    for (std::size_t k = 0; k < 3; ++k) {
        const std::size_t next = (k + 1) % 3;
        std::vector<std::size_t> side;
        for (const std::size_t corner : {low(k), low(next), high(next), high(k)}) {
            if (std::ranges::find(side, corner) == side.end()) side.push_back(corner);
        }
        if (side.size() >= 3) faces.push_back(std::move(side));
    }

    Vec3 middle;
    for (std::size_t k = 0; k < 3; ++k) middle = middle + (corners[low(k)] + corners[high(k)]) / 6.0;
    std::vector<Segment> lines;
    std::array<std::array<bool, 6>, 6> drawn{};
    for (const std::vector<std::size_t>& face : faces) {
        if (open) {
            Vec3 centre;
            for (const std::size_t corner : face) centre = centre + corners[corner] / static_cast<double>(face.size());
            const Vec3& first = corners[face[0]];
            Vec3 out = (corners[face[1]] - first).cross(corners[face[2]] - first).normalized();
            if (out.dot(centre - middle) < 0.0) out = out * -1.0;
            if (out.dot(eye - centre) <= 0.0 || !open(centre + out * (kJustOut * ball.shell_thickness()))) continue;
        }
        for (std::size_t k = 0; k < face.size(); ++k) {
            const auto [from, to] = std::minmax(face[k], face[(k + 1) % face.size()]);
            if (std::exchange(drawn[from][to], true)) continue;
            lines.push_back({corners[from], corners[to]});
        }
    }
    return lines;
}

std::vector<Segment> ball_outline(const Vec3& centre, double radius, const Vec3& eye) {
    const Vec3 to = centre - eye;
    const double distance = to.length();
    if (distance <= radius) return {};
    // Where the lines of sight graze it.
    const Vec3 ahead = to / distance;
    const double sine = radius / distance;
    const Vec3 middle = centre - ahead * (radius * sine);
    const double wide = radius * std::sqrt(1.0 - sine * sine);
    const Vec3 any = std::abs(ahead.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 right = ahead.cross(any).normalized(), up = right.cross(ahead);
    const auto at = [&](int k) {
        const double angle = 2.0 * std::numbers::pi * k / kCircleLines;
        return middle + (right * std::cos(angle) + up * std::sin(angle)) * wide;
    };
    std::vector<Segment> lines;
    for (int k = 0; k < kCircleLines; ++k) lines.push_back({at(k), at(k + 1)});
    return lines;
}

std::vector<FadedSegment> faded_by_depth(std::span<const Segment> lines, const Vec3& eye) {
    std::vector<FadedSegment> pieces;
    if (lines.empty()) return pieces;
    pieces.reserve(lines.size() * kFadePieces);
    double nearest = (lines[0][0] - eye).length(), farthest = nearest;
    for (const Segment& line : lines) {
        for (int k = 0; k < kFadePieces; ++k) {
            const Vec3 along = line[1] - line[0];
            const Segment piece{line[0] + along * (static_cast<double>(k) / kFadePieces),
                                line[0] + along * (static_cast<double>(k + 1) / kFadePieces)};
            // Its distance for now, and its strength once all are known.
            const double distance = ((piece[0] + piece[1]) * 0.5 - eye).length();
            pieces.push_back({piece, distance});
        }
        for (const Vec3& end : line) {
            nearest = std::min(nearest, (end - eye).length());
            farthest = std::max(farthest, (end - eye).length());
        }
    }
    for (const FadedSegment& piece : pieces) nearest = std::min(nearest, piece.strength);
    const double deep = farthest - nearest;
    for (FadedSegment& piece : pieces) {
        const double share = deep < kLeastDepthM ? 0.0 : (piece.strength - nearest) / deep;
        piece.strength = 1.0 - (1.0 - kFarStrength) * share;
    }
    return pieces;
}

std::optional<WindowSegment> in_window(const DeepCamera& camera, const Segment& line, double width, double height) {
    const DeepCamera::Frame frame = camera.frame();
    Vec3 a = line[0] - camera.eye, b = line[1] - camera.eye;
    const double deep_a = a.dot(frame.ahead), deep_b = b.dot(frame.ahead);
    if (deep_a < kNearestM && deep_b < kNearestM) return std::nullopt;
    if (deep_a < kNearestM || deep_b < kNearestM) {
        const Vec3 cut = a + (b - a) * ((kNearestM - deep_a) / (deep_b - deep_a));
        (deep_a < kNearestM ? a : b) = cut;
    }
    const double pixels = 0.5 * height / std::tan(0.5 * camera.fovy);  // of 1 m, 1 m ahead
    const auto seen = [&](const Vec3& p) {
        const double scale = pixels / p.dot(frame.ahead);
        return std::array{0.5 * width + p.dot(frame.right) * scale, 0.5 * height - p.dot(frame.up) * scale};
    };
    return WindowSegment{seen(a), seen(b)};
}

}  // namespace sphorex::viewer
