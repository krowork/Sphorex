// Sphorex Viewer — how many frames a second are drawn, kept in step with the
// screen: each shown for a whole number of its refreshes (on average), so
// that they are about as long and the view moves evenly. Free of any
// windowing dependency.
#pragma once

namespace sphorex::viewer {

/// Each frame is shown for `interval` refreshes of the screen, which makes
/// `fps` frames a second.
struct FramePace {
    int interval = 1;
    double fps = 0.0;
};

/// For DeepParams::max_fps on a screen refreshed `screen_hz` times a second:
/// the whole number of refreshes a frame stays whose frames a second are
/// nearest to it (by their ratio, as near above as below), so on 144 Hz 60
/// gives 72, 1 in 2; every refresh for 0, or for as many as the screen
/// shows or more. A screen of unknown refresh (0) shows every one, max_fps
/// a second (as many as it shows for 0).
[[nodiscard]] FramePace frame_pace(double max_fps, int screen_hz);

}  // namespace sphorex::viewer
