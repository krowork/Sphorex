#include "scene/parameter_file.hpp"

#include <istream>
#include <ostream>

namespace sphorex::viewer {

std::vector<procgen::NamedValue> viewer_parameters(DeepParams& p) {
    DeepView& v = p.view;
    HeapParams& h = p.heaps;
    return {
        {"deep.pixels", &p.pixels, 1.0, 64.0, "its cells look at most this large (px; --deep-pixels)"},
        {"deep.far_coarser", &p.far_coarser, 1.0, 8.0,
         "but the far ones, up to this many times larger (1: as the near ones)"},
        {"deep.height_m", &p.height_m, 0.5, 1e7, "the eye starts this high over the ground (m; --deep-height)"},
        {"deep.cache", &p.cache, 0.0, 0.0, "folder where its valleys and rivers are kept, empty for the user's, off for none"},
        {"deep.edits", &p.edits, 0.0, 0.0, "folder where its edits are kept, empty for none (--deep-edits)"},
        {"deep.max_fps", &p.max_fps, 0.0, 1'000.0, "frames a second at most, 0 for as many as the screen shows"},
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
        {"deep.view.snow", &v.snow, 0.0, 1.0, "the snow of the season lies on the ground and the trees"},
        {"deep.view.sea_ice", &v.sea_ice, 0.0, 1.0, "the ice of the season lies on the sea"},
        {"deep.view.fall_fades", &v.fall_fades, 0.0, 1.0,
         "what falls fades from cell to cell of the grid; without it, it moves smoothly"},
        {"deep.view.fall_fades_fine", &v.fall_fades_fine, 0.0, 1.0, "the same, in cells finer than 25 cm"},
        {"deep.view.theme", &v.theme, 0.0, 0.0, "its colours and textures: default, a theme's name or its folder (--theme)"},
    };
}

void set_parameter(procgen::PlanetConfig& planet, DeepParams& deep, std::string_view assignment) {
    if (procgen::is_viewer_parameter(procgen::assigned_name(assignment))) {
        procgen::set_named_value(viewer_parameters(deep), assignment);
    } else {
        procgen::set_parameter(planet, deep.ground, assignment);
    }
}

void load_parameters(procgen::PlanetConfig& planet, DeepParams& deep, std::istream& in) {
    procgen::PlanetConfig config = planet;
    DeepParams deeper = deep;
    procgen::for_each_assignment(in, [&](std::string_view assignment) {
        // Those of the camera it once had on the surface do nothing.
        if (assignment.starts_with(procgen::kViewerPrefix)) return;
        // Nor does that of the holes the leaves' textures once had.
        if (procgen::assigned_name(assignment) == "deep.view.leaf_holes") return;
        set_parameter(config, deeper, assignment);
    });
    planet = config;
    deep = deeper;
}

void save_parameters(const procgen::PlanetConfig& planet, const DeepParams& deep, std::ostream& out) {
    procgen::save_parameters(planet, deep.ground, out);
    DeepParams copy = deep;
    procgen::save_named_values(viewer_parameters(copy), out);
}

}  // namespace sphorex::viewer
