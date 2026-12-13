#include "restart_state.hpp"

#include "parameter_file.hpp"

#include <cstdio>
#include <cstdlib>
#include <istream>
#include <map>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace sphorex::viewer {

namespace {

constexpr std::string_view kPrefix = "restart.";

/// Every field of the state that the parameter file leaves out, as a number:
/// `visit(name, field)` for each.
template <typename State, typename Visit>
void for_each_field(State& s, Visit&& visit) {
    auto& v = s.settings;
    auto& d = s.display;
    visit("planet", v.planet);
    visit("depth", v.depth);
    visit("num_shells", v.num_shells);
    visit("radial_mode", v.radial_mode);
    visit("radius", v.radius);
    visit("r_min", v.r_min);
    visit("tessellation", v.tessellation);
    visit("explode", v.explode);
    visit("shrink", v.shrink);
    visit("octant_mask", v.octant_mask);
    visit("cut", v.cut);
    visit("shell_filter", v.shell_filter);
    visit("color_mode", v.color_mode);
    visit("show_water", v.show_water);
    visit("show_rivers", v.show_rivers);
    visit("glacial_kyr", v.glacial_kyr);
    visit("edges", d.edges);
    visit("faces", d.faces);
    visit("poles", d.poles);
    visit("clouds", d.clouds);
    visit("rain", d.rain);
    visit("star_light", d.star_light);
    visit("daily_mean", d.daily_mean);
    visit("constellations", d.constellations);
    visit("music", d.music);
    visit("camera.yaw", s.camera.yaw);
    visit("camera.pitch", s.camera.pitch);
    visit("camera.distance", s.camera.distance);
    visit("time_days", s.time_days);
    visit("time_speed", s.time_speed);
    visit("follow_moon", s.follow_moon);
}

std::string trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    const auto last = s.find_last_not_of(" \t\r");
    return std::string(s.substr(first, last - first + 1));
}

}  // namespace

void save_restart_state(const RestartState& state, std::ostream& out) {
    save_parameters(state.settings, state.display, out);
    for_each_field(state, [&out](const char* name, const auto& field) {
        double number = 0.0;
        if constexpr (std::is_enum_v<std::remove_cvref_t<decltype(field)>>) number = static_cast<int>(field);
        else number = static_cast<double>(field);
        char value[64];
        std::snprintf(value, sizeof value, "%.17g", number);
        out << kPrefix << name << " = " << value << '\n';
    });
}

RestartState load_restart_state(std::istream& in) {
    std::ostringstream parameters;
    std::map<std::string, double, std::less<>> values;
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        if (line.rfind(kPrefix, 0) != 0) {
            parameters << line << '\n';
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string::npos) throw std::invalid_argument("line " + std::to_string(number) + ": no '='");
        const std::string text = trim(std::string_view(line).substr(equals + 1));
        char* end = nullptr;
        const double value = std::strtod(text.c_str(), &end);
        if (text.empty() || *end != '\0')
            throw std::invalid_argument("line " + std::to_string(number) + ": bad value '" + text + "'");
        values[trim(std::string_view(line).substr(kPrefix.size(), equals - kPrefix.size()))] = value;
    }
    // The planet first: the fields after it override the grid it brings.
    RestartState state;
    std::istringstream text(parameters.str());
    load_parameters(state.settings, state.display, text);
    for_each_field(state, [&values](const char* name, auto& field) {
        const auto it = values.find(std::string_view(name));
        if (it == values.end()) return;
        using Field = std::remove_cvref_t<decltype(field)>;
        if constexpr (std::is_enum_v<Field>) field = static_cast<Field>(static_cast<int>(it->second));
        else field = static_cast<Field>(it->second);
        values.erase(it);
    });
    if (!values.empty()) throw std::invalid_argument("unknown '" + std::string(kPrefix) + values.begin()->first + "'");
    return state;
}

}  // namespace sphorex::viewer
