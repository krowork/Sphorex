// Tests of the parameter files of the viewer (no window or GPU required).
#include "parameter_file.hpp"
#include "test_framework.hpp"

#include <sstream>
#include <stdexcept>
#include <string>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

/// What the parameter is refused with; empty if it is taken.
std::string refusal(const std::string& lines) {
    ViewSettings settings;
    DisplayOptions display;
    std::istringstream in(lines);
    try {
        load_parameters(settings, display, in);
    } catch (const std::invalid_argument& e) {
        return e.what();
    }
    return {};
}

}  // namespace

TEST_CASE(parameter_file_keeps_the_planet_and_the_surface_camera) {
    ViewSettings settings;
    settings.config.tectonics.seed = 77;
    settings.depth = 5;
    DisplayOptions display;
    display.air = {.haze = 4.25, .twilight_deg = 14.0, .sunset = 0.3, .skylight = 1.7};
    display.surface_cloud_density = 9.5;
    std::stringstream file;
    save_parameters(settings, display, file);

    ViewSettings read;
    DisplayOptions shown;
    load_parameters(read, shown, file);
    CHECK(read.config.tectonics.seed == 77u && read.depth == 5);
    CHECK(shown.air.haze == 4.25 && shown.air.twilight_deg == 14.0);
    CHECK(shown.air.sunset == 0.3 && shown.air.skylight == 1.7);
    CHECK(shown.surface_cloud_density == 9.5);

    // The library reads it as well.
    std::stringstream again;
    save_parameters(settings, display, again);
    procgen::PlanetConfig config;
    procgen::load_parameters(config, again);
    CHECK(config.tectonics.seed == 77u);
}

TEST_CASE(parameter_files_without_the_viewers_keep_its_values) {
    ViewSettings settings;
    DisplayOptions display;
    display.air.haze = 1.0;
    std::istringstream in("seed = 5\n");
    load_parameters(settings, display, in);
    CHECK(settings.config.tectonics.seed == 5u && display.air.haze == 1.0);
    set_parameter(settings, display, "viewer.haze = 2");
    set_parameter(settings, display, "seed=6");
    CHECK(settings.config.tectonics.seed == 6u && display.air.haze == 2.0);
}

TEST_CASE(bad_viewer_parameters_are_refused) {
    CHECK(refusal("# only a comment\n\nviewer.haze = 2  # fine\n").empty());
    CHECK(refusal("seed = 1\nviewer.hazee = 2\n").starts_with("line 2: unknown parameter"));
    CHECK(refusal("viewer.haze = thick\n").starts_with("line 1: bad value"));
    CHECK(refusal("viewer.haze = nan\n").starts_with("line 1: bad value"));
    CHECK(refusal("viewer.twilight_deg = 0\n").starts_with("line 1: bad value"));
    CHECK(!refusal("viewer.haze\n").empty());
}

TEST_CASE(parameter_file_keeps_the_deep_planet) {
    ViewSettings settings;
    DisplayOptions display;
    DeepParams deep;
    deep.pixels = 9.5;
    deep.rivers_m3s = -1.0;
    deep.cache = "off";
    deep.edits = "/tmp/my edits";
    deep.depth = 47;
    deep.detail_gain = 0.45;
    deep.caves.entrance_threshold = -0.25;
    deep.river_step_m = 250.0;
    deep.lakes = false;
    deep.waters.meander_octaves = 3;
    deep.waters.shore_slope = 0.125;
    deep.view.water_sigma = 0.02;
    deep.view.air_m = 80'000.0;
    deep.heaps.children = 4;
    deep.heaps.tower_m = 6'500.0;
    std::stringstream file;
    save_parameters(settings, display, deep, file);
    CHECK(file.str().find("deep.rivers_m3s = off") != std::string::npos);
    CHECK(file.str().find("deep.rivers.lakes = false") != std::string::npos);

    DeepParams read;
    load_parameters(settings, display, read, file);
    CHECK(read.pixels == 9.5 && read.rivers_m3s < 0.0);
    CHECK(read.cache == "off" && read.edits == "/tmp/my edits" && read.depth == 47);
    CHECK(read.detail_gain == 0.45 && read.caves.entrance_threshold == -0.25);
    terrain::DeepTerrainParams terrain;
    read.apply_to(terrain);
    CHECK(terrain.detail_gain == 0.45 && terrain.caves.entrance_threshold == -0.25);
    const procgen::DeepRiverParams rivers = read.river_params();
    CHECK(rivers.min_discharge_m3s < 0.0 && rivers.step_m == 250.0 && !rivers.lakes);
    CHECK(rivers.shapes.meander_octaves == 3 && rivers.shapes.shore_slope == 0.125);
    CHECK(read.view.water_sigma == 0.02 && read.view.air_m == 80'000.0);
    CHECK(read.view.sky_scale_m == DeepView{}.sky_scale_m);
    CHECK(read.heaps.children == 4 && read.heaps.tower_m == 6'500.0 && read.heaps.sets == HeapParams{}.sets);

    // The library and the viewer without a deep planet skip them.
    std::stringstream again;
    save_parameters(settings, display, deep, again);
    procgen::PlanetConfig config;
    procgen::load_parameters(config, again);
    std::istringstream planet("deep.pixels = 3\n");
    load_parameters(settings, display, planet);
}

TEST_CASE(deep_parameters_default_to_the_terrains) {
    terrain::DeepTerrainParams terrain;
    DeepParams{}.apply_to(terrain);
    CHECK(terrain == terrain::DeepTerrainParams{});
    CHECK(DeepParams{}.river_params() == procgen::DeepRiverParams{});
}

TEST_CASE(bad_deep_parameters_are_refused) {
    CHECK(refusal("deep.cache =\ndeep.rivers_m3s = 0\n").empty());
    CHECK(refusal("deep.pixels = 0\n").starts_with("line 1: bad value"));
    CHECK(refusal("seed = 1\ndeep.depth = 45.5\n").starts_with("line 2: bad value"));
    CHECK(refusal("deep.pixels = off\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.caves.depthm = 3\n").starts_with("line 1: unknown parameter"));
    CHECK(refusal("deep.rivers.lakes = on\ndeep.waters.meander_octaves = 0\n").empty());
    CHECK(refusal("deep.rivers.lakes = maybe\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.waters.meander_gain = 1\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.waters.wall_slope = 0\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.view.water_sigma = 0\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.view.air_m = 1e8\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.heaps.sets = 0\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.heaps.children = 2.5\n").starts_with("line 1: bad value"));
    // One bad line changes nothing.
    ViewSettings settings;
    DisplayOptions display;
    DeepParams deep;
    std::istringstream in("deep.pixels = 9\ndeep.depth = 99\n");
    try {
        load_parameters(settings, display, deep, in);
    } catch (const std::invalid_argument&) {
    }
    CHECK(deep.pixels == 6.0);
}
