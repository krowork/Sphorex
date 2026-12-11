#include "view_settings.hpp"

namespace sphorex::viewer {

const char* to_string(ColorMode mode) {
    switch (mode) {
        case ColorMode::Octant: return "octant";
        case ColorMode::BaseTriangle: return "base triangle";
        case ColorMode::Kite: return "kites (shared hypotenuse)";
        case ColorMode::Pair: return "pairs (shared leg C-M)";
        case ColorMode::Shell: return "radial shell";
        case ColorMode::Bisection: return "last bisection bit";
        case ColorMode::Random: return "random per cell";
        case ColorMode::Terrain: return "planet: terrain";
        case ColorMode::Elevation: return "planet: elevation";
        case ColorMode::Plate: return "planet: plates";
        case ColorMode::Crust: return "planet: crust type";
        case ColorMode::Boundary: return "planet: plate boundaries";
        case ColorMode::Temperature: return "climate: temperature";
        case ColorMode::Ice: return "climate: ice and snow";
        case ColorMode::Rain: return "climate: precipitation now";
        case ColorMode::RainYear: return "climate: precipitation per year";
        case ColorMode::Biome: return "climate: biomes";
    }
    return "?";
}

const char* to_string(HemisphereCut cut) {
    switch (cut) {
        case HemisphereCut::None: return "none";
        case HemisphereCut::PositiveX: return "hide x>0";
        case HemisphereCut::PositiveY: return "hide y>0";
        case HemisphereCut::PositiveZ: return "hide z>0";
    }
    return "?";
}

const char* to_string(RadialMode mode) {
    return mode == RadialMode::Linear ? "linear" : "constant volume";
}

void apply_planet_grid_defaults(ViewSettings& settings) {
    settings.depth = 7;
    settings.num_shells = 70;  // the relief and the sky above it, about 0.4 km a shell
    settings.radial_mode = RadialMode::Linear;
    settings.r_min = 0.7;
    settings.radius = 1.0;
    settings.shell_filter = -1;
    settings.color_mode = ColorMode::Terrain;
}

procgen::PlanetConfig planet_config(const ViewSettings& s) {
    procgen::PlanetConfig c = s.config;
    c.voxels.grid = {s.radius, s.r_min, s.num_shells, s.radial_mode, s.depth};
    return c;
}

void set_planet_config(ViewSettings& s, const procgen::PlanetConfig& c) {
    s.config = c;
    s.radius = c.voxels.grid.radius;
    s.r_min = c.voxels.grid.r_min;
    s.num_shells = c.voxels.grid.num_shells;
    s.radial_mode = c.voxels.grid.radial_mode;
    s.depth = c.voxels.grid.depth;
}

bool is_whole(const ViewSettings& s) {
    return s.cut == HemisphereCut::None && s.explode == 0.0 && s.shrink == 1.0 && s.shell_filter < 0 &&
           s.octant_mask == 0xFF;
}

bool clouds_fit(const ViewSettings& s) {
    return s.planet && is_whole(s);
}

bool rivers_fit(const ViewSettings& s) { return s.planet && s.show_rivers && s.depth >= kRiverMinDepth; }

}  // namespace sphorex::viewer
