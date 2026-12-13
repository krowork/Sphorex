#include "shadows.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

bool ShadowBox::casts(const Patch& patch) const {
    const Vec3 from = patch.center - center;
    const double reached = reach + patch.radius;
    return std::abs(dot(from, east)) <= reached && std::abs(dot(from, north)) <= reached &&
           dot(from, star) >= -reached;  // else, behind all that gets its shadows
}

std::array<ShadowBox, kShadowBoxes> shadow_boxes(const Vec3& eye, double eye_height, const Vec3& star, double lowest,
                                                 double highest, int texels) {
    // To the horizon and, past it, to the highest mountain that rises over it.
    auto horizon = [&](double radius) { return std::sqrt(std::max(0.0, radius * radius - lowest * lowest)); };
    const double farthest = horizon(eye.length()) + horizon(highest);
    const double nearest = std::min(6.0 * eye_height, farthest);

    const Vec3 to_star = star.normalized();
    const TangentFrame frame = tangent_frame(to_star);
    std::array<ShadowBox, kShadowBoxes> boxes;
    for (int i = 0; i < kShadowBoxes; ++i) {
        ShadowBox& box = boxes[static_cast<std::size_t>(i)];
        box.east = frame.east;
        box.north = frame.north;
        box.star = to_star;
        // A little over, for the texels around each point.
        box.reach = 1.02 * nearest * std::pow(farthest / nearest, static_cast<double>(i) / (kShadowBoxes - 1));
        box.texel = 2.0 * box.reach / texels;
        // Moved by whole texels: else the edges of the shadows would flicker
        // as the camera walks.
        auto snap = [&](double x) { return std::round(x / box.texel) * box.texel; };
        const double x = snap(dot(eye, box.east)), y = snap(dot(eye, box.north)), z = dot(eye, to_star);
        box.center = box.east * x + box.north * y + to_star * z;

        const double deepest = z - box.reach;
        const double depth = 2.0 / (highest - deepest);
        const Vec3 rows[3] = {box.east * (1.0 / box.reach), box.north * (1.0 / box.reach), to_star * -depth};
        const double moved[3] = {-x / box.reach, -y / box.reach, 1.0 + depth * deepest};
        for (std::size_t r = 0; r < 3; ++r) {
            box.clip[r] = static_cast<float>(rows[r].x);
            box.clip[4 + r] = static_cast<float>(rows[r].y);
            box.clip[8 + r] = static_cast<float>(rows[r].z);
            box.clip[12 + r] = static_cast<float>(moved[r]);
        }
        box.clip[15] = 1.0f;
    }
    return boxes;
}

std::array<bool, kShadowBoxes> ShadowRefresh::due(const std::array<ShadowBox, kShadowBoxes>& wanted,
                                                  const Sources& sources) {
    ++frame_;
    std::array<bool, kShadowBoxes> due{};
    // The shadows of other faces would be wrong where they are: all at once.
    const bool all = std::any_of(drawn_.begin(), drawn_.end(), [&](const Drawn& d) {
        return d.frame == 0 || d.sources.faces != sources.faces;
    });
    std::size_t oldest = due.size();
    for (std::size_t i = 0; i < due.size(); ++i) {
        const bool changed = drawn_[i].clip != wanted[i].clip || drawn_[i].sources != sources;
        if (all) due[i] = true;
        else if (changed && (oldest == due.size() || drawn_[i].frame < drawn_[oldest].frame)) oldest = i;
    }
    if (oldest < due.size()) due[oldest] = true;
    for (std::size_t i = 0; i < due.size(); ++i) {
        if (due[i]) drawn_[i] = {wanted[i].clip, sources, frame_};
    }
    return due;
}

}  // namespace sphorex::viewer
