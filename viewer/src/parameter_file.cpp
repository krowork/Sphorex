#include "parameter_file.hpp"

#include <sphorex/ball_layout.hpp>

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
#include <utility>
#include <variant>

namespace sphorex::viewer {

namespace {

/// A parameter of a deep planet: a number in a range, a whole number, a
/// switch (true or false, as the planet's) or a folder; `off` also takes
/// "off", for any number under 0.
struct DeepEntry {
    std::string_view name;
    std::variant<double*, int*, bool*, std::string*> value;
    double least, most;
    const char* description;
    bool off = false;
};

std::array<DeepEntry, 83> deep_table(DeepParams& p) {
    terrain::DeepCaveParams& c = p.caves;
    terrain::DeepWaterParams& w = p.waters;
    DeepView& v = p.view;
    HeapParams& h = p.heaps;
    return {{
        {"deep.pixels", &p.pixels, 1.0, 64.0, "its cells look at most this large (px; --deep-pixels)"},
        {"deep.height_m", &p.height_m, 0.5, 1e7, "the eye starts this high over the ground (m; --deep-height)"},
        {"deep.rivers_m3s", &p.rivers_m3s, 0.0, 1e7,
         "its rivers carry this much at least (m3/s), off for none (--deep-rivers)", true},
        {"deep.cache", &p.cache, 0.0, 0.0, "folder where its valleys and rivers are kept, empty for the user's, off for none"},
        {"deep.edits", &p.edits, 0.0, 0.0, "folder where its edits are kept, empty for none (--deep-edits)"},
        {"deep.max_fps", &p.max_fps, 0.0, 1'000.0, "frames a second at most, 0 for as many as the screen shows"},
        {"deep.depth", &p.depth, 40.0, kMaxDeepDepth, "depth of its ball: 45 gives the Earth cells of 0.9 m"},
        {"deep.sky_m", &p.sky_m, 2'000.0, 100'000.0, "air over the sea level (m); the clouds are within it"},
        {"deep.cloud_pixels", &p.cloud_pixels, 1.0, 256.0, "the clouds' cells look at most this large (px)"},
        {"deep.heaps.epoch_hours", &h.epoch_hours, 0.1, 24.0, "a heap rises and lives within an epoch this long (h)"},
        {"deep.heaps.sets", &h.sets, 1.0, 8.0, "sets of thermals whose epochs are a share of one apart"},
        {"deep.heaps.shortest_life", &h.shortest_life, 0.05, 1.0, "a heap lives this share of its epoch at least"},
        {"deep.heaps.longest_life", &h.longest_life, 0.05, 1.0, "and at most"},
        {"deep.heaps.finest_spacing_m", &h.finest_spacing_m, 50.0, 10'000.0,
         "spacing of the thermals of the finest grid (m)"},
        {"deep.heaps.grids", &h.grids, 1.0, 30.0, "grids of thermals, each half an octave coarser"},
        {"deep.heaps.spacing_per_depth", &h.spacing_per_depth, 0.1, 5.0,
         "a place's thermals are this many times as far apart as its clouds are deep"},
        {"deep.heaps.spacing_per_cell", &h.spacing_per_cell, 0.0, 32.0,
         "or as many cells of the clouds, at least: seen from far, fewer and wider"},
        {"deep.heaps.most_cover", &h.most_cover, 0.05, 0.99, "the heaps cover at most this share of the sky"},
        {"deep.heaps.radius_per_depth", &h.radius_per_depth, 0.1, 3.0, "a heap's radius over its depth"},
        {"deep.heaps.most_stacked", &h.most_stacked, 1.0, 20.0, "bubbles stacked in a heap at most"},
        {"deep.heaps.lean_most", &h.lean_most, 0.0, 2.0, "a stack leans at most this much across per metre up"},
        {"deep.heaps.children", &h.children, 0.0, 40.0, "bubbles bulging from each of a stack's"},
        {"deep.heaps.grandchildren", &h.grandchildren, 0.0, 40.0, "and from each of theirs"},
        {"deep.heaps.growing", &h.growing, 0.01, 0.99, "a heap grows in this share of its life"},
        {"deep.heaps.dissolving", &h.dissolving, 0.01, 0.99, "and dissolves from this share of it on"},
        {"deep.heaps.base_spread_m", &h.base_spread_m, 0.0, 2'000.0,
         "the bases of a place's heaps are this much higher or lower (m)"},
        {"deep.heaps.rain_depth", &h.rain_depth, 0.0, 1.0,
         "heaps rain at least this share as deep as the deepest of their place"},
        {"deep.heaps.raining_m", &h.raining_m, 0.0, 20'000.0, "and at least this deep (m)"},
        {"deep.heaps.rain_width", &h.rain_width, 0.0, 3.0, "their rain is this share of their radius wide"},
        {"deep.heaps.tower_m", &h.tower_m, 0.0, 20'000.0, "heaps this deep are cumulonimbus, where the place's are (m)"},
        {"deep.terrain.tectonic_spacing_km", &p.tectonic_spacing_km, 1.0, 1'000.0,
         "spacing of the samples of the plates' relief (km)"},
        {"deep.terrain.detail_wavelength_m", &p.detail_wavelength_m, 10.0, 1e6, "longest wave of the detail (m)"},
        {"deep.terrain.detail_amplitude_m", &p.detail_amplitude_m, 0.0, 10'000.0, "amplitude of that wave (m)"},
        {"deep.terrain.detail_gain", &p.detail_gain, 0.0, 1.0,
         "amplitude of each octave of the detail over the one before"},
        {"deep.cover", &p.cover, 0.0, 3.0,
         "trees, bushes and stones over the ground, this many times as many as by its biomes (0: none)"},
        {"deep.mountains.uplift_km", &p.mountains.uplift_km, 0.01, 20.0,
         "where convergent plates rise this much (km) or more, the ground is all mountain"},
        {"deep.mountains.amplitude", &p.mountains.amplitude, 0.0, 20.0,
         "the detail is this many times as high in the mountains (1: no higher)"},
        {"deep.mountains.gain", &p.mountains.gain, 0.0, 0.95,
         "amplitude of each octave of the mountains' detail over the one before (higher: steeper)"},
        {"deep.mountains.fine_wavelength_m", &p.mountains.fine_wavelength_m, 1.0, 1e6,
         "the mountains' octaves shorter than this (m) fall by fine_gain instead"},
        {"deep.mountains.fine_gain", &p.mountains.fine_gain, 0.0, 0.95,
         "amplitude of each of those octaves over the one before (under 0.5: smoother under the feet)"},
        {"deep.mountains.ridges", &p.mountains.ridges, 0.0, 1.0,
         "share of the mountains' detail that is ridged, in sharp crests (0: none)"},
        {"deep.regions.wavelength_km", &p.regions.wavelength_km, 10.0, 100'000.0,
         "longest wave of the field that makes plains, hills and old massifs out of the mountains (km)"},
        {"deep.regions.plains", &p.regions.plains, 0.001, 1.0,
         "the detail is this many times as high in the plains (1: no plains)"},
        {"deep.regions.massifs", &p.regions.massifs, 0.0, 1.0,
         "an old massif is this much of a mountain (0: no massifs)"},
        {"deep.valleys.carved", &p.carved, 0.0, 0.0,
         "water cuts valleys in the ground, with gullies down their sides (true or false)"},
        {"deep.valleys.spacing_km", &p.valleys.spacing_km, 1.5, 20.0,
         "it runs over nodes this far apart (km): closer makes smaller valleys, but takes longer and more memory"},
        {"deep.valleys.cut", &p.valleys.cut, 0.0, 10.0, "how deep it cuts (0: it only fills the hollows)"},
        {"deep.valleys.gullies", &p.valleys.gullies, 0.0, 0.2, "depth of a gully over its width (0: no gullies)"},
        {"deep.valleys.rough", &p.valleys.rough, 0.0, 1.0,
         "the mountains' short waves are this many times as high over the gullies"},
        {"deep.caves.depth_m", &c.depth_m, 0.0, 1'000.0, "caves at most this deep under the ground (m; 0: none)"},
        {"deep.caves.wavelength_m", &c.wavelength_m, 4.0, 10'000.0,
         "wavelength of the fields whose zeros the tunnels follow (m)"},
        {"deep.caves.radius", &c.radius, 0.0, 0.5, "width of a tunnel, in those wavelengths"},
        {"deep.caves.chambers", &c.chambers, 1.0, 10.0, "how much wider the chambers are"},
        {"deep.caves.region_wavelength_m", &c.region_wavelength_m, 10.0, 1e6,
         "wavelength of the field of the regions with caves (m)"},
        {"deep.caves.region_threshold", &c.region_threshold, -1.0, 1.0,
         "caves where that field is over this (-1: everywhere, 1: nowhere)"},
        {"deep.caves.roof_m", &c.roof_m, 0.0, 1'000.0, "rock over a tunnel at least this thick, but at the entrances (m)"},
        {"deep.caves.entrance_wavelength_m", &c.entrance_wavelength_m, 10.0, 1e6,
         "wavelength of the field of the entrances (m)"},
        {"deep.caves.entrance_threshold", &c.entrance_threshold, -1.0, 1.0,
         "entrances where that field is over this (-1: everywhere, 1: nowhere)"},
        {"deep.rivers.width_coefficient", &p.river_width_coefficient, 0.1, 100.0,
         "a river is this many times the root of its discharge wide (m)"},
        {"deep.rivers.depth_coefficient", &p.river_depth_coefficient, 0.01, 10.0,
         "and this many times its discharge to the 0.4 deep (m)"},
        {"deep.rivers.cell_km", &p.river_cell_km, 1.0, 50.0,
         "they run over the ground in cells about this large (km): finer follows smaller valleys, but takes longer"},
        {"deep.rivers.step_m", &p.river_step_m, 10.0, 10'000.0, "spacing of the levels along a river (m)"},
        {"deep.rivers.lakes", &p.lakes, 0.0, 0.0, "lakes too (true or false)"},
        {"deep.waters.meander_wavelength_m", &w.meander_wavelength_m, 100.0, 1e6,
         "longest wave of the meanders (m); with their amplitude, they must not fold the ground"},
        {"deep.waters.meander_m", &w.meander_m, 0.0, 100'000.0, "amplitude of that wave (m; 0: no meanders)"},
        {"deep.waters.meander_octaves", &w.meander_octaves, 0.0, 16.0, "octaves of the meanders, each half as long"},
        {"deep.waters.meander_gain", &w.meander_gain, 0.0, 0.95,
         "amplitude of each octave of the meanders over the one before"},
        {"deep.waters.valley_m", &w.valley_m, 0.0, 100'000.0,
         "a valley's walls reach this far past the banks, and as far again as the river is wide (m)"},
        {"deep.waters.wall_slope", &w.wall_slope, 0.01, 10.0, "they rise at this slope from the floodplain's edge"},
        {"deep.waters.floodplain_widths", &w.floodplain_widths, 0.0, 100.0,
         "a gently falling river's flat floodplain reaches this many of its widths past its banks"},
        {"deep.waters.floodplain_slope", &w.floodplain_slope, 1e-5, 1.0,
         "it is half as wide where the river falls this much (m/m), and a gorge where it falls steeply"},
        {"deep.waters.meander_widths", &w.meander_widths, 0.0, 10.0,
         "a gently falling river winds this many of its widths to the sides (0: not at all)"},
        {"deep.waters.levee_m", &w.levee_m, 0.0, 1'000.0, "ground under a river is raised to hold it this far out (m)"},
        {"deep.waters.shore_m", &w.shore_m, 0.0, 100'000.0, "and under a lake, to a shore at most this far out (m)"},
        {"deep.waters.shore_slope", &w.shore_slope, 0.001, 10.0, "which drops at this slope"},
        {"deep.view.water_sigma", &v.water_sigma, 0.001, 1.0,
         "the water takes this much of the light per metre (1/m; 0.06: the bottom gone some 50 m down)"},
        {"deep.view.fresh_sigma", &v.fresh_sigma, 0.001, 5.0,
         "and that of rivers and lakes this much (1/m; 0.35: the bottom gone some 8 m down)"},
        {"deep.view.air_m", &v.air_m, 1'000.0, 1e7,
         "what is this far along the sea is seen through e times less of its light (m)"},
        {"deep.view.air_scale_m", &v.air_scale_m, 100.0, 50'000.0, "the haze is e times thinner this much higher (m)"},
        {"deep.view.sky_scale_m", &v.sky_scale_m, 1'000.0, 200'000.0,
         "the sky's blue thins out with height over this scale (m)"},
        {"deep.view.blur_px", &v.blur_px, 0.0, 8.0,
         "on the surface, what is far is blurred by at most this much (pixels; 0: not at all)"},
        {"deep.view.blur_m", &v.blur_m, 100.0, 1e7, "and by 1 - 1/e of it at this distance (m)"},
        {"deep.view.textures", &v.textures, 0.0, 1.0, "the ground near the eye shows the textures of its materials"},
    }};
}

std::string_view trim(std::string_view s) {
    constexpr const char* kSpaces = " \t\r";
    const auto first = s.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(kSpaces) - first + 1);
}

bool is_deeps(std::string_view assignment) { return trim(assignment).starts_with(procgen::kDeepPrefix); }

/// The name and the value of "name=value", trimmed.
std::pair<std::string_view, std::string_view> split(std::string_view assignment) {
    const auto eq = assignment.find('=');
    if (eq == std::string_view::npos) {
        throw std::invalid_argument("expected name=value, got '" + std::string(assignment) + "'");
    }
    return {trim(assignment.substr(0, eq)), trim(assignment.substr(eq + 1))};
}

/// A number of all the text, within the range; throws naming the parameter.
template <class T>
T number_in(std::string_view name, std::string_view text, double least, double most) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !(value >= least && value <= most)) {
        char range[64];
        std::snprintf(range, sizeof range, " (from %g to %g)", least, most);
        throw std::invalid_argument("bad value '" + std::string(text) + "' for " + std::string(name) + range);
    }
    return value;
}

void set_deep_parameter(DeepParams& deep, std::string_view assignment) {
    const auto [name, text] = split(assignment);
    for (const DeepEntry& e : deep_table(deep)) {
        if (name != e.name) continue;
        if (auto* const value = std::get_if<double*>(&e.value)) {
            **value = e.off && text == "off" ? -1.0 : number_in<double>(name, text, e.least, e.most);
        } else if (auto* const whole = std::get_if<int*>(&e.value)) {
            **whole = number_in<int>(name, text, e.least, e.most);
        } else if (auto* const on = std::get_if<bool*>(&e.value)) {
            if (text == "true" || text == "1" || text == "on") **on = true;
            else if (text == "false" || text == "0" || text == "off") **on = false;
            else throw std::invalid_argument("bad value '" + std::string(text) + "' for " + std::string(name) +
                                             " (true or false)");
        } else {
            *std::get<std::string*>(e.value) = std::string(text);
        }
        return;
    }
    throw std::invalid_argument("unknown parameter '" + std::string(name) + "'");
}

/// The value of a parameter of a deep planet as set_deep_parameter() reads it.
std::string deep_value(const DeepEntry& e) {
    char text[64];
    if (const auto* const value = std::get_if<double*>(&e.value)) {
        if (e.off && **value < 0.0) return "off";
        std::snprintf(text, sizeof text, "%.10g", **value);
        return text;
    }
    if (const auto* const whole = std::get_if<int*>(&e.value)) return std::to_string(**whole);
    if (const auto* const on = std::get_if<bool*>(&e.value)) return **on ? "true" : "false";
    return *std::get<std::string*>(e.value);
}

}  // namespace

void set_parameter(procgen::PlanetConfig& planet, DeepParams& deep, std::string_view assignment) {
    if (is_deeps(assignment)) {
        set_deep_parameter(deep, assignment);
        return;
    }
    procgen::set_parameter(planet, assignment);
}

void load_parameters(procgen::PlanetConfig& planet, DeepParams& deep, std::istream& in) {
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    std::istringstream planet_lines(text), deep_lines(text);
    procgen::PlanetConfig config = planet;
    procgen::load_parameters(config, planet_lines);  // leaves out the deep planet's
    DeepParams deeper = deep;
    std::string line;
    for (int number = 1; std::getline(deep_lines, line); ++number) {
        const std::string_view assignment = std::string_view(line).substr(0, line.find('#'));
        try {
            if (is_deeps(assignment)) set_deep_parameter(deeper, assignment);
        } catch (const std::invalid_argument& e) {
            throw std::invalid_argument("line " + std::to_string(number) + ": " + e.what());
        }
    }
    planet = config;
    deep = deeper;
}

void save_parameters(const procgen::PlanetConfig& planet, const DeepParams& deep, std::ostream& out) {
    procgen::save_parameters(planet, out);
    DeepParams copy = deep;
    for (const DeepEntry& e : deep_table(copy)) {
        out << e.name << " = " << deep_value(e) << "  # " << e.description << '\n';
    }
}

}  // namespace sphorex::viewer
