#include "options.hpp"

#include "deep_samples.hpp"
#include "parameter_file.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <optional>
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
    procgen::set_parameter(o.planet, std::string(name) + "=" + std::string(value));
}

/// An option: its name, how many values follow it and what it does with them.
struct Option {
    std::string_view name;
    int values = 0;
    void (*apply)(Options&, Values);
};

// clang-format off
const Option kOptions[] = {
    // The planet.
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
    {"--set", 1, [](Options& o, Values v) { set_parameter(o.planet, o.deep_params, v[0]); }},
    {"--params", 1, [](Options& o, Values v) {
        std::ifstream file = open(v[0]);
        load_parameters(o.planet, o.deep_params, file);
    }},
    {"--print-params", 0, [](Options& o, Values) { o.print_params = true; }},

    // What is shown.
    {"--no-ui", 0, [](Options& o, Values) { o.ui = false; }},
    {"--hud", 0, [](Options& o, Values) { o.hud = true; }},
    {"--no-clouds", 0, [](Options& o, Values) { o.clouds = false; }},
    {"--no-rain", 0, [](Options& o, Values) { o.rain = false; }},

    // The deep planet.
    {"--deep-edits", 1, [](Options& o, Values v) { o.deep_params.edits = v[0]; }},
    {"--deep-height", 1, [](Options& o, Values v) {
        o.deep_params.height_m = std::clamp(number<double>(v[0]), 0.5, 1e7);
    }},
    {"--deep-rivers", 1, [](Options& o, Values v) {
        o.deep_params.rivers_m3s = v[0] == "off" ? -1.0 : std::clamp(number<double>(v[0]), 0.0, 1e7);
    }},
    {"--deep-cache", 1, [](Options& o, Values v) { o.deep_params.cache = v[0]; }},
    {"--deep-pixels", 1, [](Options& o, Values v) {
        o.deep_params.pixels = std::clamp(number<double>(v[0]), 1.0, 64.0);
    }},

    {"--samples", 1, [](Options& o, Values v) {
        if (v[0] != kSamplesHere && !biome_named(v[0])) {
            throw std::invalid_argument("unknown biome '" + std::string(v[0]) + "' (" + biome_words() + " or here)");
        }
        o.samples = v[0];
        o.deep_params.cover = 0.0;  // on ground of their own
    }},

    // The camera and the time.
    {"--stand", 2, [](Options& o, Values v) {
        o.stand_deg = {std::clamp(number<double>(v[0]), -90.0, 90.0), number<double>(v[1])};
    }},
    {"--look", 2, [](Options& o, Values v) {
        o.look_deg = {number<double>(v[0]), std::clamp(number<double>(v[1]), -89.0, 89.0)};
    }},
    {"--zoom", 1, [](Options& o, Values v) { o.surface_zoom = std::max(1.0, number<double>(v[0])); }},
    {"--deep-orbit", 0, [](Options& o, Values) { o.deep_orbit = true; }},
    {"--time", 1, [](Options& o, Values v) {
         o.time_days = number<double>(v[0]);
         o.time_set = true;
     }},
    {"--map", 1, [](Options& o, Values v) {
        const std::optional<ClimateLayer> layer = layer_named(v[0]);
        if (!layer) {
            throw std::invalid_argument("unknown map '" + std::string(v[0]) +
                                        "' (off, temperature, rain, clouds, wind or currents)");
        }
        o.map = *layer;
    }},

    // Runs that end by themselves.
    {"--screenshot", 1, [](Options& o, Values v) { o.screenshot = v[0]; }},
    {"--benchmark", 1, [](Options& o, Values v) { o.benchmark_frames = std::max(1, number<int>(v[0])); }},
    {"--deep-turns", 1, [](Options& o, Values v) { o.deep_turns = std::max(1, number<int>(v[0])); }},
    {"--deep-fly", 2, [](Options& o, Values v) {
        o.fly_speed = std::max(1.0, number<double>(v[0]));
        o.fly_fps = std::max(0, number<int>(v[1]));
    }},
    {"--record", 2, [](Options& o, Values v) {
        o.record_frames = std::max(1, number<int>(v[0]));
        o.record_dir = v[1];
    }},
    {"--record-hours", 1, [](Options& o, Values v) { o.record_hours = number<double>(v[0]); }},
    {"--record-walk", 1, [](Options& o, Values v) { o.record_walk_m = std::max(0.0, number<double>(v[0])); }},
    {"--record-turn", 1, [](Options& o, Values v) { o.record_turn_deg = number<double>(v[0]); }},
    {"--record-spin", 1, [](Options& o, Values v) { o.record_spin_deg = number<double>(v[0]); }},
    {"--record-dig", 1, [](Options& o, Values v) { o.record_digs = std::max(0, number<int>(v[0])); }},
    {"--record-land", 1, [](Options& o, Values v) { o.record_land_s = std::max(0.0, number<double>(v[0])); }},
};
// clang-format on

}  // namespace

procgen::PlanetConfig default_planet_config() {
    procgen::PlanetConfig config;
    // 70 shells for the relief and the sky above it: about 0.4 km a shell.
    config.voxels.grid = {.radius = 1.0, .r_min = 0.7, .num_shells = 70, .radial_mode = RadialMode::Linear, .depth = 7};
    return config;
}

Options parse_args(int argc, char** argv) {
    const std::vector<std::string_view> words(argv + 1, argv + argc);
    Options opt;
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
