// Sphorex Viewer — interactive raylib window to inspect and debug the Sphorex
// spherical grid: 8 octants → 48 right spherical triangles → n bisections →
// M radial shells.
//
// Usage: sphorex_viewer [--depth n] [--shells m] [--linear] [--rmin r]
//                       [--explode e] [--shrink s] [--cut x|y|z] [--color 0-16]
//                       [--planet] [--seed n] [--plates n] [--continental f]
//                       [--ocean f | --sea-level km] [--elev-min km] [--elev-max km]
//                       [--equalization 0-1] [--set name=value]... [--params file]
//                       [--print-params] [--no-water] [--no-edges] [--no-poles] [--no-ui] [--surface] [--zoom x] [--follow-moon]
//                       [--view yaw pitch distance] [--time days] [--time-speed 0-100]
//                       [--daily-mean] [--camera-light] [--no-clouds] [--no-rain]
//                       [--no-rivers] [--ice-age kyr] [--constellations]
//                       [--screenshot file.png] [--benchmark frames]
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
// discrete GPU, instead of the integrated one the system gives by default.
// To keep the integrated one, run it with DRI_PRIME=0 (Linux).
#include "options.hpp"
#include "parameter_file.hpp"
#include "viewer_app.hpp"

#include <raylib.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>

#ifdef __linux__
#include <filesystem>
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

/// Asks the OpenGL drivers for the discrete GPU, if there is one, before the
/// window (and its context) is made. What the environment already says wins.
void prefer_discrete_gpu() {
#ifdef __linux__
    // Mesa's drivers: the other GPU, if any (else the only one).
    setenv("DRI_PRIME", "1", 0);
    // NVIDIA's own driver, which offloads only when asked.
    if (std::error_code error; std::filesystem::exists("/proc/driver/nvidia", error)) {
        setenv("__NV_PRIME_RENDER_OFFLOAD", "1", 0);
        setenv("__GLX_VENDOR_LIBRARY_NAME", "nvidia", 0);
    }
#endif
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
        save_parameters(options.settings, options.display, std::cout);
        return EXIT_SUCCESS;
    }
    SetTraceLogLevel(LOG_WARNING);
    prefer_discrete_gpu();
    ViewerApp app(options);
    return app.run();
}
