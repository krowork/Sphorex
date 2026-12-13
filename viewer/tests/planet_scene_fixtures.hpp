// Planets shared by the tests of the viewer's scene model, each built by the
// first test that asks for it.
#pragma once

#include "scene.hpp"
#include "scene_layers.hpp"
#include "scene_pick.hpp"
#include "test_framework.hpp"

#include <string>

namespace sphorex::viewer::test {

/// A coarse planet with the default parameters. Built by the first test that
/// asks for it, as the scenes below, and shared by the others.
inline const Scene& base_scene() {
    static const Scene scene = [] {
        ViewSettings s;
        s.planet = true;
        apply_planet_grid_defaults(s);
        s.depth = 5;
        s.num_shells = 24;
        s.config.climate.grid_depth = 3;  // a coarse climate keeps the many rebuilds quick
        return build_scene(s);
    }();
    return scene;
}

/// The same planet with marked seasons, coloured by its temperature.
inline const Scene& seasonal_scene() {
    static const Scene scene = [] {
        ViewSettings s = base_scene().settings;
        s.config.star_system.random = false;
        s.config.star_system.obliquity_deg = 40.0;
        // Grids this coarse need great rivers by default: ask for small ones too.
        s.config.rivers.river_min_discharge_m3s = 15.0;
        s.color_mode = ColorMode::Temperature;
        return build_scene(s);
    }();
    return scene;
}

/// That one on a grid fine enough to show its rivers, on day 10.
inline const Scene& river_scene() {
    static const Scene scene = [] {
        ViewSettings fine = seasonal_scene().settings;
        fine.depth = kRiverMinDepth;
        Scene wet = build_scene(fine);
        CHECK(rivers_fit(wet.settings) && update_water(wet, 10.0) && wet.water_time_days == 10.0);
        return wet;
    }();
    return scene;
}

/// seasonal_scene() after an ice age of 2000 years, and 1000 years later.
inline const Scene& ice_age_scene() {
    static const Scene scene = [] {
        ViewSettings s = seasonal_scene().settings;
        s.glacial_kyr = 2.0;
        return build_scene(s, &seasonal_scene());
    }();
    return scene;
}
inline const Scene& later_ice_age_scene() {
    static const Scene scene = [] {
        ViewSettings s = ice_age_scene().settings;
        s.glacial_kyr = 3.0;
        return build_scene(s, &ice_age_scene());
    }();
    return scene;
}

/// Whether the description of a cell has this text.
inline bool mentions(const SceneCell& cell, const Scene& scene, const std::string& text) {
    for (const auto& line : describe_cell(cell, scene)) {
        if (line.find(text) != std::string::npos) return true;
    }
    return false;
}

}  // namespace sphorex::viewer::test
