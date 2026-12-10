// Tests of what the viewer's switches and keys change (no window or GPU required).
#include "settings_changes.hpp"
#include "test_framework.hpp"

#include <set>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

/// The settings after a switch that has to be one of theirs.
ViewSettings flipped(const ViewSettings& s, const Scene& scene, Toggle id, int arg = 0) {
    const std::optional<SettingsChange> change = toggle_setting(s, scene, ViewSettings{}, id, arg);
    CHECK(change.has_value());
    if (!change) return s;
    CHECK(!change->message.empty());
    return change->settings;
}

const Scene& small_planet() {
    static const Scene scene = [] {
        ViewSettings s;
        s.planet = true;
        apply_planet_grid_defaults(s);
        s.depth = 3;
        s.config.climate.grid_depth = 2;
        return build_scene(s);
    }();
    return scene;
}

}  // namespace

TEST_CASE(each_switch_is_of_the_settings_or_of_the_display) {
    const Scene& scene = small_planet();
    for (int id = 0; id <= static_cast<int>(Toggle::DailyMean); ++id) {
        const auto toggle = static_cast<Toggle>(id);
        DisplayOptions display;
        CHECK(toggle_setting(scene.settings, scene, {}, toggle).has_value() != toggle_display(display, toggle).has_value());
    }
}

TEST_CASE(display_switches_go_back_when_flipped_twice) {
    DisplayOptions display;
    CHECK(toggle_display(display, Toggle::Edges) == "");
    CHECK(!display.edges && display.faces);
    CHECK(toggle_display(display, Toggle::Clouds) == "clouds hidden");
    CHECK(!display.clouds && display.rain);
    CHECK(toggle_display(display, Toggle::Clouds) == "clouds shown");
    CHECK(display.clouds);
}

TEST_CASE(octants_are_switched_one_by_one_or_together) {
    const Scene scene;
    ViewSettings s = flipped({}, scene, Toggle::Octant, 2);
    CHECK(s.octant_mask == 0xFB);
    CHECK(flipped(s, scene, Toggle::Octant, 2).octant_mask == 0xFF);
    s = flipped(s, scene, Toggle::AllOctants);
    CHECK(s.octant_mask == 0xFF);
    CHECK(flipped(s, scene, Toggle::AllOctants).octant_mask == 0x00);
}

TEST_CASE(planet_off_goes_back_to_the_grid) {
    ViewSettings grid;
    grid.depth = 4;
    grid.explode = 0.5;
    const auto on = toggle_setting(grid, Scene{}, {}, Toggle::Planet);
    CHECK(on && on->settings.planet && on->settings.color_mode == ColorMode::Terrain && on->settings.depth != 4);
    if (!on) return;
    const auto off = toggle_setting(on->settings, Scene{}, grid, Toggle::Planet);
    CHECK(off && !off->settings.planet && off->settings.depth == 4 && off->settings.explode == 0.5);
}

TEST_CASE(sea_mode_keeps_the_sea_where_it_is) {
    CHECK(!toggle_setting({}, Scene{}, {}, Toggle::SeaMode));  // no planet, no sea
    const Scene& scene = small_planet();
    using Mode = terrain::SeaLevel::Mode;
    CHECK(scene.settings.config.voxels.sea.mode != Mode::OceanFraction);
    ViewSettings s = flipped(scene.settings, scene, Toggle::SeaMode);
    CHECK(s.config.voxels.sea.mode == Mode::OceanFraction);
    CHECK(s.config.voxels.sea.value == scene.planet->ocean_fraction());
    s = flipped(s, scene, Toggle::SeaMode);
    CHECK(s.config.voxels.sea.mode != Mode::OceanFraction);
    CHECK(s.config.voxels.sea.value == scene.planet->sea_level_km());
}

TEST_CASE(orbit_set_by_hand_starts_as_the_seed_drew_it) {
    const Scene& scene = small_planet();
    const star::StarSystemParams& before = scene.settings.config.star_system;
    CHECK(before.random);
    const star::StarSystemParams after = flipped(scene.settings, scene, Toggle::StarRandom).config.star_system;
    CHECK(!after.random);
    CHECK(after.obliquity_deg == scene.star_system->params().obliquity_deg);
    CHECK(after.eccentricity == scene.star_system->params().eccentricity);
    CHECK(after.max_obliquity_deg == before.max_obliquity_deg && after.max_eccentricity == before.max_eccentricity);
}

TEST_CASE(colors_go_round_those_on_offer) {
    ViewSettings s;
    for (const bool planet : {false, true}) {
        s.planet = planet;
        s.color_mode = ColorMode::Octant;
        std::set<ColorMode> seen;
        do {
            seen.insert(s.color_mode);
            const ViewSettings next = step_color(s, false).settings;
            CHECK(step_color(next, true).settings.color_mode == s.color_mode);
            s = next;
        } while (s.color_mode != ColorMode::Octant && seen.size() < 100u);
        CHECK(seen.size() == static_cast<std::size_t>(planet ? kColorModeCount : static_cast<int>(ColorMode::Terrain)));
    }
    s = switch_color(s, ColorMode::Kite).settings;
    CHECK(s.color_mode == ColorMode::Kite);
    CHECK(switch_color(s, ColorMode::Pair).settings.color_mode == ColorMode::Pair);
    CHECK(switch_color(s, ColorMode::Kite).settings.color_mode == ColorMode::BaseTriangle);
}

TEST_CASE(cuts_go_round) {
    ViewSettings s;
    for (int i = 0; i < kHemisphereCutCount; ++i) {
        CHECK(static_cast<int>(s.cut) == i);
        s = step_cut(s).settings;
    }
    CHECK(s.cut == HemisphereCut::None);
}
