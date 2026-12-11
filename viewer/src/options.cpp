#include "options.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace sphorex::viewer {

namespace {

/// Applies `name=value` to the full planet configuration (grid included).
void set_param(ViewSettings& settings, std::string_view assignment) {
    procgen::PlanetConfig config = planet_config(settings);
    procgen::set_parameter(config, assignment);
    set_planet_config(settings, config);
}

}  // namespace

Options parse_args(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--planet") {
            opt.settings.planet = true;
            apply_planet_grid_defaults(opt.settings);
        }
    }
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (arg == "--depth") opt.settings.depth = std::atoi(next());
        else if (arg == "--shells") opt.settings.num_shells = static_cast<std::uint32_t>(std::max(1, std::atoi(next())));
        else if (arg == "--linear") opt.settings.radial_mode = RadialMode::Linear;
        else if (arg == "--rmin") opt.settings.r_min = std::atof(next());
        else if (arg == "--explode") opt.settings.explode = std::atof(next());
        else if (arg == "--shrink") opt.settings.shrink = std::atof(next());
        else if (arg == "--color") opt.settings.color_mode = static_cast<ColorMode>(std::clamp(std::atoi(next()), 0, kColorModeCount - 1));
        else if (arg == "--cut") {
            const std::string axis = next();
            opt.settings.cut = axis == "x" ? HemisphereCut::PositiveX
                             : axis == "y" ? HemisphereCut::PositiveY
                             : axis == "z" ? HemisphereCut::PositiveZ
                                           : HemisphereCut::None;
        }
        else if (arg == "--planet") {}
        else if (arg == "--seed") opt.settings.config.tectonics.seed = std::strtoull(next(), nullptr, 10);
        else if (arg == "--plates") opt.settings.config.tectonics.plate_count = std::atoi(next());
        else if (arg == "--continental") opt.settings.config.tectonics.continental_fraction = std::atof(next());
        else if (arg == "--ocean") opt.settings.config.voxels.sea = terrain::SeaLevel::ocean_fraction(std::atof(next()));
        else if (arg == "--sea-level") opt.settings.config.voxels.sea = terrain::SeaLevel::at_elevation(std::atof(next()));
        else if (arg == "--elev-min") {
            opt.settings.config.voxels.min_elevation_km = std::atof(next());
            opt.settings.config.voxels.fit_elevation_range = false;
        }
        else if (arg == "--elev-max") {
            opt.settings.config.voxels.max_elevation_km = std::atof(next());
            opt.settings.config.voxels.fit_elevation_range = false;
        }
        else if (arg == "--set") set_param(opt.settings, next());
        else if (arg == "--params") {
            const char* path = next();
            std::ifstream file(path);
            if (!file) throw std::invalid_argument(std::string("cannot open ") + path);
            procgen::PlanetConfig config = planet_config(opt.settings);
            procgen::load_parameters(config, file);
            set_planet_config(opt.settings, config);
        }
        else if (arg == "--print-params") opt.print_params = true;
        else if (arg == "--equalization") opt.settings.config.voxels.equalization = std::atof(next());
        else if (arg == "--no-water") opt.settings.show_water = false;
        else if (arg == "--no-edges") opt.display.edges = false;
        else if (arg == "--no-axes") opt.display.axes = false;
        else if (arg == "--no-ui") opt.ui = false;
        else if (arg == "--view") {
            OrbitCamera cam;
            cam.yaw = static_cast<float>(std::atof(next()));
            cam.pitch = static_cast<float>(std::atof(next()));
            cam.distance = static_cast<float>(std::atof(next()));
            opt.camera = cam;
        }
        else if (arg == "--time") opt.time_days = std::atof(next());
        else if (arg == "--time-speed") opt.time_speed = std::clamp(std::atof(next()), 0.0, TimeSpeed::kMaxPosition);
        else if (arg == "--daily-mean") opt.display.daily_mean = true;
        else if (arg == "--camera-light") opt.display.star_light = false;
        else if (arg == "--no-clouds") opt.display.clouds = false;
        else if (arg == "--no-rain") opt.display.rain = false;
        else if (arg == "--no-rivers") opt.settings.show_rivers = false;
        else if (arg == "--ice-age") opt.settings.glacial_kyr = std::atof(next());
        else if (arg == "--benchmark") opt.benchmark_frames = std::max(1, std::atoi(next()));
        else if (arg == "--screenshot") opt.screenshot = next();
        else std::fprintf(stderr, "ignoring unknown argument: %s\n", arg.c_str());
    }
    return opt;
}

}  // namespace sphorex::viewer
