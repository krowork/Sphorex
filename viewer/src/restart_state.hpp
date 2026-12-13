// Sphorex Viewer — what the viewer is showing, written to a file for the
// viewer to start again where it was (as on another GPU, see gpu_choice.hpp).
// The file is the parameter file (parameter_file.hpp) followed by
// `restart.* = value` lines with the rest of the view. Free of any windowing
// dependency, like scene.hpp.
#pragma once

#include "display_options.hpp"
#include "view_settings.hpp"

#include <iosfwd>

namespace sphorex::viewer {

struct RestartState {
    ViewSettings settings;
    DisplayOptions display;
    struct Camera {  ///< the orbit camera's (camera.hpp)
        float yaw = 0.0f;
        float pitch = 0.0f;
        float distance = 1.0f;
    } camera;
    double time_days = 0.0;
    double time_speed = 0.0;  ///< TimeSpeed position
    bool follow_moon = false;
};

void save_restart_state(const RestartState& state, std::ostream& out);

/// Reads what save_restart_state() wrote. Throws std::invalid_argument on a
/// bad line.
[[nodiscard]] RestartState load_restart_state(std::istream& in);

}  // namespace sphorex::viewer
