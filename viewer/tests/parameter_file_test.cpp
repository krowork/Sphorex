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
