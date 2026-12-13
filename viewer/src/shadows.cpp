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

bool ShadowBox::stands_for(const ShadowBox& wanted) const {
    if (std::abs(reach - wanted.reach) > 1e-9 * wanted.reach) return false;
    // Turned by this angle, what is within its reach moves by less than half a texel.
    if (std::atan2(cross(star, wanted.star).length(), dot(star, wanted.star)) > 0.5 * texel / reach) return false;
    const Vec3 moved = wanted.center - center;
    const double slack = kShadowBoxSlack * reach;
    return std::abs(dot(moved, east)) <= slack && std::abs(dot(moved, north)) <= slack &&
           std::abs(dot(moved, star)) <= slack;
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
        // A little over, for the texels around each point; and up to the next step.
        const double reach = 1.02 * nearest * std::pow(farthest / nearest, static_cast<double>(i) / (kShadowBoxes - 1));
        box.reach = std::exp2(std::ceil(kShadowReachSteps * std::log2(reach)) / kShadowReachSteps);
        box.texel = 2.0 * box.reach / texels;
        // Moved by whole texels: else the edges of the shadows would flicker
        // as the camera walks.
        auto snap = [&](double x) { return std::round(x / box.texel) * box.texel; };
        const double x = snap(dot(eye, box.east)), y = snap(dot(eye, box.north)), z = dot(eye, to_star);
        box.center = box.east * x + box.north * y + to_star * z;

        // Also for an eye a little away from it (stands_for()).
        const double deepest = z - (1.0 + kShadowBoxSlack) * box.reach;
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

ShadowRefresh::Due ShadowRefresh::due(const std::array<ShadowBox, kShadowBoxes>& wanted, const Sources& sources) {
    ++frame_;
    Due due;
    // The shadows of other faces would be wrong where they are: all at once.
    const bool all = std::any_of(drawn_.begin(), drawn_.end(), [&](const Drawn& d) {
        return d.frame == 0 || d.sources.faces != sources.faces;
    });
    if (all) {
        due.depths.fill(true);
        due.clouds.fill(true);
        for (std::size_t i = 0; i < drawn_.size(); ++i) drawn_[i] = {wanted[i], sources, frame_};
        return due;
    }
    std::size_t oldest = drawn_.size();
    for (std::size_t i = 0; i < drawn_.size(); ++i) {
        const bool changed = !drawn_[i].box.stands_for(wanted[i]) || drawn_[i].sources != sources;
        if (changed && (oldest == drawn_.size() || drawn_[i].frame < drawn_[oldest].frame)) oldest = i;
    }
    if (oldest == drawn_.size()) return due;
    Drawn& drawn = drawn_[oldest];
    if (!drawn.box.stands_for(wanted[oldest])) {
        due.depths[oldest] = true;
        drawn.box = wanted[oldest];
    }
    due.clouds[oldest] = true;
    drawn.sources = sources;
    drawn.frame = frame_;
    return due;
}

}  // namespace sphorex::viewer
