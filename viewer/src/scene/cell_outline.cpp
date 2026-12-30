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
/// Corners of cells nearer than this are the same one, in cells.
constexpr double kSameCorner = 1e-3;

/// A cell with a shape: its corners, a, b, c of the bottom and then of the
/// top, and its faces by them; one that the shape collapses is the other on
/// its upright edge.
struct Solid {
    std::array<Vec3, 6> corners;
    std::vector<std::vector<std::size_t>> faces;
    Vec3 middle;

    [[nodiscard]] Vec3 centre(const std::vector<std::size_t>& face) const {
        Vec3 sum;
        for (const std::size_t corner : face) sum = sum + corners[corner] / static_cast<double>(face.size());
        return sum;
    }
    /// The way out of a face (a unit vector).
    [[nodiscard]] Vec3 out(const std::vector<std::size_t>& face) const {
        const Vec3& first = corners[face[0]];
        const Vec3 normal = (corners[face[1]] - first).cross(corners[face[2]] - first).normalized();
        return normal.dot(centre(face) - middle) < 0.0 ? normal * -1.0 : normal;
    }
    [[nodiscard]] bool turned_to(const Vec3& eye, const std::vector<std::size_t>& face) const {
        return out(face).dot(eye - centre(face)) > 0.0;
    }
};

Solid solid_of(const DeepBall& ball, const DeepCellId& id, CellShape shape) {
    const SphericalTri t = ball.triangle(id);
    const double inner = ball.boundary(id.shell), outer = ball.boundary(id.shell + 1);
    Solid solid{.corners = {t.a * inner, t.b * inner, t.c * inner, t.a * outer, t.b * outer, t.c * outer},
                .faces = {},
                .middle = {}};
    const CellHeights heights = cell_heights(shape);
    const auto low = [&](std::size_t k) { return k + 3u * heights.bottom[k]; };
    const auto high = [&](std::size_t k) { return k + 3u * heights.top[k]; };
    solid.faces = {{low(0), low(1), low(2)}, {high(0), high(1), high(2)}};
    for (std::size_t k = 0; k < 3; ++k) {
        const std::size_t next = (k + 1) % 3;
        std::vector<std::size_t> side;
        for (const std::size_t corner : {low(k), low(next), high(next), high(k)}) {
            if (std::ranges::find(side, corner) == side.end()) side.push_back(corner);
        }
        if (side.size() >= 3) solid.faces.push_back(std::move(side));
        solid.middle = solid.middle + (solid.corners[low(k)] + solid.corners[high(k)]) / 6.0;
    }
    return solid;
}

}  // namespace

std::vector<Segment> cell_outline(const DeepBall& ball, const DeepCellId& id, CellShape shape, const Vec3& eye,
                                  const std::function<bool(const Vec3&)>& open) {
    const Solid solid = solid_of(ball, id, shape);
    std::vector<Segment> lines;
    std::array<std::array<bool, 6>, 6> drawn{};
    for (const std::vector<std::size_t>& face : solid.faces) {
        if (open && (!solid.turned_to(eye, face) ||
                     !open(solid.centre(face) + solid.out(face) * (kJustOut * ball.shell_thickness())))) {
            continue;
        }
        for (std::size_t k = 0; k < face.size(); ++k) {
            const auto [from, to] = std::minmax(face[k], face[(k + 1) % face.size()]);
            if (std::exchange(drawn[from][to], true)) continue;
            lines.push_back({solid.corners[from], solid.corners[to]});
        }
    }
    return lines;
}

std::vector<std::vector<Vec3>> faces_seen(const DeepBall& ball, const DeepCellId& id, CellShape shape,
                                          const Vec3& eye) {
    const Solid solid = solid_of(ball, id, shape);
    std::vector<std::vector<Vec3>> seen;
    for (const std::vector<std::size_t>& face : solid.faces) {
        if (!solid.turned_to(eye, face)) continue;
        std::vector<Vec3>& corners = seen.emplace_back();
        for (const std::size_t corner : face) corners.push_back(solid.corners[corner]);
    }
    return seen;
}

std::vector<Segment> grid_around(const DeepBall& ball, const DeepCellId& id) {
    const double near = kSameCorner * ball.shell_thickness();
    const auto same = [&](const Vec3& a, const Vec3& b) { return (a - b).length() < near; };
    const double radius = ball.boundary(id.shell);
    const auto corners = [&](const DeepCellId& cell) {
        const SphericalTri t = ball.triangle(cell);
        return std::array{t.a * radius, t.b * radius, t.c * radius};
    };
    std::vector<DeepCellId> cells{id};
    for (int ring = 0; ring < kGridRings; ++ring) {
        std::vector<Vec3> own;
        for (const DeepCellId& cell : cells) {
            for (const Vec3& corner : corners(cell)) {
                if (std::ranges::none_of(own, [&](const Vec3& of) { return same(corner, of); })) own.push_back(corner);
            }
        }
        const auto touches = [&](const DeepCellId& cell) {
            return std::ranges::any_of(corners(cell), [&](const Vec3& corner) {
                return std::ranges::any_of(own, [&](const Vec3& of) { return same(corner, of); });
            });
        };
        // From each to those across its sides, while they touch those there
        // were: so all those around their corners are come to.
        std::vector<DeepCellId> beyond;
        for (std::size_t k = 0; k < cells.size(); ++k) {
            const std::vector<ChunkCell> next = neighbour_cells(ball, ball.cell_of(cells[k]));
            for (std::size_t e = 0; e < 3; ++e) {  // the first three are across the sides
                const DeepCellId cell = ball.first_cell(next[e]);
                if (std::ranges::find(cells, cell) != cells.end()) continue;
                (touches(cell) ? cells : beyond).push_back(cell);
            }
        }
        // Beside two of them: in a notch.
        for (std::size_t k = 0; k < beyond.size(); ++k) {
            const auto after = beyond.begin() + static_cast<std::ptrdiff_t>(k) + 1;
            if (std::find(after, beyond.end(), beyond[k]) != beyond.end() &&
                std::ranges::find(cells, beyond[k]) == cells.end()) {
                cells.push_back(beyond[k]);
            }
        }
    }
    std::vector<Segment> lines;
    for (const DeepCellId& cell : cells) {
        const std::array<Vec3, 3> at = corners(cell);
        for (std::size_t k = 0; k < 3; ++k) {
            const Segment line{at[k], at[(k + 1) % 3]};
            const bool drawn = std::ranges::any_of(lines, [&](const Segment& other) {
                return (same(line[0], other[0]) && same(line[1], other[1])) ||
                       (same(line[0], other[1]) && same(line[1], other[0]));
            });
            if (!drawn) lines.push_back(line);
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

std::vector<Segment> dashed(std::span<const Segment> lines) {
    std::vector<Segment> dashes;
    for (const Segment& line : lines) {
        const Vec3 along = line[1] - line[0];
        // As many gaps as dashes but one.
        const int count = std::max(2, static_cast<int>(std::lround(0.5 * (along.length() / kDashM + 1.0))));
        const double parts = 2.0 * count - 1.0;
        for (int k = 0; k < count; ++k) {
            dashes.push_back({line[0] + along * (2.0 * k / parts), line[0] + along * ((2.0 * k + 1.0) / parts)});
        }
    }
    return dashes;
}

std::vector<FadedSegment> faded_by_depth(std::span<const Segment> lines, const Vec3& eye, double far,
                                        double power) {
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
        piece.strength = far + (1.0 - far) * std::pow(1.0 - share, power);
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

std::vector<std::array<double, 2>> in_window(const DeepCamera& camera, std::span<const Vec3> face, double width,
                                             double height) {
    const DeepCamera::Frame frame = camera.frame();
    const double pixels = 0.5 * height / std::tan(0.5 * camera.fovy);  // of 1 m, 1 m ahead
    std::vector<std::array<double, 2>> seen;
    const auto add = [&](const Vec3& p) {
        const double scale = pixels / p.dot(frame.ahead);
        seen.push_back({0.5 * width + p.dot(frame.right) * scale, 0.5 * height - p.dot(frame.up) * scale});
    };
    for (std::size_t k = 0; k < face.size(); ++k) {
        const Vec3 a = face[k] - camera.eye, b = face[(k + 1) % face.size()] - camera.eye;
        const double deep_a = a.dot(frame.ahead), deep_b = b.dot(frame.ahead);
        if (deep_a >= kNearestM) add(a);
        if ((deep_a >= kNearestM) != (deep_b >= kNearestM)) add(a + (b - a) * ((kNearestM - deep_a) / (deep_b - deep_a)));
    }
    // Twice its area, the window's y going down: under 0, anticlockwise.
    double area = 0.0;
    for (std::size_t k = 0; k < seen.size(); ++k) {
        const auto& p = seen[k];
        const auto& q = seen[(k + 1) % seen.size()];
        area += p[0] * q[1] - q[0] * p[1];
    }
    if (area > 0.0) std::ranges::reverse(seen);
    return seen;
}

}  // namespace sphorex::viewer
