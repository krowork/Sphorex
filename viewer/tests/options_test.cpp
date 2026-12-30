// Tests of the viewer's command line (no window or GPU required).
#include "scene/options.hpp"
#include "scene/parameter_file.hpp"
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
    CHECK(o.planet == procgen::PlanetConfig{});
    CHECK(o.planet.columns.depth == 8);
    CHECK(o.clouds && o.rain);
    CHECK(o.ui && !o.hud);
    CHECK(parse({"--hud"}).hud);
    CHECK(o.screenshot.empty());
    CHECK(o.benchmark_frames == 0 && o.deep_turns == 0 && o.fly_speed == 0.0);
    CHECK(!o.deep_orbit && o.deep_iso_m == 0.0);
    CHECK(!o.time_set);
    CHECK(!o.stand_deg && !o.look_deg);
    CHECK(o.deep_params.pixels == 6.0);
    CHECK(o.deep_params.ground.rivers.min_discharge_m3s == 10.0);
    CHECK(o.deep_params.cache.empty());
}

TEST_CASE(options_planet) {
    const Options o = parse({"--seed", "123456789012", "--plates", "9", "--continental", "0.4", "--elev-min", "-6", "--elev-max", "7"});
    const procgen::PlanetConfig& c = o.planet;
    CHECK(c.tectonics.seed == 123456789012ULL);
    CHECK(c.tectonics.plate_count == 9);
    CHECK(c.tectonics.continental_fraction == 0.4);
    CHECK(c.columns.min_elevation_km == -6.0);
    CHECK(c.columns.max_elevation_km == 7.0);
    CHECK(!c.columns.fit_elevation_range);
    CHECK(parse({"--ocean", "0.6"}).planet.sea == terrain::SeaLevel::ocean_fraction(0.6));
    CHECK(parse({"--sea-level", "-0.5"}).planet.sea == terrain::SeaLevel::at_elevation(-0.5));
    CHECK(parse({"--set", "plate_count=11"}).planet.tectonics.plate_count == 11);
    CHECK(parse({"--set", "grid.depth=9"}).planet.columns.depth == 9);
}

TEST_CASE(options_of_the_deep_planet) {
    const Options o = parse({"--deep-edits", "dir", "--deep-pixels", "100", "--deep-height", "30"});
    CHECK(o.deep_params.edits == "dir");
    CHECK(o.deep_params.pixels == 64.0);
    CHECK(o.deep_params.height_m == 30.0);
    CHECK(parse({"--deep-orbit"}).deep_orbit);
    CHECK(parse({"--deep-iso", "800"}).deep_iso_m == 800.0);
    CHECK(parse({"--deep-rivers", "500"}).deep_params.ground.rivers.min_discharge_m3s == 500.0);
    CHECK(parse({"--deep-rivers", "off"}).deep_params.ground.rivers.min_discharge_m3s < 0.0);
    CHECK(parse({"--deep-cache", "off"}).deep_params.cache == "off");
    CHECK(parse({}).deep_params.view.theme == "four_seasons");
    CHECK(parse({"--theme", "default"}).deep_params.view.theme == "default");
    CHECK(parse({"--theme", "autumn"}).deep_params.view.theme == "autumn");
    CHECK(parse({"--deep-turns", "0"}).deep_turns == 1);
    const Options fly = parse({"--deep-fly", "150", "60"});
    CHECK(fly.fly_speed == 150.0 && fly.fly_fps == 60);
    CHECK(parse({"--deep-fly", "0", "-1"}).fly_speed == 1.0 && parse({"--deep-fly", "0", "-1"}).fly_fps == 0);
}

TEST_CASE(deep_parameters_from_a_file_and_by_name) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "sphorex_options_test_deep.params";
    {
        std::ofstream file(path);
        file << "seed = 9\ndeep.pixels = 12\ndeep.caves.depth_m = 0\ndeep.rivers_m3s = off\n";
    }
    // The file's, then the options' after it.
    const Options o = parse({"--params", path.string(), "--deep-pixels", "3", "--set", "deep.depth=44"});
    CHECK(o.planet.tectonics.seed == 9u);
    CHECK(o.deep_params.pixels == 3.0);
    CHECK(o.deep_params.ground.caves.depth_m == 0.0);
    CHECK(o.deep_params.ground.rivers.min_discharge_m3s < 0.0);
    CHECK(o.deep_params.ground.depth == 44);
    CHECK(rejects({"--set", "deep.depth=60"}));
    CHECK(rejects({"--set", "deep.no_such=1"}));
    // The heaps' numbers that only make sense together, once all are read.
    CHECK(!rejects({"--set", "deep.heaps.growing=0.8", "--set", "deep.heaps.dissolving=0.9"}));
    CHECK(rejects({"--set", "deep.heaps.growing=0.8"}));
    std::filesystem::remove(path);
}

TEST_CASE(the_example_of_a_deep_planet_has_every_parameter_at_its_default) {
    // examples/deep.params is what --print-params writes, under its
    // comments: written again if a parameter is added or changed.
    std::ifstream file(std::string(SPHOREX_EXAMPLES) + "/deep.params");
    CHECK(file.good());
    std::string text{std::istreambuf_iterator<char>(file), {}};
    while (text.starts_with('#')) text.erase(0, text.find('\n') + 1);
    const Options o = parse({});
    std::ostringstream printed;
    save_parameters(o.planet, o.deep_params, printed);
    CHECK(text == printed.str());
    // And it loads.
    const std::string path = std::string(SPHOREX_EXAMPLES) + "/deep.params";
    CHECK(!rejects({"--params", path}));
}

TEST_CASE(options_view_and_time) {
    const Options o = parse({"--no-ui", "--zoom", "4", "--time", "100.5", "--no-clouds", "--no-rain", "--benchmark",
                             "50", "--screenshot", "shot.png", "--print-params"});
    CHECK(!o.ui);
    CHECK(o.surface_zoom == 4.0);
    CHECK(o.time_days == 100.5 && o.time_set);
    CHECK(!o.clouds);
    CHECK(!o.rain);
    CHECK(o.benchmark_frames == 50);
    CHECK(o.screenshot == "shot.png");
    CHECK(o.print_params);
    // Out of range: brought into it.
    CHECK(parse({"--zoom", "0.5"}).surface_zoom == 1.0);
    const Options standing = parse({"--stand", "-30", "120.5", "--look", "90", "-10"});
    CHECK(standing.stand_deg && (*standing.stand_deg)[0] == -30.0 && (*standing.stand_deg)[1] == 120.5);
    CHECK(standing.look_deg && (*standing.look_deg)[0] == 90.0 && (*standing.look_deg)[1] == -10.0);
    CHECK((*parse({"--stand", "95", "0"}).stand_deg)[0] == 90.0);
    CHECK((*parse({"--look", "0", "100"}).look_deg)[1] == 89.0);
    CHECK(parse({"--benchmark", "0"}).benchmark_frames == 1);
}

TEST_CASE(options_help) {
    CHECK(!parse({}).help && parse({"--help"}).help);
    CHECK(parse({"--help", "--plates", "many"}).help);  // the rest is not read
    const std::string text = help_text();
    CHECK(text.find("  --stand lat lon ") != std::string::npos);
    CHECK(text.find("  --help ") != std::string::npos);
    // It reads well in any terminal: ASCII, in 80 columns.
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        CHECK(line.size() <= 80);
        for (const char c : line) CHECK(c >= ' ' && c <= '~');
    }
}

TEST_CASE(options_unknown_argument_is_ignored) {
    CHECK(parse({"--no-such-option", "--plates", "4"}).planet.tectonics.plate_count == 4);
}

TEST_CASE(options_bad_files) {
    CHECK(rejects({"--set", "no_such_parameter=1"}));
    CHECK(rejects({"--params", "/no/such/file.params"}));
}

TEST_CASE(options_bad_numbers) {
    CHECK(rejects({"--seed", "-3"}));
    CHECK(rejects({"--plates", "many"}));
    CHECK(rejects({"--ocean", "half"}));
    CHECK(rejects({"--deep-pixels", "5x"}));
    CHECK(rejects({"--benchmark", "4.5"}));
    CHECK(rejects({"--time", ""}));
}

TEST_CASE(options_missing_values) {
    CHECK(rejects({"--seed"}));
    CHECK(rejects({"--screenshot"}));
    CHECK(!rejects({"--deep-orbit"}));  // takes none
    CHECK(rejects({"--stand", "10"}));
    CHECK(rejects({"--look", "north", "0"}));
}

TEST_CASE(options_errors_name_the_option) {
    try {
        (void)parse({"--seed", "4", "--plates", "many"});
        CHECK(false);
    } catch (const std::invalid_argument& e) {
        CHECK(std::string(e.what()).starts_with("--plates: "));
    }
}

TEST_CASE(options_samples) {
    CHECK(parse({}).samples.empty());
    CHECK(parse({"--samples", "here"}).samples == "here");
    // On ground of their own.
    CHECK(parse({"--samples", "here"}).deep_params.ground.cover == 0.0 && parse({}).deep_params.ground.cover == 1.0);
    CHECK(parse({"--samples", "cold-desert"}).samples == "cold-desert");
    CHECK(rejects({"--samples", "sea"}));
}

TEST_CASE(options_maps_and_records) {
    CHECK(parse({}).map == ClimateLayer::None && parse({}).record_frames == 0);
    CHECK(parse({"--map", "currents"}).map == ClimateLayer::Currents);
    CHECK(parse({"--map", "off"}).map == ClimateLayer::None);
    CHECK(rejects({"--map", "pressure"}));
    const Options o = parse({"--record", "24", "frames", "--record-hours", "1", "--record-walk", "0.8",
                             "--record-turn", "-0.5", "--record-spin", "15"});
    CHECK(o.record_frames == 24 && o.record_dir == "frames");
    CHECK(o.record_hours == 1.0 && o.record_walk_m == 0.8 && o.record_turn_deg == -0.5 && o.record_spin_deg == 15.0);
    CHECK(parse({"--record", "0", "x"}).record_frames == 1);
    CHECK(parse({"--record-walk", "-2"}).record_walk_m == 0.0);
    CHECK(parse({}).record_land_s == 0.0 && parse({"--record-land", "0.05"}).record_land_s == 0.05);
    CHECK(parse({"--record-land", "-1"}).record_land_s == 0.0);
    CHECK(parse({}).record_digs == 0 && parse({"--record-dig", "2"}).record_digs == 2);
    CHECK(parse({"--record-dig", "-1"}).record_digs == 0);
    CHECK(parse({}).record_blast_kg == 0.0 && parse({"--record-blast", "50"}).record_blast_kg == 50.0);
    CHECK(parse({}).record_fall_s == 0.0 && parse({"--record-fall", "0.05"}).record_fall_s == 0.05);
    CHECK(rejects({"--record", "10"}));
}
