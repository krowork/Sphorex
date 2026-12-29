#include "scene/options.hpp"

#include "scene/deep_samples.hpp"
#include "scene/parameter_file.hpp"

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

// The sections of the help.
constexpr std::string_view kPlanet = "The planet";
constexpr std::string_view kShown = "What is shown";
constexpr std::string_view kDeep = "The deep planet";
constexpr std::string_view kView = "The camera and the time";
constexpr std::string_view kRuns = "Runs that end by themselves";
constexpr std::string_view kHelp = "Help";

/// An option: its name, how many values follow it and what it does with them.
/// The section, the names of the values and the text (ASCII, its lines short
/// enough for 80 columns) are for the help.
struct Option {
    std::string_view section;
    std::string_view name;
    int values = 0;
    std::string_view value_names;
    std::string_view help;
    void (*apply)(Options&, Values);
};

// clang-format off
const Option kOptions[] = {
    // The planet.
    {kPlanet, "--seed", 1, "n",
     "seed the planet is made from",
     [](Options& o, Values v) { set(o, "seed", v[0]); }},
    {kPlanet, "--plates", 1, "n",
     "number of tectonic plates",
     [](Options& o, Values v) { set(o, "plate_count", v[0]); }},
    {kPlanet, "--continental", 1, "f",
     "fraction of continental crust, 0 to 1",
     [](Options& o, Values v) { set(o, "continental_fraction", v[0]); }},
    {kPlanet, "--ocean", 1, "f",
     "fraction of the surface under the sea, 0 to 1",
     [](Options& o, Values v) {
        set(o, "sea.value", v[0]);
        set(o, "sea.mode", "ocean_fraction");
    }},
    {kPlanet, "--sea-level", 1, "km",
     "sea level at this elevation, instead of --ocean",
     [](Options& o, Values v) {
        set(o, "sea.value", v[0]);
        set(o, "sea.mode", "elevation");
    }},
    {kPlanet, "--elev-min", 1, "km",
     "lowest elevation, the relief clamped to it",
     [](Options& o, Values v) {
        set(o, "min_elevation_km", v[0]);
        set(o, "fit_elevation_range", "false");
    }},
    {kPlanet, "--elev-max", 1, "km",
     "highest elevation, the relief clamped to it",
     [](Options& o, Values v) {
        set(o, "max_elevation_km", v[0]);
        set(o, "fit_elevation_range", "false");
    }},
    {kPlanet, "--set", 1, "name=value",
     "set any parameter by name (repeatable)",
     [](Options& o, Values v) { set_parameter(o.planet, o.deep_params, v[0]); }},
    {kPlanet, "--params", 1, "file",
     "load the parameters of a file",
     [](Options& o, Values v) {
        std::ifstream file = open(v[0]);
        load_parameters(o.planet, o.deep_params, file);
    }},
    {kPlanet, "--print-params", 0, "",
     "write every parameter with its value and exit",
     [](Options& o, Values) { o.print_params = true; }},

    // What is shown.
    {kShown, "--no-ui", 0, "",
     "hide the controls, the palette and the text",
     [](Options& o, Values) { o.ui = false; }},
    {kShown, "--hud", 0, "",
     "show lines of numbers at the bottom left",
     [](Options& o, Values) { o.hud = true; }},
    {kShown, "--theme", 1, "name|folder",
     "the colours and the textures of this theme",
     [](Options& o, Values v) { o.deep_params.view.theme = v[0]; }},
    {kShown, "--no-clouds", 0, "",
     "hide the clouds",
     [](Options& o, Values) { o.clouds = false; }},
    {kShown, "--no-rain", 0, "",
     "hide the rain and the snow",
     [](Options& o, Values) { o.rain = false; }},

    // The deep planet.
    {kDeep, "--deep-edits", 1, "dir",
     "keep the edits in this folder",
     [](Options& o, Values v) { o.deep_params.edits = v[0]; }},
    {kDeep, "--deep-height", 1, "m",
     "start this high over the ground",
     [](Options& o, Values v) {
        o.deep_params.height_m = std::clamp(number<double>(v[0]), 0.5, 1e7);
    }},
    {kDeep, "--deep-rivers", 1, "m3/s|off",
     "lay the rivers of this discharge or more",
     [](Options& o, Values v) {
        o.deep_params.ground.rivers.min_discharge_m3s = v[0] == "off" ? -1.0 : std::clamp(number<double>(v[0]), 0.0, 1e7);
    }},
    {kDeep, "--deep-cache", 1, "dir|off",
     "where valleys and rivers are kept between runs",
     [](Options& o, Values v) { o.deep_params.cache = v[0]; }},
    {kDeep, "--deep-pixels", 1, "px",
     "how large the cells look at most, 1 to 64",
     [](Options& o, Values v) {
        o.deep_params.pixels = std::clamp(number<double>(v[0]), 1.0, 64.0);
    }},

    {kDeep, "--samples", 1, "biome|here",
     "set out what stands on the ground of a biome",
     [](Options& o, Values v) {
        if (v[0] != kSamplesHere && !biome_named(v[0])) {
            throw std::invalid_argument("unknown biome '" + std::string(v[0]) + "' (" + biome_words() + " or here)");
        }
        o.samples = v[0];
        o.deep_params.ground.cover = 0.0;  // on ground of their own
    }},

    // The camera and the time.
    {kView, "--stand", 2, "lat lon",
     "start over the land nearest to there, in degrees",
     [](Options& o, Values v) {
        o.stand_deg = {std::clamp(number<double>(v[0]), -90.0, 90.0), number<double>(v[1])};
    }},
    {kView, "--look", 2, "heading pitch",
     "look that way at the start, in degrees",
     [](Options& o, Values v) {
        o.look_deg = {number<double>(v[0]), std::clamp(number<double>(v[1]), -89.0, 89.0)};
    }},
    {kView, "--zoom", 1, "x",
     "start with the binoculars at x times",
     [](Options& o, Values v) { o.surface_zoom = std::max(1.0, number<double>(v[0])); }},
    {kView, "--deep-orbit", 0, "",
     "start in orbit",
     [](Options& o, Values) { o.deep_orbit = true; }},
    {kView, "--deep-iso", 1, "m",
     "start in the isometric view, this far away",
     [](Options& o, Values v) { o.deep_iso_m = std::max(1.0, number<double>(v[0])); }},
    {kView, "--time", 1, "days",
     "date and time to start at",
     [](Options& o, Values v) {
         o.time_days = number<double>(v[0]);
         o.time_set = true;
     }},
    {kView, "--map", 1, "name",
     "climate map from orbit: off, temperature, rain,\nclouds, wind or currents",
     [](Options& o, Values v) {
        const std::optional<ClimateLayer> layer = layer_named(v[0]);
        if (!layer) {
            throw std::invalid_argument("unknown map '" + std::string(v[0]) +
                                        "' (off, temperature, rain, clouds, wind or currents)");
        }
        o.map = *layer;
    }},

    // Runs that end by themselves.
    {kRuns, "--screenshot", 1, "file.png",
     "save an image once all in view is in",
     [](Options& o, Values v) { o.screenshot = v[0]; }},
    {kRuns, "--benchmark", 1, "frames",
     "time this many frames without moving",
     [](Options& o, Values v) { o.benchmark_frames = std::max(1, number<int>(v[0])); }},
    {kRuns, "--deep-turns", 1, "n",
     "time n quarter turns to the right",
     [](Options& o, Values v) { o.deep_turns = std::max(1, number<int>(v[0])); }},
    {kRuns, "--deep-fly", 2, "m/s fps",
     "time a flight of 20 s at that speed, at that many\nframes a second at most (0: all it can)",
     [](Options& o, Values v) {
        o.fly_speed = std::max(1.0, number<double>(v[0]));
        o.fly_fps = std::max(0, number<int>(v[1]));
    }},
    {kRuns, "--record", 2, "n dir",
     "save n frames into a folder, moving between two as\nthe options below say",
     [](Options& o, Values v) {
        o.record_frames = std::max(1, number<int>(v[0]));
        o.record_dir = v[1];
    }},
    {kRuns, "--record-hours", 1, "h",
     "the time goes on by h hours",
     [](Options& o, Values v) { o.record_hours = number<double>(v[0]); }},
    {kRuns, "--record-walk", 1, "m",
     "the eye walks m metres ahead",
     [](Options& o, Values v) { o.record_walk_m = std::max(0.0, number<double>(v[0])); }},
    {kRuns, "--record-turn", 1, "deg",
     "it turns to the right (in the isometric view, round\nthe place it looks at)",
     [](Options& o, Values v) { o.record_turn_deg = number<double>(v[0]); }},
    {kRuns, "--record-spin", 1, "deg",
     "in orbit, it goes east round the planet",
     [](Options& o, Values v) { o.record_spin_deg = number<double>(v[0]); }},
    {kRuns, "--record-dig", 1, "n",
     "it digs n times where it looks",
     [](Options& o, Values v) { o.record_digs = std::max(0, number<int>(v[0])); }},
    {kRuns, "--record-fall", 1, "s",
     "it digs only after the first, and what comes loose\nfalls for s seconds a frame, not all the way at once",
     [](Options& o, Values v) { o.record_fall_s = std::max(0.0, number<double>(v[0])); }},
    {kRuns, "--record-blast", 1, "kg",
     "after the first, that much TNT goes off where it\nlooks; best with --record-fall",
     [](Options& o, Values v) { o.record_blast_kg = std::max(0.0, number<double>(v[0])); }},
    {kRuns, "--record-land", 1, "s",
     "from orbit, it flies down to --stand, s seconds of\nthe flight a frame",
     [](Options& o, Values v) { o.record_land_s = std::max(0.0, number<double>(v[0])); }},

    {kHelp, "--help", 0, "",
     "write this help and exit",
     [](Options& o, Values) { o.help = true; }},
};
// clang-format on

}  // namespace

std::string help_text() {
    constexpr std::size_t kColumn = 28;  // where the texts start
    std::string text = "Usage: sphorex_viewer [options]\n";
    std::string_view section;
    for (const Option& option : kOptions) {
        if (option.section != section) {
            section = option.section;
            text += "\n" + std::string(section) + ":\n";
        }
        std::string line = "  " + std::string(option.name);
        if (!option.value_names.empty()) line += " " + std::string(option.value_names);
        line.resize(std::max(line.size() + 2, kColumn), ' ');
        for (const char c : option.help) {
            line += c;
            if (c == '\n') line.append(kColumn, ' ');
        }
        text += line + "\n";
    }
    return text;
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
        if (opt.help) return opt;  // whatever follows
        i += count;
    }
    // Those of the heaps that only make sense together (lives, stages).
    opt.deep_params.heaps.check();
    return opt;
}

}  // namespace sphorex::viewer
