// Tests of the viewer's command line (no window or GPU required).
#include "options.hpp"
#include "parameter_file.hpp"
#include "restart_state.hpp"
#include "test_framework.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

Options parse(std::vector<std::string> words) {
    words.insert(words.begin(), "sphorex_viewer");
    std::vector<char*> argv;
    for (std::string& word : words) argv.push_back(word.data());
    argv.push_back(nullptr);
    return parse_args(static_cast<int>(words.size()), argv.data());
}

bool rejects(std::vector<std::string> words) {
    try {
        (void)parse(std::move(words));
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

}  // namespace

TEST_CASE(options_defaults) {
    const Options o = parse({});
    const ViewSettings defaults;
    CHECK(!o.settings.planet);
    CHECK(o.settings.depth == defaults.depth);
    CHECK(o.settings.num_shells == defaults.num_shells);
    CHECK(o.settings.config == defaults.config);
    CHECK(!o.camera);
    CHECK(o.ui);
    CHECK(o.screenshot.empty());
    CHECK(o.benchmark_frames == 0);
    CHECK(o.time_speed == TimeSpeed::kDefaultPosition);
}

TEST_CASE(options_grid) {
    const Options o = parse({"--depth", "5", "--shells", "7", "--constant-volume", "--rmin", "0.25", "--explode",
                             "0.5", "--shrink", "0.8", "--color", "3", "--cut", "y"});
    CHECK(o.settings.depth == 5);
    CHECK(o.settings.num_shells == 7);
    CHECK(o.settings.radial_mode == RadialMode::ConstantVolume);
    CHECK(o.settings.r_min == 0.25);
    CHECK(o.settings.explode == 0.5);
    CHECK(o.settings.shrink == 0.8);
    CHECK(static_cast<int>(o.settings.color_mode) == 3);
    CHECK(o.settings.cut == HemisphereCut::PositiveY);
    CHECK(parse({"--constant-volume", "--linear"}).settings.radial_mode == RadialMode::Linear);
    // Out of range: brought into it.
    CHECK(parse({"--shells", "0"}).settings.num_shells == 1);
    CHECK(static_cast<int>(parse({"--color", "99"}).settings.color_mode) == kColorModeCount - 1);
}

TEST_CASE(options_planet_defaults_come_first) {
    ViewSettings planet;
    planet.planet = true;
    apply_planet_grid_defaults(planet);
    const Options o = parse({"--planet"});
    CHECK(o.settings.planet);
    CHECK(o.settings.depth == planet.depth);
    CHECK(o.settings.num_shells == planet.num_shells);
    // Grid options win, before or after it.
    CHECK(parse({"--depth", "4", "--planet"}).settings.depth == 4);
    CHECK(parse({"--planet", "--depth", "4"}).settings.depth == 4);
}

TEST_CASE(options_planet) {
    const Options o = parse({"--planet", "--seed", "123456789012", "--plates", "9", "--continental", "0.4",
                             "--equalization", "0.3", "--elev-min", "-6", "--elev-max", "7", "--ice-age", "12"});
    const procgen::PlanetConfig& c = o.settings.config;
    CHECK(c.tectonics.seed == 123456789012ULL);
    CHECK(c.tectonics.plate_count == 9);
    CHECK(c.tectonics.continental_fraction == 0.4);
    CHECK(c.voxels.equalization == 0.3);
    CHECK(c.voxels.min_elevation_km == -6.0);
    CHECK(c.voxels.max_elevation_km == 7.0);
    CHECK(!c.voxels.fit_elevation_range);
    CHECK(o.settings.glacial_kyr == 12.0);
    CHECK(parse({"--ocean", "0.6"}).settings.config.sea == terrain::SeaLevel::ocean_fraction(0.6));
    CHECK(parse({"--sea-level", "-0.5"}).settings.config.sea == terrain::SeaLevel::at_elevation(-0.5));
    CHECK(parse({"--set", "plate_count=11"}).settings.config.tectonics.plate_count == 11);
}

TEST_CASE(options_of_the_deep_planet) {
    CHECK(!parse({}).deep);
    const Options o = parse({"--deep-edits", "dir", "--deep-pixels", "100", "--deep-height", "30"});
    CHECK(o.deep);
    CHECK(o.deep_params.edits == "dir");
    CHECK(o.deep_params.pixels == 64.0);
    CHECK(o.deep_params.height_m == 30.0);
    CHECK(parse({"--deep"}).deep);
    CHECK(!parse({"--deep"}).deep_orbit);
    CHECK(parse({"--deep-orbit"}).deep && parse({"--deep-orbit"}).deep_orbit);
    CHECK(parse({"--deep"}).deep_params.pixels == 6.0);
    CHECK(parse({"--deep"}).deep_params.rivers_m3s == 100.0);
    CHECK(parse({"--deep-rivers", "500"}).deep && parse({"--deep-rivers", "500"}).deep_params.rivers_m3s == 500.0);
    CHECK(parse({"--deep-rivers", "off"}).deep_params.rivers_m3s < 0.0);
    CHECK(parse({"--deep"}).deep_params.cache.empty());
    CHECK(parse({"--deep-cache", "off"}).deep && parse({"--deep-cache", "off"}).deep_params.cache == "off");
    // On the planet's grid, as --planet, whose sea it takes.
    CHECK(parse({"--deep"}).settings.planet);
    CHECK(parse({"--deep"}).settings.depth == 7);
    CHECK(parse({"--deep", "--depth", "9"}).settings.depth == 9);
}

TEST_CASE(deep_parameters_from_a_file_and_by_name) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "sphorex_options_test_deep.params";
    {
        std::ofstream file(path);
        file << "seed = 9\ndeep.pixels = 12\ndeep.caves.depth_m = 0\ndeep.rivers_m3s = off\n";
    }
    // The file's, then the options' after it.
    const Options o = parse({"--deep", "--params", path.string(), "--deep-pixels", "3", "--set", "deep.depth=44"});
    CHECK(o.settings.config.tectonics.seed == 9u);
    CHECK(o.deep_params.pixels == 3.0);
    CHECK(o.deep_params.caves.depth_m == 0.0);
    CHECK(o.deep_params.rivers_m3s < 0.0);
    CHECK(o.deep_params.depth == 44);
    CHECK(rejects({"--set", "deep.depth=60"}));
    CHECK(rejects({"--set", "deep.no_such=1"}));
    // The heaps' numbers that only make sense together, once all are read.
    CHECK(!rejects({"--set", "deep.heaps.growing=0.8", "--set", "deep.heaps.dissolving=0.9"}));
    CHECK(rejects({"--set", "deep.heaps.growing=0.8"}));
    std::filesystem::remove(path);
}

TEST_CASE(the_example_of_a_deep_planet_has_every_parameter_at_its_default) {
    // examples/deep.params is what --deep --print-params writes, under its
    // comments: written again if a parameter is added or changed.
    std::ifstream file(std::string(SPHOREX_EXAMPLES) + "/deep.params");
    CHECK(file.good());
    std::string text{std::istreambuf_iterator<char>(file), {}};
    while (text.starts_with('#')) text.erase(0, text.find('\n') + 1);
    const Options o = parse({"--deep"});
    std::ostringstream printed;
    save_parameters(o.settings, o.display, o.deep_params, printed);
    CHECK(text == printed.str());
    // And it loads.
    const std::string path = std::string(SPHOREX_EXAMPLES) + "/deep.params";
    CHECK(!rejects({"--deep", "--params", path}));
}

TEST_CASE(options_view_and_time) {
    const Options o = parse({"--no-water", "--edges", "--no-poles", "--no-ui", "--surface", "--zoom", "4",
                             "--follow-moon", "--view", "1.5", "0.2", "5", "--time", "100.5", "--time-speed", "20",
                             "--daily-mean", "--camera-light", "--no-clouds", "--constellations", "--no-rain",
                             "--no-rivers", "--benchmark", "50", "--screenshot", "shot.png", "--print-params"});
    CHECK(!o.settings.show_water);
    CHECK(o.display.edges);
    CHECK(!o.display.poles);
    CHECK(!o.ui);
    CHECK(o.surface);
    CHECK(o.surface_zoom == 4.0);
    CHECK(o.follow_moon);
    CHECK(o.camera && o.camera->yaw == 1.5f && o.camera->pitch == 0.2f && o.camera->distance == 5.0f);
    CHECK(o.time_days == 100.5);
    CHECK(o.time_speed == 20.0);
    CHECK(o.display.daily_mean);
    CHECK(!o.display.star_light);
    CHECK(!o.display.clouds);
    CHECK(o.display.constellations);
    CHECK(!o.display.rain);
    CHECK(!o.settings.show_rivers);
    CHECK(o.benchmark_frames == 50);
    CHECK(o.screenshot == "shot.png");
    CHECK(o.print_params);
    CHECK(!parse({"--edges", "--no-edges"}).display.edges);
    CHECK(!parse({"--no-axes"}).display.poles);
    // Out of range: brought into it.
    CHECK(parse({"--zoom", "0.5"}).surface_zoom == 1.0);
    const Options standing = parse({"--stand", "-30", "120.5", "--look", "90", "-10"});
    CHECK(standing.surface);  // --stand starts on the surface
    CHECK(standing.stand_deg && (*standing.stand_deg)[0] == -30.0 && (*standing.stand_deg)[1] == 120.5);
    CHECK(standing.look_deg && (*standing.look_deg)[0] == 90.0 && (*standing.look_deg)[1] == -10.0);
    CHECK((*parse({"--stand", "95", "0"}).stand_deg)[0] == 90.0);
    CHECK((*parse({"--look", "0", "100"}).look_deg)[1] == 89.0);
    CHECK(!parse({}).stand_deg && !parse({}).look_deg);
    CHECK(parse({"--time-speed", "1000"}).time_speed == TimeSpeed::kMaxPosition);
    CHECK(parse({"--benchmark", "0"}).benchmark_frames == 1);
}

TEST_CASE(options_unknown_argument_is_ignored) {
    CHECK(parse({"--no-such-option", "--depth", "4"}).settings.depth == 4);
}

TEST_CASE(options_bad_files) {
    CHECK(rejects({"--set", "no_such_parameter=1"}));
    CHECK(rejects({"--params", "/no/such/file.params"}));
    CHECK(rejects({"--restore", "/no/such/file.restart"}));
}

TEST_CASE(options_restore) {
    RestartState state;
    state.settings.planet = true;
    state.settings.depth = 6;
    state.display.edges = true;
    state.camera = {1.25f, -0.5f, 2.5f};
    state.time_days = 42.5;
    state.time_speed = 30.0;
    state.follow_moon = true;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "sphorex_options_test.restart";
    {
        std::ofstream out(file);
        save_restart_state(state, out);
    }
    const Options o = parse({"--restore", file.string()});
    CHECK(!std::filesystem::exists(file));  // read once
    CHECK(o.settings.planet && o.settings.depth == 6);
    CHECK(o.display.edges);
    CHECK(o.camera && o.camera->yaw == 1.25f && o.camera->pitch == -0.5f && o.camera->distance == 2.5f);
    CHECK(o.time_days == 42.5);
    CHECK(o.time_speed == 30.0);
    CHECK(o.follow_moon);
}

TEST_CASE(options_bad_numbers) {
    CHECK(rejects({"--depth", "abc"}));
    CHECK(rejects({"--depth", "5x"}));
    CHECK(rejects({"--depth", "4.5"}));
    CHECK(rejects({"--rmin", ""}));
    CHECK(rejects({"--seed", "-3"}));
    CHECK(rejects({"--plates", "many"}));
    CHECK(rejects({"--ocean", "half"}));
    CHECK(rejects({"--view", "1", "x", "3"}));
    CHECK(rejects({"--time-speed", "fast"}));
    CHECK(rejects({"--cut", "w"}));
    CHECK(parse({"--cut", "x", "--cut", "none"}).settings.cut == HemisphereCut::None);
}

TEST_CASE(options_missing_values) {
    CHECK(rejects({"--depth"}));
    CHECK(rejects({"--view", "1", "2"}));
    CHECK(rejects({"--screenshot"}));
    CHECK(!rejects({"--surface"}));  // takes none
    CHECK(rejects({"--stand", "10"}));
    CHECK(rejects({"--look", "north", "0"}));
}

TEST_CASE(options_errors_name_the_option) {
    try {
        (void)parse({"--depth", "4", "--plates", "many"});
        CHECK(false);
    } catch (const std::invalid_argument& e) {
        CHECK(std::string(e.what()).starts_with("--plates: "));
    }
}
