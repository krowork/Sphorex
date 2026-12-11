#include "parameter_file.hpp"

#include <array>
#include <charconv>
#include <cstdio>
#include <istream>
#include <iterator>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace sphorex::viewer {

namespace {

struct Entry {
    std::string_view name;
    double* value;
    double least, most;  ///< as the panel's sliders
    const char* description;
};

std::array<Entry, 5> table(DisplayOptions& d) {
    return {{
        {"viewer.haze", &d.air.haze, 0.0, 10.0, "surface camera: how soon what is far fades (0 = never)"},
        {"viewer.skylight", &d.air.skylight, 0.0, 3.0, "surface camera: light of the sky in the shadows"},
        {"viewer.sunset", &d.air.sunset, 0.0, 2.0, "surface camera: red glow as the star rises and sets"},
        {"viewer.twilight_deg", &d.air.twilight_deg, 1.0, 25.0,
         "surface camera: the sky is dark with the star this far under the horizon"},
        {"viewer.cloud_density", &d.surface_cloud_density, 1.0, 15.0,
         "surface camera: density of the clouds over that from orbit"},
    }};
}

std::string_view trim(std::string_view s) {
    constexpr const char* kSpaces = " \t\r";
    const auto first = s.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(kSpaces) - first + 1);
}

bool is_viewers(std::string_view assignment) { return trim(assignment).starts_with(procgen::kViewerPrefix); }

void set_viewer_parameter(DisplayOptions& display, std::string_view assignment) {
    const auto eq = assignment.find('=');
    if (eq == std::string_view::npos) {
        throw std::invalid_argument("expected name=value, got '" + std::string(assignment) + "'");
    }
    const std::string_view name = trim(assignment.substr(0, eq)), text = trim(assignment.substr(eq + 1));
    for (const Entry& e : table(display)) {
        if (name != e.name) continue;
        double value = 0.0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc{} || end != text.data() + text.size() || !(value >= e.least && value <= e.most)) {
            char range[64];
            std::snprintf(range, sizeof range, " (from %g to %g)", e.least, e.most);
            throw std::invalid_argument("bad value '" + std::string(text) + "' for " + std::string(name) + range);
        }
        *e.value = value;
        return;
    }
    throw std::invalid_argument("unknown parameter '" + std::string(name) + "'");
}

}  // namespace

void set_parameter(ViewSettings& settings, DisplayOptions& display, std::string_view assignment) {
    if (is_viewers(assignment)) {
        set_viewer_parameter(display, assignment);
        return;
    }
    procgen::PlanetConfig config = planet_config(settings);
    procgen::set_parameter(config, assignment);
    set_planet_config(settings, config);
}

void load_parameters(ViewSettings& settings, DisplayOptions& display, std::istream& in) {
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    std::istringstream planet(text), viewer(text);
    procgen::PlanetConfig config = planet_config(settings);
    procgen::load_parameters(config, planet);  // leaves out the viewer's
    DisplayOptions shown = display;
    std::string line;
    for (int number = 1; std::getline(viewer, line); ++number) {
        const std::string_view assignment = std::string_view(line).substr(0, line.find('#'));
        if (!is_viewers(assignment)) continue;
        try {
            set_viewer_parameter(shown, assignment);
        } catch (const std::invalid_argument& e) {
            throw std::invalid_argument("line " + std::to_string(number) + ": " + e.what());
        }
    }
    set_planet_config(settings, config);
    display = shown;
}

void save_parameters(const ViewSettings& settings, const DisplayOptions& display, std::ostream& out) {
    procgen::save_parameters(planet_config(settings), out);
    DisplayOptions copy = display;
    for (const Entry& e : table(copy)) {
        char value[64];
        std::snprintf(value, sizeof value, "%.10g", *e.value);
        out << e.name << " = " << value << "  # " << e.description << '\n';
    }
}

}  // namespace sphorex::viewer
