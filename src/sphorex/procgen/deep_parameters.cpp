#include "sphorex/procgen/deep_planet.hpp"

#include "sphorex/ball_layout.hpp"

#include <istream>
#include <ostream>

namespace sphorex::procgen {

std::vector<NamedValue> deep_parameters(DeepPlanetConfig& p) {
    terrain::DeepCaveParams& c = p.caves;
    terrain::DeepWaterParams& w = p.rivers.shapes;
    return {
        {"deep.rivers_m3s", &p.rivers.min_discharge_m3s, 0.0, 1e7,
         "its rivers carry this much at least (m3/s), off for none", true},
        {"deep.depth", &p.depth, 40.0, kMaxDeepDepth, "depth of its ball: 45 gives the Earth cells of 0.9 m"},
        {"deep.sky_m", &p.sky_m, 2'000.0, 100'000.0, "air over the sea level (m); the clouds are within it"},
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
        {"deep.rocks.kinds", &p.rocks, 0.0, 0.0,
         "the rock under the ground is of the kinds its plates give it, in strata with ores (true or false: all alike)"},
        {"deep.rocks.stratum_m", &p.geology.stratum_m, 1.0, 1'000.0, "thickness of a stratum, on average (m)"},
        {"deep.rocks.folds", &p.geology.folds, 0.0, 10.0,
         "the strata are folded this many times as much (0: nearly level)"},
        {"deep.rocks.ores", &p.geology.ores, 0.0, 3.0, "this many times as many bodies of ore (0: none)"},
        {"deep.rivers.width_coefficient", &p.rivers.width_coefficient, 0.1, 100.0,
         "a river is this many times the root of its discharge wide (m)"},
        {"deep.rivers.depth_coefficient", &p.rivers.depth_coefficient, 0.01, 10.0,
         "and this many times its discharge to the 0.4 deep (m)"},
        {"deep.rivers.cell_km", &p.rivers.cell_km, 1.0, 50.0,
         "they run over the ground in cells about this large (km): finer follows smaller valleys, but takes longer"},
        {"deep.rivers.step_m", &p.rivers.step_m, 10.0, 10'000.0, "spacing of the levels along a river (m)"},
        {"deep.rivers.lakes", &p.rivers.lakes, 0.0, 0.0, "lakes too (true or false)"},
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
    };
}

void set_parameter(PlanetConfig& planet, DeepPlanetConfig& deep, std::string_view assignment) {
    if (assigned_name(assignment).starts_with(kDeepPrefix)) {
        set_named_value(deep_parameters(deep), assignment);
    } else {
        set_parameter(planet, assignment);
    }
}

void load_parameters(PlanetConfig& planet, DeepPlanetConfig& deep, std::istream& in) {
    PlanetConfig config = planet;
    DeepPlanetConfig deeper = deep;
    for_each_assignment(in, [&](std::string_view assignment) {
        if (!is_viewer_parameter(assigned_name(assignment))) set_parameter(config, deeper, assignment);
    });
    planet = config;
    deep = deeper;
}

void save_parameters(const PlanetConfig& planet, const DeepPlanetConfig& deep, std::ostream& out) {
    save_parameters(planet, out);
    DeepPlanetConfig copy = deep;
    save_named_values(deep_parameters(copy), out);
}

}  // namespace sphorex::procgen
