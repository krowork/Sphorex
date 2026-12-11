// Tests of where the surface camera stands (no window or GPU required).
#include "scene_pick.hpp"
#include "surface.hpp"
#include "test_framework.hpp"

#include <cmath>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

ViewSettings planet_settings(int depth) {
    ViewSettings s;
    s.planet = true;
    apply_planet_grid_defaults(s);
    s.depth = depth;
    s.config.climate.grid_depth = 2;
    s.config.voxels.sea = terrain::SeaLevel::ocean_fraction(0.6);
    return s;
}

/// A scene with rivers.
const Scene& planet() {
    static const Scene scene = build_scene(planet_settings(kRiverMinDepth));
    return scene;
}

}  // namespace

TEST_CASE(only_a_whole_planet_has_a_surface) {
    ViewSettings s = planet_settings(3);
    CHECK(surface_fits(s));
    s.explode = 0.5;
    CHECK(!surface_fits(s));
    CHECK(!surface_fits(ViewSettings{}));
}

TEST_CASE(land_columns_hold_no_water) {
    const Scene& scene = planet();
    const std::vector<std::size_t> land = land_columns(scene);
    CHECK(!land.empty());
    CHECK(land.size() < scene.planet->columns().size() / 2);
    bool dry = true;
    for (const std::size_t c : land) {
        for (std::uint32_t shell = 0; shell < scene.settings.num_shells; ++shell) {
            const procgen::CellKind kind = cell_kind(scene, c, shell);
            dry = dry && kind != procgen::CellKind::Sea && kind != procgen::CellKind::SeaIce &&
                  kind != procgen::CellKind::River && kind != procgen::CellKind::Lake;
        }
    }
    CHECK(dry);

    // Hiding the sea does not turn its floor into land.
    ViewSettings s = planet_settings(kRiverMinDepth);
    s.show_water = false;
    CHECK(land_columns(build_scene(s, &scene)) == land);

    s.config.voxels.sea = terrain::SeaLevel::ocean_fraction(1.0);
    CHECK(land_columns(build_scene(s, &scene)).empty());
}

TEST_CASE(the_spot_is_on_top_of_its_column) {
    const Scene& scene = planet();
    bool on_top = true;
    for (std::size_t c = 0; c < scene.planet->columns().size(); c += 97) {
        const SurfaceSpot spot = surface_spot(scene, c);
        // Straight down there is the column's own ground, at the eye's height.
        const auto hit = pick(scene, spot.eye(), spot.up * -1.0);
        on_top = on_top && hit && scene.cells[hit->cell_index].column == c &&
                 std::abs(hit->distance - spot.eye_height) < 1e-3;
        // And nothing over it.
        on_top = on_top && !pick(scene, spot.eye(), spot.up);
    }
    CHECK(on_top);
}

TEST_CASE(a_spot_is_found_again_on_another_grid) {
    const Scene& scene = planet();
    const SurfaceSpot spot = surface_spot(scene, land_columns(scene).front());
    const SurfaceSpot same = surface_spot(scene, spot.up);
    CHECK((same.up - spot.up).length() < 1e-12);
    CHECK(same.ground == spot.ground);

    const SurfaceSpot coarse = surface_spot(build_scene(planet_settings(3)), spot.up);
    CHECK(dot(coarse.up, spot.up) > 0.9);
}
