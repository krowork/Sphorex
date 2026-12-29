// Sphorex Viewer — a planet of cells of a metre, generated as the eye needs
// it, to fly over, walk on and dig (deep_app.cpp has the keys).
//
// Usage: sphorex_viewer [--seed n] [--plates n] [--continental f]
//                       [--ocean f | --sea-level km] [--elev-min km] [--elev-max km]
//                       [--set name=value]... [--params file]
//                       [--print-params] [--no-ui] [--hud] [--theme name|folder]
//                       [--no-clouds] [--no-rain]
//                       [--stand lat lon] [--look heading pitch] [--zoom x] [--time days]
//                       [--deep-edits dir] [--deep-pixels px] [--deep-height m]
//                       [--deep-rivers m3/s|off] [--deep-cache dir|off] [--deep-orbit]
//                       [--screenshot file.png] [--benchmark frames] [--deep-turns n]
//                       [--deep-fly m/s fps] [--map name]
//                       [--record n dir] [--record-hours h] [--record-walk m]
//                       [--record-turn deg] [--record-spin deg] [--record-land s]
//                       [--record-dig n] [--help]
//
// A bad number, an option without its values or a file that cannot be read
// stops the viewer with a message that names the option; an unknown argument
// is only reported. --help lists the options and exits.
//
// The deep planet is made on a procedural planet (sphorex::procgen), built
// first from the planet options, whose sea, climate, biomes and rivers it
// takes (those of --deep-rivers m³/s or more; 10 by default, off for none),
// which it keeps in the folder of --deep-cache (by default the user's cache
// folder) to read them there the next time. Its edits are kept in the folder
// of --deep-edits, its cells look at most --deep-pixels large, and the eye
// starts walking --deep-height metres over the land nearest to --stand
// (without it, over dry land drawn at random each time, but 20° N 10° E for
// --screenshot, --benchmark and --deep-turns, which fly; with --deep-orbit,
// in orbit over it), looking along --look, with the binoculars at --zoom, at
// --time days. These and the rest of its parameters (its ball,
// its clouds, its terrain's detail and caves, its rivers and lakes, how its
// water and air are drawn) are also `deep.*` in --params and --set
// (deep_params.hpp); --print-params writes them all, the planet's too.
// --theme takes the colours and the textures of a theme (docs/themes.md).
// --no-clouds hides the clouds, --no-rain the rain and snow under them.
// --hud shows lines of numbers at the bottom left: the frames, the date, the
// climate and the cell under the feet, the weather.
// --map shows a map of the climate from orbit (temperature, rain, clouds,
// wind or currents; M in the window goes through them).
//
// --screenshot waits for every chunk in view, saves the image and exits; with
// --no-ui the text and the panels are hidden, for clean renders.
// --benchmark times that many frames without moving, --deep-turns turns that
// many times a quarter, timed, --deep-fly flies ahead 20 s at that speed, at
// that many frames a second at most (0: all it can), timed; they print their
// times and exit. --record saves n frames into dir, each once all in view is
// in, the eye moving between two as --record-hours (the time),
// --record-dig (digging where it looks), --record-walk (on foot, ahead),
// --record-turn (to the right; in the isometric view, round the place
// looked at) and, in orbit, --record-spin (round the planet, to the east) or
// --record-land (down to where --stand put it) say.
//
// On a computer with two GPUs the viewer asks for the faster one, the
// discrete GPU, instead of the integrated one the system gives by default.
// On Linux it finds it in sysfs (gpu_choice.hpp); to choose another, set
// DRI_PRIME yourself, as DRI_PRIME=pci-0000_00_02_0. On macOS, GLFW already
// asks for the discrete GPU of a Mac with two.
#include "app/deep_app.hpp"
#include "app/themes.hpp"
#include "scene/extension.hpp"
#include "scene/gpu_choice.hpp"
#include "scene/options.hpp"
#include "scene/parameter_file.hpp"

#include <raylib.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>

#ifdef __linux__
#include <unistd.h>
#endif

using namespace sphorex;
using namespace sphorex::viewer;

#ifdef _WIN32
// The NVIDIA and AMD drivers look for these in the executable: nonzero asks
// for the discrete GPU.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace {

/// Asks the OpenGL drivers for the best GPU, if there are several, before the
/// window (and its context) is made. What the environment already says wins.
void prefer_discrete_gpu() {
#ifdef __linux__
    if (std::getenv("DRI_PRIME") != nullptr || std::getenv("__NV_PRIME_RENDER_OFFLOAD") != nullptr) return;
    for (const auto& [name, value] : gpu_environment(list_gpus())) setenv(name.c_str(), value.c_str(), 0);
#endif
}

/// Takes the keys straight from the X server, without an input method (ibus):
/// the viewer reads keys, not text. ibus sends each key again a little later,
/// so when Shift is let go and pressed again within a frame or so, its late
/// release undoes the new press: Shift is held, but no longer counts. The
/// other keys repeat while held, and so come back; Shift does not repeat.
void bypass_input_method() {
#ifdef __linux__
    setenv("XMODIFIERS", "@im=none", 1);
#endif
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    try {
        options = parse_args(argc, argv);
        (void)extension();  // stops here if it is wrong
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sphorex_viewer: %s\n", e.what());
        return EXIT_FAILURE;
    }
    if (options.help) {
        std::cout << help_text();
        return EXIT_SUCCESS;
    }
    if (options.print_params) {
        save_parameters(options.planet, options.deep_params, std::cout);
        return EXIT_SUCCESS;
    }
    SetTraceLogLevel(LOG_WARNING);
    try {
        (void)open_theme(options.deep_params.view.theme);  // stops here too, before the planet is made
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sphorex_viewer: %s\n", e.what());
        return EXIT_FAILURE;
    }
    prefer_discrete_gpu();
    bypass_input_method();
    return run_deep(options);
}
