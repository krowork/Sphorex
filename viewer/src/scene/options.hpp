// Sphorex Viewer — command line options (see main.cpp for the usage).
#pragma once

#include "scene/deep_maps.hpp"
#include "scene/deep_params.hpp"

#include <sphorex/procgen.hpp>

#include <array>
#include <optional>
#include <string>

namespace sphorex::viewer {

struct Options {
    /// The planet a deep planet is made on (sphorex/procgen/parameters.hpp).
    procgen::PlanetConfig planet;
    /// The deep planet's own parameters (the --deep-* options, `deep.*` in
    /// --params and --set).
    DeepParams deep_params;
    bool clouds = true;  ///< clouds over it (--no-clouds)
    bool rain = true;    ///< rain and snow under them (--no-rain)
    std::string screenshot;
    int benchmark_frames = 0;  ///< times this many frames and exits (0: no)
    int deep_turns = 0;        ///< turns this many times a quarter, timed, and exits
    double fly_speed = 0.0;    ///< --deep-fly: flies at this many m/s, timed, and exits (0: no)
    int fly_fps = 0;           ///< frames a second at most while it flies (0: all it can)
    bool ui = true;            ///< the controls, the palette and the text (--no-ui)
    bool hud = false;          ///< the lines of numbers at the bottom left (--hud)
    bool print_params = false;
    bool help = false;  ///< write the help and exit (--help)
    double surface_zoom = 1.0;  ///< magnification of the binoculars at the start (--zoom)
    /// Where the eye starts (--stand): over the land nearest to this latitude
    /// and longitude, in degrees (east and north positive).
    std::optional<std::array<double, 2>> stand_deg;
    /// Which way the eye looks at the start (--look): heading from the north
    /// towards the east and pitch over the horizontal, in degrees.
    std::optional<std::array<double, 2>> look_deg;
    /// The pieces of a biome set on the ground ahead of the eye (--samples):
    /// its name (deep_samples.hpp), "here" for the ground's, empty for none.
    std::string samples;
    bool deep_orbit = false;  ///< start in orbit (--deep-orbit; O in the window)
    /// Start in the isometric view, this far (m) from the ground (--deep-iso;
    /// I in the window); 0: not in it.
    double deep_iso_m = 0.0;
    double time_days = 0.0;
    bool time_set = false;  ///< --time was given
    /// The map of the climate shown from orbit at the start (--map; M in
    /// the window).
    ClimateLayer map = ClimateLayer::None;

    /// --record n dir: saves n frames to dir/frame_0000.png and on, each once
    /// all in view is in, and exits. Between two, the time goes on by
    /// record_hours, the eye digs record_digs times where it looks (a
    /// ball 3 m wide each), what comes loose falls for record_fall_s (0: until
    /// it stops; else it digs only after the first), it walks record_walk_m ahead on the ground and
    /// turns record_turn_deg to the right (in the isometric view, round the
    /// place it looks at), and in orbit the planet turns
    /// record_spin_deg to the west under it (the eye goes east), or with
    /// record_land_s > 0 the eye flies down from it to stand where --stand
    /// put it, record_land_s seconds of the flight a frame.
    int record_frames = 0;
    std::string record_dir;
    double record_hours = 0.0;
    double record_walk_m = 0.0;
    double record_turn_deg = 0.0;
    double record_spin_deg = 0.0;
    double record_land_s = 0.0;
    int record_digs = 0;
    double record_fall_s = 0.0;
    double record_blast_kg = 0.0;  ///< of TNT that go off after the first frame, where it looks
};

/// Parses the command line. Throws std::invalid_argument, naming the option,
/// on a bad number or file, or an option without its values; unknown
/// arguments are only reported. What follows --help is not read.
Options parse_args(int argc, char** argv);

/// What --help writes: every option, by sections, with its values and what it does.
std::string help_text();

}  // namespace sphorex::viewer
