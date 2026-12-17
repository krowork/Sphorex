// Sphorex Viewer — command line options (see main.cpp for the usage).
#pragma once

#include "camera.hpp"
#include "clock.hpp"
#include "display_options.hpp"
#include "gpu_choice.hpp"
#include "restart_state.hpp"
#include "view_settings.hpp"

#include <array>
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
    int deep_turns = 0;        ///< on a deep planet, turns this many times a quarter, timed, and exits
    bool ui = true;
    bool print_params = false;
    bool surface = false;  ///< start on the surface camera, on land, without the flight down
    double surface_zoom = 1.0;  ///< magnification of the surface camera at the start (--zoom)
    /// Where the surface camera starts (--stand): the land column nearest to
    /// this latitude and longitude, in degrees (east and north positive).
    std::optional<std::array<double, 2>> stand_deg;
    /// Which way the surface camera looks at the start (--look): heading from
    /// the north towards the east and pitch over the horizontal, in degrees.
    std::optional<std::array<double, 2>> look_deg;
    bool follow_moon = false;  ///< the camera starts following the moon (M)
    /// A planet of cells of a metre instead (--deep, deep_app.hpp): where its
    /// edits are kept (--deep-edits; empty: not kept) and how large its cells
    /// look at most (--deep-pixels).
    bool deep = false;
    std::string deep_edits;
    double deep_pixels = 6.0;
    double deep_height = 1.7;  ///< of the eye over the ground at the start (--deep-height, m)
    /// The least discharge of its rivers (--deep-rivers, m³/s); none if < 0
    /// (--deep-rivers off).
    double deep_rivers = 100.0;
    /// Where the rivers, once laid out, are kept for the next time
    /// (--deep-cache): empty for the user's cache folder
    /// ($XDG_CACHE_HOME/sphorex or ~/.cache/sphorex), "off" for nowhere.
    std::string deep_cache;
    double time_days = 0.0;
    bool time_set = false;  ///< --time was given
    double time_speed = TimeSpeed::kDefaultPosition;
    /// The GPUs to choose from in the panel (Linux; fewer than two: no choice)
    /// and the one in use (-1: not known). Not from the command line.
    std::vector<GpuDevice> gpus;
    int gpu = -1;
};

/// Parses the command line. Throws std::invalid_argument, naming the option,
/// on a bad number or file, or an option without its values; unknown
/// arguments are only reported. --restore reads the state the viewer left to
/// start again (restart_state.hpp) and removes its file.
Options parse_args(int argc, char** argv);

/// Starts where the viewer was when it left this state to start again.
void restore(Options& options, const RestartState& state);

}  // namespace sphorex::viewer
