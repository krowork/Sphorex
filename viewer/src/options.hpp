// Sphorex Viewer — command line options (see main.cpp for the usage).
#pragma once

#include "camera.hpp"
#include "clock.hpp"
#include "scene.hpp"

#include <optional>
#include <string>

namespace sphorex::viewer {

struct Options {
    ViewSettings settings;
    std::string screenshot;
    std::optional<OrbitCamera> camera;
    bool edges = true;
    bool axes = true;
    bool ui = true;
    bool print_params = false;
    double time_days = 0.0;
    double time_speed = TimeSpeed::kDefaultPosition;
    bool daily_mean = false;
    bool camera_light = false;
    bool clouds = true;
    bool rain = true;
};

/// Parses the command line; throws std::invalid_argument on a bad file.
Options parse_args(int argc, char** argv);

}  // namespace sphorex::viewer
