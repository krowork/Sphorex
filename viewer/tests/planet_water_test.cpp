// Tests of the rivers, the lakes, the sea ice and the ice ages of the planet's
// scene (no window or GPU required).
#include "planet_scene_fixtures.hpp"
#include "scene.hpp"
#include "scene_colors.hpp"
#include "scene_layers.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

using namespace sphorex;
using namespace sphorex::viewer;
using namespace sphorex::viewer::test;

TEST_CASE(rivers_need_a_fine_grid) {
    const Scene& seasonal = seasonal_scene();
    // From the precipitation on this planet. They take over cells of the
    // planet from depth 6 on, cut or not.
    CHECK(seasonal.models.rivers != nullptr && seasonal.models.rivers->column_count() == seasonal.models.planet->columns().size());
    const Scene& coarse = seasonal;
    CHECK(seasonal.settings.depth < kRiverMinDepth && !rivers_fit(seasonal.settings));
    bool only_materials = true;
    for (const SceneCell& cell : coarse.geometry.cells) {
        const procgen::CellKind kind = cell_kind(coarse, cell.column, cell.cell.id.shell());
        only_materials = only_materials && (kind == procgen::CellKind::Rock || kind == procgen::CellKind::Sea ||
                                            kind == procgen::CellKind::SeaIce);
    }
    CHECK(only_materials);
    ViewSettings fine = seasonal.settings;
    fine.depth = kRiverMinDepth;
    ViewSettings cut_fine = fine;
    cut_fine.cut = HemisphereCut::PositiveX;
    CHECK(rivers_fit(cut_fine));
}

TEST_CASE(sea_ice_follows_the_seasons) {
    Scene coarse = seasonal_scene();
    // Without rivers the sea still freezes and thaws: the scene starts with
    // the sea ice of t = 0, and update_water() sets that of its time.
    const procgen::PlanetCells& coarse_cells = *coarse.planet_cells;
    std::size_t most_ice = coarse_cells.count(procgen::CellKind::SeaIce);
    const std::size_t sea_cells = coarse_cells.count(procgen::CellKind::Sea) + most_ice;
    bool white = true;
    for (int q = 1; q < 4; ++q) {
        const double t = 0.25 * q * coarse.models.climate.map().year_days();
        CHECK(update_water(coarse, t) && coarse.water_time_days == t);
        const std::size_t frozen = coarse_cells.count(procgen::CellKind::SeaIce);
        CHECK(coarse_cells.count(procgen::CellKind::Sea) + frozen == sea_cells);
        most_ice = std::max(most_ice, frozen);
        for (std::size_t i = 0; i < coarse.geometry.cells.size(); ++i) {
            const SceneCell& cell = coarse.geometry.cells[i];
            if (cell_kind(coarse, cell.column, cell.cell.id.shell()) != procgen::CellKind::SeaIce) continue;
            const Rgba color = coarse.colors[i];
            white = white && color.r > 200 && color.g > 200 && color.b > 200;
        }
    }
    CHECK(most_ice > 0 && white);
}

TEST_CASE(rivers_and_lakes_take_over_cells) {
    const Scene& wet = river_scene();
    std::size_t river_cells = 0, lake_cells = 0;
    bool coloured = true, glossy = true;
    for (std::size_t i = 0; i < wet.geometry.cells.size(); ++i) {
        const SceneCell& cell = wet.geometry.cells[i];
        const procgen::CellKind kind = cell_kind(wet, cell.column, cell.cell.id.shell());
        if (kind == procgen::CellKind::River) ++river_cells;
        if (kind == procgen::CellKind::Lake) ++lake_cells;
        // The alpha is the gloss of the water (with_gloss()), not its colour.
        const Rgba color = wet.colors[i];
        const Rgba water = water_cell_color(wet, ColumnIndex{cell.column}, kind, 10.0, color);
        coloured = coloured && color.r == water.r && color.g == water.g && color.b == water.b;
        if (kind == procgen::CellKind::River || kind == procgen::CellKind::Lake) {
            glossy = glossy && color == with_gloss(water, water_gloss(wet, ColumnIndex{cell.column}, kind, 10.0));
        }
    }
    CHECK(river_cells > 0 && lake_cells > 0 && coloured && glossy);
    // A lake fills its column up to its level.
    bool lakes_fill = true;
    for (std::size_t c = 0; c < wet.models.planet->columns().size(); ++c) {
        if (wet.models.rivers->kind(c) != surface::WaterKind::Lake) continue;
        const std::uint32_t top = wet.models.planet->columns()[c].rock_shells - 1;
        for (std::uint32_t shell = top; shell <= top + wet.models.rivers->lake_shells(c); ++shell) {
            lakes_fill = lakes_fill && cell_kind(wet, c, shell) == procgen::CellKind::Lake;
        }
        lakes_fill = lakes_fill && cell_kind(wet, c, top + wet.models.rivers->lake_shells(c) + 1) == procgen::CellKind::Air;
    }
    CHECK(lakes_fill);
}

TEST_CASE(rivers_are_kept_while_hidden) {
    const Scene& wet = river_scene();
    const ViewSettings& fine = wet.settings;
    ViewSettings dry = fine;
    dry.show_rivers = false;
    CHECK(!rivers_fit(dry));
    // Hiding the rivers and showing them again keeps them, on their planet.
    const Scene hidden = build_scene(dry, &wet);
    const Scene shown = build_scene(fine, &hidden);
    CHECK(hidden.models.rivers == wet.models.rivers && shown.models.rivers == wet.models.rivers);
    CHECK(shown.models.rivers->planet() == *shown.models.planet);
    CHECK(cell_kind(shown, wet.geometry.cells.front().column, wet.geometry.cells.front().cell.id.shell()) ==
          cell_kind(wet, wet.geometry.cells.front().column, wet.geometry.cells.front().cell.id.shell()));
}

TEST_CASE(rivers_follow_their_own_parameters) {
    const Scene& seasonal = seasonal_scene();
    // A threshold just over the smallest river's discharge leaves it out.
    double smallest = std::numeric_limits<double>::infinity();
    for (std::size_t c = 0; c < seasonal.models.rivers->column_count(); ++c) {
        if (seasonal.models.rivers->kind(c) == surface::WaterKind::River) {
            smallest = std::min(smallest, seasonal.models.rivers->discharge_m3s(c));
        }
    }
    ViewSettings fewer = seasonal.settings;
    fewer.config.rivers.river_min_discharge_m3s *= 1.001 * smallest / seasonal.models.rivers->min_discharge_m3s();
    const Scene sparse = build_scene(fewer, &seasonal);
    CHECK(sparse.models.climate == seasonal.models.climate && sparse.models.rivers != seasonal.models.rivers);
    CHECK(sparse.models.rivers->river_columns() < seasonal.models.rivers->river_columns());
    CHECK(river_color(0.0, true).r > river_color(0.0, false).r);
    const auto on_a_river = std::ranges::find_if(seasonal.geometry.cells, [&](const SceneCell& cell) {
        return seasonal.models.rivers->kind(cell.column) == surface::WaterKind::River;
    });
    CHECK(on_a_river != seasonal.geometry.cells.end() && mentions(*on_a_river, seasonal, "m3/s"));
}

TEST_CASE(ice_age_sets_the_climate_and_the_sea) {
    const Scene& seasonal = seasonal_scene();
    const Scene& ice_age = ice_age_scene();
    // The climate and the star are those after the ice age.
    CHECK(ice_age.models.glaciation != nullptr && ice_age.models.glaciation->years() == 2000.0);
    CHECK(ice_age.models.climate == ice_age.models.glaciation->climate());
    CHECK(seasonal.models.glaciation == nullptr);
    // Its ice sheets lower the sea the rivers run to (whole shells; the
    // climate keeps the sea of the settings).
    const terrain::VoxelPlanet& before_ice = *ice_age.models.glaciation->planet();
    CHECK(ice_age.models.planet->sea_level_km() <= before_ice.sea_level_km());
    CHECK(std::abs(1000.0 * (ice_age.models.planet->sea_level_km() - before_ice.sea_level_km()) -
                   ice_age.models.glaciation->sea_level_change_m()) <= 500.0 * ice_age.models.planet->terrain().km_per_shell() + 1e-6);
    CHECK(ice_age.models.rivers->planet() == *ice_age.models.planet);
}

TEST_CASE(ice_age_sheets_cover_the_land) {
    const Scene& ice_age = ice_age_scene();
    // The ice sheets are cells over the land.
    const procgen::PlanetCells& ice_cells = *ice_age.planet_cells;
    CHECK(ice_cells.climate() == ice_age.models.climate.shared_map().get());
    bool sheets_match = true;
    for (ColumnIndex c{0}; c < ice_age.models.planet->columns().size(); ++c) {
        const auto [first, end] = ice_cells.ice_sheet_shells(c);
        const bool land = ice_age.models.planet->water_shells(ice_age.models.planet->columns()[c]) == 0;
        const double ice_m = ice_age.models.climate.map().land_ice_m(ice_age.models.climate.map().column_cell(c));
        sheets_match = sheets_match && (first == end || (land && ice_m > 0.0));
    }
    CHECK(sheets_match);
    for (std::size_t c = 0; c < ice_age.models.planet->columns().size(); ++c) {
        const bool sea = ice_age.models.planet->water_shells(ice_age.models.planet->columns()[c]) > 0;
        CHECK(sea == (ice_age.models.rivers->kind(c) == surface::WaterKind::Sea));
    }
}

TEST_CASE(ice_age_goes_on_from_the_previous_one) {
    // It continues the previous ice age, which is left untouched.
    const Scene& ice_age = ice_age_scene();
    const Scene& later = later_ice_age_scene();
    CHECK(later.models.glaciation->years() == 3000.0 && later.models.glaciation->history().size() == 4u);
    CHECK(ice_age.models.glaciation->years() == 2000.0);
    CHECK(build_scene(later.settings, &later).models.climate == later.models.climate);
    CHECK(mentions(later.geometry.cells.front(), later, "ice sheet") || mentions(later.geometry.cells.front(), later, "sea ice"));
}


TEST_CASE(glacial_parameters_start_the_ice_age_again) {
    const Scene& seasonal = seasonal_scene();
    const Scene& later = later_ice_age_scene();
    ViewSettings s = later.settings;
    // Glacial parameters run the ice age again from the start; without an
    // ice age they do not touch the climate.
    procgen::PlanetConfig melt = planet_config(s);
    melt.glacial.ice_flow_per_kyr *= 2.0;
    CHECK(!same_climate(planet_config(s), melt) && same_climate(planet_config(s), melt, false));
    ViewSettings faster = s;
    faster.config.glacial.ice_flow_per_kyr *= 2.0;
    const Scene remelted = build_scene(faster, &later);
    CHECK(remelted.models.glaciation != later.models.glaciation && remelted.models.glaciation->years() == 3000.0);
    ViewSettings no_ice = seasonal.settings;
    no_ice.config.glacial.cycles.obliquity_amplitude_deg += 1.0;
    CHECK(build_scene(no_ice, &seasonal).models.climate == seasonal.models.climate);
    s.glacial_kyr = 0.0;
    CHECK(build_scene(s, &later).models.glaciation == nullptr);
}
