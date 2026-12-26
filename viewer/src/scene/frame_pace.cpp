// The frames kept in step with the screen: see frame_pace.hpp.
#include "scene/frame_pace.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::viewer {

FramePace frame_pace(double max_fps, int screen_hz) {
    if (screen_hz <= 0) return {1, std::max(0.0, max_fps)};
    const double hz = screen_hz;
    if (max_fps <= 0.0 || max_fps >= hz) return {1, hz};
    // The two whole intervals around the one asked for, the nearer kept.
    const double asked = hz / max_fps;
    const int below = std::max(1, static_cast<int>(std::floor(asked)));
    const int above = below + 1;
    const auto off = [&](int n) { return std::abs(std::log(hz / n / max_fps)); };
    const int interval = off(above) < off(below) ? above : below;
    return {interval, hz / interval};
}

}  // namespace sphorex::viewer
