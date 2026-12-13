// Sphorex Viewer — command line options (see main.cpp for the usage).
#pragma once

#include "camera.hpp"
#include "clock.hpp"
#include "display_options.hpp"
#include "gpu_choice.hpp"
#include "view_settings.hpp"

#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

struct Options {
    ViewSettings settings;
    std::string screenshot;
    std::optional<OrbitCamera> camera;
    DisplayOptions display;
    int benchmark_frames = 0;  ///< times this many frames and exits (0: no)
    bool ui = true;
    bool print_params = false;
    bool surface = false;  ///< start on the surface camera, on land, without the flight down
    double surface_zoom = 1.0;  ///< magnification of the surface camera at the start (--zoom)
    bool follow_moon = false;  ///< the camera starts following the moon (M)
    double time_days = 0.0;
    double time_speed = TimeSpeed::kDefaultPosition;
    /// The GPUs to choose from in the panel (Linux; fewer than two: no choice)
    /// and the one in use (-1: not known). Not from the command line.
    std::vector<GpuDevice> gpus;
    int gpu = -1;
};

/// Parses the command line; throws std::invalid_argument on a bad file.
/// --restore reads the state the viewer left to start again (restart_state.hpp)
/// and removes its file.
Options parse_args(int argc, char** argv);

}  // namespace sphorex::viewer
