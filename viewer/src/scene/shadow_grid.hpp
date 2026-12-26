// Sphorex Viewer — the grid of the texels of a map of shadows, across the
// sun's rays: which way it lies and where, so that the shadows stay still as
// the eye moves and the map is drawn again around it. Free of any GPU or
// windowing dependency.
#pragma once

#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

class ShadowGrid {
public:
    /// Lies across a sun's rays, seen by an eye (from the planet's centre,
    /// m), unless it already does to within `tolerance` (rad): the sun turns
    /// between one map and the next, and texels laid each time from the
    /// planet's centre, thousands of kilometres away, would fall anywhere.
    /// As it turns it does so about its last centre, near the eye, where the
    /// texels stay.
    void turn_to(const Vec3& sun, const Vec3& eye, double tolerance) {
        if (set_ && angle_to(sun) < tolerance) return;
        if (!set_ || (centre_ - eye).length() > kFarM) centre_ = eye;
        anchor_ = centre_;
        sun_ = sun;
        const Vec3 any = std::abs(sun.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
        u_ = cross(any, sun).normalized();
        v_ = cross(sun, u_);
        set_ = true;
    }
    /// Its corner nearest to the eye across the rays, with texels this large
    /// (m): the centre of the map drawn next.
    Vec3 centre_near(const Vec3& eye, double texel) {
        const Vec3 way = eye - anchor_;
        const auto snap = [&](double x) { return texel * std::floor(x / texel) - x; };
        return centre_ = eye + u_ * snap(dot(way, u_)) + v_ * snap(dot(way, v_));
    }
    [[nodiscard]] double angle_to(const Vec3& sun) const {
        // By the chord: an arc cosine loses angles this small.
        return 2.0 * std::asin(std::min(1.0, 0.5 * (sun_ - sun).length()));
    }
    [[nodiscard]] const Vec3& sun() const noexcept { return sun_; }
    [[nodiscard]] const Vec3& u() const noexcept { return u_; }
    [[nodiscard]] const Vec3& v() const noexcept { return v_; }

private:
    /// The eye went elsewhere: nothing seen from there is seen from here (m).
    static constexpr double kFarM = 50'000.0;
    bool set_ = false;
    Vec3 sun_, u_, v_;
    Vec3 anchor_;  ///< a corner of its texels
    Vec3 centre_;
};

}  // namespace sphorex::viewer
