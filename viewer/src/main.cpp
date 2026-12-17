// Sphorex Viewer — interactive raylib window to inspect and debug the Sphorex
// spherical grid: 8 octants → 48 right spherical triangles → n bisections →
// M radial shells.
//
// Usage: sphorex_viewer [--depth n] [--shells m] [--linear | --constant-volume] [--rmin r]
//                       [--explode e] [--shrink s] [--cut x|y|z|none] [--color 0-16]
//                       [--planet] [--seed n] [--plates n] [--continental f]
//                       [--ocean f | --sea-level km] [--elev-min km] [--elev-max km]
//                       [--equalization 0-1] [--set name=value]... [--params file]
//                       [--print-params] [--no-water] [--edges | --no-edges] [--no-poles] [--no-ui]
//                       [--surface] [--stand lat lon] [--look heading pitch] [--zoom x] [--follow-moon]
//                       [--view yaw pitch distance] [--time days] [--time-speed 0-100]
//                       [--daily-mean] [--camera-light] [--no-clouds] [--no-rain]
//                       [--no-rivers] [--ice-age kyr] [--constellations]
//                       [--deep] [--deep-edits dir] [--deep-pixels px] [--deep-height m]
//                       [--deep-rivers m3/s|off] [--deep-cache dir|off] [--deep-orbit]
//                       [--screenshot file.png] [--benchmark frames]
//
// A bad number, an option without its values or a file that cannot be read
// stops the viewer with a message that names the option; an unknown argument
// is only reported.
//
// --deep shows instead a planet of cells of a metre, generated as the eye
// needs it, to fly over, walk on and dig (deep_app.cpp has the keys). It is
// the planet of --planet with the same options, whose sea, climate, biomes
// and rivers it takes (those of --deep-rivers m³/s or more; 100 by default,
// off for none), which it keeps in the folder of --deep-cache (by default
// the user's cache folder) to read them there the next time. Its
// edits are kept in the folder of --deep-edits, its cells look at most
// --deep-pixels large, and the eye starts --deep-height metres over the land
// nearest to --stand (or, with --deep-orbit, in orbit over it). These and the rest of its parameters (its ball, its
// clouds, its terrain's detail and caves, its rivers and lakes, how its
// water and air are drawn) are also `deep.*` in --params and --set
// (deep_params.hpp). With --screenshot it waits for every chunk in view;
// --benchmark times the frames without moving.
//
// --planet shows a procedural tectonic planet on the grid (it first switches
// the grid to planet defaults; later grid options still override them).
// The planet is lit by its star: the planet stays still and the star moves
// across its sky (orbit + spin, see sphorex/star/star_system.hpp). --time
// sets the simulated time in days and --time-speed the position of the time
// speed slider (0 = stopped). --daily-mean lights the planet with the star's
// irradiance averaged over one day instead of the instantaneous one, which
// shows the seasons without the flicker of fast days. --camera-light lights
// the planet from the camera instead, so the night side shows its colours.
//
// The star also drives the planet's climate (sphorex/climate/climate_map.hpp,
// land and sea): the colour modes "climate: temperature" and "climate: ice
// and snow" follow the time, so ice caps grow in winter and shrink in summer
// and continents swing more than the sea. The luminosity, greenhouse and
// start temperature sliders rebuild the climate only (the terrain is kept).
// Sea ice grows and melts with the seasons. The "ice age" slider (or
// --ice-age kyr) runs that many thousand years of orbital cycles, growing and
// melting ice sheets on land (sphorex/surface/glaciation.hpp), and shows the
// climate at the end. The precipitation modes show the rain and snow of the
// moment and of the year (sphorex/climate/precipitation.hpp): wet tropics,
// subtropical and continental deserts, rainy windward coasts. The clouds of
// that model, drawn from the seed (sphorex/clouds/clouds.hpp), fill the
// planet's air cells as translucent voxels at their heights and drift over
// it (--no-clouds hides them), with the rain and snow of the moment under
// them (--no-rain hides it). The rain and the mountains' snow run off into
// rivers and lakes (sphorex/surface/rivers.hpp), which take over the
// planet's cells (depth 6 and finer) and freeze in winter (--no-rivers hides
// them).
//
// --screenshot renders a few frames, selects the cell under the screen centre,
// saves the image and exits (useful for automated smoke tests). With --no-ui
// the panels are hidden and no cell is selected, for clean renders.
// --benchmark turns the camera around for that many frames, as fast as they
// can be drawn, prints their times and exits.
//
// On a computer with two GPUs the viewer asks for the faster one, the
// discrete GPU, instead of the integrated one the system gives by default,
// and prints the one it got. On Linux it finds it in sysfs (gpu_choice.hpp);
// to choose another, set DRI_PRIME yourself, as DRI_PRIME=pci-0000_00_02_0.
// On macOS, GLFW already asks for the discrete GPU of a Mac with two.
// On Linux the panel's first section offers the GPUs to choose from: the
// viewer starts again on the one chosen, where it was (--restore, which
// reads the file it leaves and removes it; see restart_state.hpp).
#include "gpu_choice.hpp"
#include "deep_app.hpp"
#include "options.hpp"
#include "parameter_file.hpp"
#include "restart_state.hpp"
#include "viewer_app.hpp"

#include <raylib.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <string>

#ifdef __linux__
#include <filesystem>
#include <fstream>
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
/// Returns the GPUs to choose from in the panel, with the one in use.
void prefer_discrete_gpu(Options& options) {
#ifdef __linux__
    options.gpus = list_gpus();
    if (std::getenv("DRI_PRIME") == nullptr && std::getenv("__NV_PRIME_RENDER_OFFLOAD") == nullptr)
        for (const auto& [name, value] : gpu_environment(options.gpus)) setenv(name.c_str(), value.c_str(), 0);
    options.gpu = gpu_in_use(options.gpus, std::getenv("DRI_PRIME"), std::getenv("__NV_PRIME_RENDER_OFFLOAD"));
#else
    (void)options;
#endif
}

/// Starts the viewer again on another GPU, where it was: this process becomes
/// the new one. Returns only if it cannot.
int restart(const GpuDevice& gpu, const RestartState& state) {
#ifdef __linux__
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path file = fs::temp_directory_path(error) / ("sphorex_viewer_" + std::to_string(getpid()) + ".restart");
    {
        std::ofstream out(file);
        save_restart_state(state, out);
        if (!out) {
            std::fprintf(stderr, "sphorex_viewer: cannot write %s\n", file.c_str());
            return EXIT_FAILURE;
        }
    }
    for (const std::string& name : gpu_variables()) unsetenv(name.c_str());
    for (const auto& [name, value] : gpu_environment(gpu)) setenv(name.c_str(), value.c_str(), 1);
    std::fflush(stdout);
    const std::string path = file.string();
    char* const args[] = {const_cast<char*>("sphorex_viewer"), const_cast<char*>("--restore"),
                          const_cast<char*>(path.c_str()), nullptr};
    execv("/proc/self/exe", args);
    std::perror("sphorex_viewer: cannot start again");
    fs::remove(file, error);
#else
    (void)gpu;
    (void)state;
#endif
    return EXIT_FAILURE;
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    try {
        options = parse_args(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sphorex_viewer: %s\n", e.what());
        return EXIT_FAILURE;
    }
    if (options.print_params) {
        save_parameters(options.settings, options.display, options.deep_params, std::cout);
        return EXIT_SUCCESS;
    }
    SetTraceLogLevel(LOG_WARNING);
    prefer_discrete_gpu(options);
    if (options.deep) return run_deep(options);
    std::optional<ViewerApp::Restart> again;
    {
        ViewerApp app(options);
        const int status = app.run();
        if (!app.restart()) return status;
        again = app.restart();
    }  // Its threads and window are gone before this process becomes another.
    return restart(options.gpus[static_cast<std::size_t>(again->gpu)], again->state);
}
