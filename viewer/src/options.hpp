// Sphorex Viewer — command line options (see main.cpp for the usage).
#pragma once

#include "camera.hpp"
#include "clock.hpp"
#include "display_options.hpp"
#include "view_settings.hpp"

#include <optional>
#include <string>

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
    double time_days = 0.0;
    double time_speed = TimeSpeed::kDefaultPosition;
};

/// Parses the command line; throws std::invalid_argument on a bad file.
Options parse_args(int argc, char** argv);

}  // namespace sphorex::viewer
