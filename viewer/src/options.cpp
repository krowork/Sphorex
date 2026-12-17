#include "options.hpp"

#include "parameter_file.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace sphorex::viewer {

namespace {

/// The words that follow an option: its values.
using Values = std::span<const std::string_view>;

/// A number, all of the word or nothing.
template <class T>
T number(std::string_view word) {
    T value{};
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
    if (error != std::errc{} || end != word.data() + word.size()) {
        throw std::invalid_argument("bad number '" + std::string(word) + "'");
    }
    return value;
}

std::ifstream open(std::string_view path) {
    std::ifstream file{std::string(path)};
    if (!file) throw std::invalid_argument("cannot open " + std::string(path));
    return file;
}

/// Sets planet parameters by name (sphorex/procgen/parameters.hpp), as --set does.
void set(Options& o, std::string_view name, std::string_view value) {
    set_parameter(o.settings, o.display, std::string(name) + "=" + std::string(value));
}

/// An option: its name, how many values follow it and what it does with them.
struct Option {
    std::string_view name;
    int values = 0;
    void (*apply)(Options&, Values);
};

// clang-format off
const Option kOptions[] = {
    // The grid.
    {"--depth", 1, [](Options& o, Values v) { o.settings.depth = number<int>(v[0]); }},
    {"--shells", 1, [](Options& o, Values v) {
        o.settings.num_shells = static_cast<std::uint32_t>(std::max(1, number<int>(v[0])));
    }},
    {"--linear", 0, [](Options& o, Values) { o.settings.radial_mode = RadialMode::Linear; }},
    {"--constant-volume", 0, [](Options& o, Values) { o.settings.radial_mode = RadialMode::ConstantVolume; }},
    {"--rmin", 1, [](Options& o, Values v) { o.settings.r_min = number<double>(v[0]); }},
    {"--explode", 1, [](Options& o, Values v) { o.settings.explode = number<double>(v[0]); }},
    {"--shrink", 1, [](Options& o, Values v) { o.settings.shrink = number<double>(v[0]); }},
    {"--color", 1, [](Options& o, Values v) {
        o.settings.color_mode = static_cast<ColorMode>(std::clamp(number<int>(v[0]), 0, kColorModeCount - 1));
    }},
    {"--cut", 1, [](Options& o, Values v) {
        if (v[0] == "x") o.settings.cut = HemisphereCut::PositiveX;
        else if (v[0] == "y") o.settings.cut = HemisphereCut::PositiveY;
        else if (v[0] == "z") o.settings.cut = HemisphereCut::PositiveZ;
        else if (v[0] == "none") o.settings.cut = HemisphereCut::None;
        else throw std::invalid_argument("expected x, y, z or none, got '" + std::string(v[0]) + "'");
    }},

    // The planet. --planet itself is read first (see parse_args()).
    {"--planet", 0, [](Options&, Values) {}},
    {"--seed", 1, [](Options& o, Values v) { set(o, "seed", v[0]); }},
    {"--plates", 1, [](Options& o, Values v) { set(o, "plate_count", v[0]); }},
    {"--continental", 1, [](Options& o, Values v) { set(o, "continental_fraction", v[0]); }},
    {"--ocean", 1, [](Options& o, Values v) {
        set(o, "sea.value", v[0]);
        set(o, "sea.mode", "ocean_fraction");
    }},
    {"--sea-level", 1, [](Options& o, Values v) {
        set(o, "sea.value", v[0]);
        set(o, "sea.mode", "elevation");
    }},
    {"--elev-min", 1, [](Options& o, Values v) {
        set(o, "min_elevation_km", v[0]);
        set(o, "fit_elevation_range", "false");
    }},
    {"--elev-max", 1, [](Options& o, Values v) {
        set(o, "max_elevation_km", v[0]);
        set(o, "fit_elevation_range", "false");
    }},
    {"--equalization", 1, [](Options& o, Values v) { set(o, "equalization", v[0]); }},
    {"--set", 1, [](Options& o, Values v) { set_parameter(o.settings, o.display, o.deep_params, v[0]); }},
    {"--params", 1, [](Options& o, Values v) {
        std::ifstream file = open(v[0]);
        load_parameters(o.settings, o.display, o.deep_params, file);
    }},
    {"--print-params", 0, [](Options& o, Values) { o.print_params = true; }},
    {"--no-water", 0, [](Options& o, Values) { o.settings.show_water = false; }},
    {"--no-rivers", 0, [](Options& o, Values) { o.settings.show_rivers = false; }},
    {"--ice-age", 1, [](Options& o, Values v) { o.settings.glacial_kyr = number<double>(v[0]); }},

    // What is shown, and how.
    {"--edges", 0, [](Options& o, Values) { o.display.edges = true; }},
    {"--no-edges", 0, [](Options& o, Values) { o.display.edges = false; }},
    {"--no-poles", 0, [](Options& o, Values) { o.display.poles = false; }},
    {"--no-axes", 0, [](Options& o, Values) { o.display.poles = false; }},  // its former name
    {"--no-ui", 0, [](Options& o, Values) { o.ui = false; }},
    {"--daily-mean", 0, [](Options& o, Values) { o.display.daily_mean = true; }},
    {"--camera-light", 0, [](Options& o, Values) { o.display.star_light = false; }},
    {"--no-clouds", 0, [](Options& o, Values) { o.display.clouds = false; }},
    {"--no-rain", 0, [](Options& o, Values) { o.display.rain = false; }},
    {"--constellations", 0, [](Options& o, Values) { o.display.constellations = true; }},

    // The camera and the time.
    {"--surface", 0, [](Options& o, Values) { o.surface = true; }},
    {"--stand", 2, [](Options& o, Values v) {
        o.surface = true;
        o.stand_deg = {std::clamp(number<double>(v[0]), -90.0, 90.0), number<double>(v[1])};
    }},
    {"--look", 2, [](Options& o, Values v) {
        o.look_deg = {number<double>(v[0]), std::clamp(number<double>(v[1]), -89.0, 89.0)};
    }},
    {"--zoom", 1, [](Options& o, Values v) { o.surface_zoom = std::max(1.0, number<double>(v[0])); }},
    {"--follow-moon", 0, [](Options& o, Values) { o.follow_moon = true; }},
    {"--deep", 0, [](Options& o, Values) { o.deep = true; }},
    {"--deep-orbit", 0, [](Options& o, Values) {
        o.deep = true;
        o.deep_orbit = true;
    }},
    {"--deep-edits", 1, [](Options& o, Values v) {
        o.deep = true;
        o.deep_params.edits = v[0];
    }},
    {"--deep-height", 1, [](Options& o, Values v) {
        o.deep = true;
        o.deep_params.height_m = std::clamp(number<double>(v[0]), 0.5, 1e7);
    }},
    {"--deep-rivers", 1, [](Options& o, Values v) {
        o.deep = true;
        o.deep_params.rivers_m3s = v[0] == "off" ? -1.0 : std::clamp(number<double>(v[0]), 0.0, 1e7);
    }},
    {"--deep-cache", 1, [](Options& o, Values v) {
        o.deep = true;
        o.deep_params.cache = v[0];
    }},
    {"--deep-pixels", 1, [](Options& o, Values v) {
        o.deep = true;
        o.deep_params.pixels = std::clamp(number<double>(v[0]), 1.0, 64.0);
    }},
    {"--view", 3, [](Options& o, Values v) {
        o.camera = OrbitCamera{number<float>(v[0]), number<float>(v[1]), number<float>(v[2])};
    }},
    {"--time", 1, [](Options& o, Values v) {
         o.time_days = number<double>(v[0]);
         o.time_set = true;
     }},
    {"--time-speed", 1, [](Options& o, Values v) {
        o.time_speed = std::clamp(number<double>(v[0]), 0.0, TimeSpeed::kMaxPosition);
    }},
    {"--restore", 1, [](Options& o, Values v) {
        RestartState state;
        {
            std::ifstream file = open(v[0]);
            state = load_restart_state(file);
        }
        std::error_code ignored;
        std::filesystem::remove(std::string(v[0]), ignored);
        restore(o, state);
    }},

    // Runs that end by themselves.
    {"--screenshot", 1, [](Options& o, Values v) { o.screenshot = v[0]; }},
    {"--benchmark", 1, [](Options& o, Values v) { o.benchmark_frames = std::max(1, number<int>(v[0])); }},
    {"--deep-turns", 1, [](Options& o, Values v) { o.deep_turns = std::max(1, number<int>(v[0])); }},
};
// clang-format on

}  // namespace

void restore(Options& options, const RestartState& state) {
    options.settings = state.settings;
    options.display = state.display;
    options.camera = OrbitCamera{state.camera.yaw, state.camera.pitch, state.camera.distance};
    options.time_days = state.time_days;
    options.time_set = true;
    options.time_speed = state.time_speed;
    options.follow_moon = state.follow_moon;
}

Options parse_args(int argc, char** argv) {
    const std::vector<std::string_view> words(argv + 1, argv + argc);
    Options opt;
    // The planet's grid first, wherever it is asked for (--deep takes its sea
    // from that planet): the grid's own options override it.
    const bool deep = std::ranges::any_of(words, [](std::string_view w) { return w.starts_with("--deep"); });
    if (deep || std::ranges::find(words, "--planet") != words.end()) {
        opt.settings.planet = true;
        apply_planet_grid_defaults(opt.settings);
    }
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string_view word = words[i];
        const auto option = std::ranges::find(kOptions, word, &Option::name);
        if (option == std::end(kOptions)) {
            std::fprintf(stderr, "ignoring unknown argument: %s\n", std::string(word).c_str());
            continue;
        }
        const auto count = static_cast<std::size_t>(option->values);
        if (i + count >= words.size()) {
            throw std::invalid_argument(std::string(word) + ": needs " + std::to_string(count) +
                                        (count == 1 ? " value" : " values"));
        }
        try {
            option->apply(opt, Values(words).subspan(i + 1, count));
        } catch (const std::invalid_argument& e) {
            throw std::invalid_argument(std::string(word) + ": " + e.what());
        }
        i += count;
    }
    // Those of the heaps that only make sense together (lives, stages).
    opt.deep_params.heaps.check();
    return opt;
}

}  // namespace sphorex::viewer
