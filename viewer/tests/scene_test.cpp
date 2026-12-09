// Tests for the viewer's scene model (no window or GPU required).
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

int g_failures = 0;

#define EXPECT(cond)                                                                   \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::cerr << "  FAIL " << __FILE__ << ':' << __LINE__ << ": " #cond "\n"; \
        }                                                                              \
    } while (0)

void test_counts_and_filters() {
    ViewSettings s;  // depth 2, 3 shells
    Scene scene = build_scene(s);
    EXPECT(scene.cells_per_shell == 192u);
    EXPECT(scene.total_cells == 576u);
    EXPECT(scene.cells.size() == 576u);
    EXPECT(scene.positions.size() == scene.normals.size());
    EXPECT(scene.colors.size() / 4 == scene.positions.size() / 3);
    EXPECT(scene.triangle_count() > 0u);

    s.octant_mask = 0x01;
    EXPECT(build_scene(s).cells.size() == 72u);  // 6 · 4 · 3

    s.octant_mask = 0xFF;
    s.shell_filter = 1;
    EXPECT(build_scene(s).cells.size() == 192u);

    s.shell_filter = -1;
    s.cut = HemisphereCut::PositiveZ;
    scene = build_scene(s);
    EXPECT(scene.cells.size() == 288u);
    for (const SceneCell& c : scene.cells) EXPECT(c.pivot.z <= 0.0);
}

void test_kites_and_pairs() {
    // Each kite / pair groups exactly two base triangles of the same octant.
    int kite_members[24] = {};
    int pair_members[24] = {};
    for (int b = 0; b < 48; ++b) {
        const CellId id = CellId::from_base_index(b);
        ++kite_members[kite_index(id)];
        ++pair_members[pair_index(id)];
    }
    for (int k = 0; k < 24; ++k) EXPECT(kite_members[k] == 2 && pair_members[k] == 2);
    // Kite partners share the hypotenuse (edge b–c of the base triangles).
    for (int oct = 0; oct < 8; ++oct) {
        const SphericalTri t0 = base_triangle(oct, 0);
        const SphericalTri t5 = base_triangle(oct, 5);
        const bool shared = (t0.b == t5.b && t0.c == t5.c) || (t0.b == t5.c && t0.c == t5.b);
        EXPECT(shared);
    }
}

void test_picking_agrees_with_core() {
    std::mt19937_64 rng(5);
    std::normal_distribution<double> g(0.0, 1.0);
    for (const double explode : {0.0, 0.6}) {
        for (const double shrink : {1.0, 0.7}) {
            ViewSettings s;
            s.depth = 4;
            s.num_shells = 4;
            s.r_min = 0.2;
            s.explode = explode;
            s.shrink = shrink;
            const Scene scene = build_scene(s);
            int hits = 0;
            for (int i = 0; i < 300; ++i) {
                const Vec3 d = Vec3{g(rng), g(rng), g(rng)}.normalized();
                const auto hit = pick(scene, d * 6.0, -d);
                if (!hit) continue;
                ++hits;
                EXPECT(verify_pick(scene, *hit));
                if (explode == 0.0 && shrink == 1.0) {
                    // Looking straight at the ball, the outer shell is hit first.
                    EXPECT(scene.cells[hit->cell_index].cell.id.shell() == 3u);
                }
            }
            // Exploded / shrunk cells leave gaps that some rays pass through.
            EXPECT(hits > (shrink < 1.0 || explode > 0.0 ? 50 : 299));
        }
    }
    // A ray that misses everything.
    const Scene scene = build_scene({});
    EXPECT(!pick(scene, {0, 0, 5}, {1, 0, 0}).has_value());
}

void test_planet_picking_agrees_with_core() {
    // A rough planet exposes the side walls of the columns. The flat mesh of a
    // wall dips below the exact shell along its lower edge (a chord of the
    // inner arc), so a hit there must still verify against the exact cell.
    ViewSettings s;
    s.planet = true;
    apply_planet_grid_defaults(s);
    s.config.tectonics.seed = 3;
    s.config.voxels.sea = procgen::SeaLevel::ocean_fraction(0.7);
    s.config.climate.grid_depth = 3;
    const Scene scene = build_scene(s);
    // The viewer's limits leave the planet's default grid as it is.
    EXPECT(scene.planet->params().grid.num_shells == s.num_shells);
    std::mt19937_64 rng(11);
    std::normal_distribution<double> g(0.0, 1.0);
    int hits = 0;
    int walls = 0;
    int failures = 0;
    for (int i = 0; i < 4000; ++i) {
        // Oblique rays from the camera distance aimed near the limb and the
        // centre, so both caps and walls get hit.
        const Vec3 eye = Vec3{g(rng), g(rng), g(rng)}.normalized() * 3.2;
        const Vec3 target = Vec3{g(rng), g(rng), g(rng)}.normalized() * 0.9;
        const auto hit = pick(scene, eye, target - eye);
        if (!hit) continue;
        ++hits;
        const SceneCell& c = scene.cells[hit->cell_index];
        const double r = hit->point.length();
        if (r < c.cell.r_outer - 1e-7) ++walls;
        if (!verify_pick(scene, *hit) && ++failures <= 5) {
            std::cerr << "  planet pick mismatch: cell " << c.cell.id.to_string() << " r=" << r << " shell ["
                      << c.cell.r_inner << ", " << c.cell.r_outer << "]\n";
        }
    }
    EXPECT(failures == 0);
    EXPECT(hits > 2000);
    EXPECT(walls > 20);  // the test must actually exercise the walls
}

void test_budget() {
    ViewSettings s;
    s.depth = 8;
    s.num_shells = 4;
    s.tessellation = 16;
    const Scene scene = build_scene(s);
    EXPECT(scene.tessellation_used < 16);
    EXPECT(scene.triangle_count() <= kTriangleBudget);

    s.depth = kMaxDepth;
    s.num_shells = kMaxShells;
    bool threw = false;
    try {
        (void)build_scene(s);
    } catch (const std::length_error&) {
        threw = true;
    }
    EXPECT(threw);
}

void test_edges_and_description() {
    const Scene scene = build_scene({});
    std::vector<Vec3> edges;
    append_cell_edges(scene.cells.back(), 3, edges);
    EXPECT(edges.size() % 2 == 0);
    EXPECT(edges.size() == 2u * (3 * 3 * 2 + 3));  // two caps of 3 arcs + 3 radial edges
    const auto lines = describe_cell(scene.cells.back(), scene);
    EXPECT(!lines.empty() && lines[0].find(scene.cells.back().cell.id.to_string()) != std::string::npos);
}

void test_planet() {
    ViewSettings s;
    s.planet = true;
    apply_planet_grid_defaults(s);
    s.depth = 5;
    s.num_shells = 24;
    s.config.climate.grid_depth = 3;  // a coarse climate keeps the many rebuilds quick
    Scene scene = build_scene(s);
    EXPECT(scene.planet != nullptr);
    EXPECT(!scene.cells.empty());
    // Only rock and water are drawn, and fewer cells than the full volume.
    EXPECT(scene.cells.size() < scene.total_cells);
    for (const SceneCell& c : scene.cells) {
        const procgen::Column& col = scene.planet->columns()[c.column];
        EXPECT(col.surface.id == c.cell.id.surface());
        EXPECT(col.material(c.cell.id.shell()) != procgen::Material::Air);
    }
    // Every column shows its top cell.
    EXPECT(scene.cells.size() >= scene.planet->columns().size());
    const auto lines = describe_cell(scene.cells.front(), scene);
    bool mentions_plate = false;
    for (const auto& line : lines) mentions_plate = mentions_plate || line.find("plate") != std::string::npos;
    EXPECT(mentions_plate);

    // Hiding the water exposes the sea floor; the cut shows the interior.
    s.show_water = false;
    for (const SceneCell& c : build_scene(s).cells) {
        EXPECT(scene.planet->columns()[c.column].material(c.cell.id.shell()) == procgen::Material::Rock);
    }
    s.cut = HemisphereCut::PositiveZ;
    EXPECT(build_scene(s).cells.size() > scene.cells.size() / 2);
    for (int m = 0; m < kColorModeCount; ++m) {
        s.color_mode = static_cast<ColorMode>(m);
        EXPECT(!build_scene(s).cells.empty());
    }

    // Changing only the sea reuses the terrain; changing anything else does not.
    s = scene.settings;
    s.config.voxels.sea = procgen::SeaLevel::ocean_fraction(0.8);
    const Scene flooded = build_scene(s, &scene);
    EXPECT(flooded.planet->ocean_fraction() > scene.planet->ocean_fraction());
    for (std::size_t i = 0; i < flooded.planet->columns().size(); ++i) {
        EXPECT(flooded.planet->columns()[i].rock_shells == scene.planet->columns()[i].rock_shells);
    }
    EXPECT(scene.planet->ocean_fraction() < 0.8);  // the previous planet is untouched
    EXPECT(same_terrain(planet_config(s), planet_config(scene.settings)));
    // The star system comes with the planet and does not touch the terrain.
    EXPECT(scene.star_system.has_value());
    s.config.star_system.semi_major_axis_au = 2.0;
    EXPECT(same_terrain(planet_config(s), planet_config(scene.settings)));
    s.config.star_system.eccentricity = 1.5;
    s.config.star_system.random = false;
    bool rejected = false;
    try {
        (void)build_scene(s, &scene);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    EXPECT(rejected);
    s.config.star_system = scene.settings.config.star_system;
    s.config.tectonics.seed += 1;
    EXPECT(!same_terrain(planet_config(s), planet_config(scene.settings)));

    // The climate comes with the planet and is reused while nothing changes.
    // Moving the sea changes the land, so the climate is solved again, from
    // the previous one (a quick spin-up).
    EXPECT(scene.climate != nullptr);
    EXPECT(build_scene(scene.settings, &scene).climate == scene.climate);
    s = scene.settings;
    s.config.voxels.sea = procgen::SeaLevel::ocean_fraction(0.8);
    const Scene wetter = build_scene(s, &scene);
    EXPECT(wetter.climate != scene.climate);
    EXPECT(wetter.climate->land_area() < scene.climate->land_area());
    s = scene.settings;
    s.config.climate.olr_a_wm2 = 190.0;
    EXPECT(same_terrain(planet_config(s), planet_config(scene.settings)));
    EXPECT(!same_climate(planet_config(s), planet_config(scene.settings)));
    const Scene warmer = build_scene(s, &scene);
    EXPECT(warmer.climate != scene.climate && warmer.planet != nullptr);
    EXPECT(warmer.climate->global_annual_mean_temperature() > scene.climate->global_annual_mean_temperature());

    // Climate colours follow the time; other modes are left alone.
    s = scene.settings;
    s.config.star_system.random = false;
    s.config.star_system.obliquity_deg = 40.0;
    // Grids this coarse need great rivers by default: ask for small ones too.
    s.config.rivers.river_min_discharge_m3s = 15.0;
    s.color_mode = ColorMode::Temperature;
    Scene seasonal = build_scene(s);
    const std::vector<std::uint8_t> winter = seasonal.colors;
    EXPECT(recolor_climate(seasonal, 0.5 * seasonal.climate->year_days()));
    EXPECT(seasonal.colors.size() == winter.size() && seasonal.colors != winter);
    EXPECT(recolor_climate(seasonal, 0.0));
    EXPECT(seasonal.colors == winter);
    s.color_mode = ColorMode::Terrain;
    Scene terrain = build_scene(s);
    EXPECT(!recolor_climate(terrain, 10.0));
    bool mentions_climate = false;
    for (const auto& line : describe_cell(seasonal.cells.front(), seasonal)) {
        mentions_climate = mentions_climate || line.find("climate") != std::string::npos;
    }
    EXPECT(mentions_climate);

    // Precipitation comes with the climate and follows it; the rain modes
    // change with the seasons (now) or not (per year).
    EXPECT(seasonal.precipitation != nullptr);
    EXPECT(build_scene(seasonal.settings, &seasonal).precipitation == seasonal.precipitation);
    s.color_mode = ColorMode::Rain;
    Scene rain = build_scene(s, &seasonal);
    EXPECT(rain.precipitation == seasonal.precipitation);
    EXPECT(rain_field(rain, ColorMode::Rain, 0.0).size() == rain.climate->cell_count());
    EXPECT(rain_field(rain, ColorMode::Ice, 0.0).empty());
    const std::vector<std::uint8_t> rain_then = rain.colors;
    EXPECT(recolor_climate(rain, 0.5 * rain.climate->year_days()));
    EXPECT(rain.colors != rain_then);
    s.color_mode = ColorMode::RainYear;
    Scene yearly = build_scene(s, &rain);
    const std::vector<std::uint8_t> year_colors = yearly.colors;
    EXPECT(recolor_climate(yearly, 0.5 * yearly.climate->year_days()));
    EXPECT(yearly.colors == year_colors);
    bool mentions_rain = false;
    for (const auto& line : describe_cell(rain.cells.front(), rain)) {
        mentions_rain = mentions_rain || line.find("mm/day") != std::string::npos;
    }
    EXPECT(mentions_rain);
    s.color_mode = ColorMode::Temperature;

    // Clouds: from the precipitation and the seed, in the air cells of the
    // planet's grid; they move with the time, and only a whole planet gets them.
    EXPECT(seasonal.clouds != nullptr && &seasonal.clouds->precipitation() == seasonal.precipitation.get());
    const CloudLayer& deck = seasonal.cloud_layer;
    const auto& planet_columns = seasonal.planet->columns();
    EXPECT(!deck.empty() && deck.across.size() == planet_columns.size());
    EXPECT(seasonal.planet_cells && seasonal.planet_cells->cloud_probes().size() == planet_columns.size());
    EXPECT(deck.tessellation == std::clamp(seasonal.settings.tessellation, 1, CloudLayer::kMaxTessellation));
    bool walls_meet = true;  // every edge has a column across it
    for (std::size_t c = 0; c < deck.across.size(); ++c) {
        for (const std::uint32_t n : deck.across[c]) walls_meet = walls_meet && n < deck.across.size() && n != c;
    }
    EXPECT(walls_meet);
    EXPECT(clouds_fit(seasonal.settings));
    Scene cloudy = seasonal;
    EXPECT(update_clouds(cloudy, 10.0, 10.0));
    const CloudLayer& now = cloudy.cloud_layer;
    EXPECT(now.colors.size() == now.vertex_count() * 4 && now.vertex_count() % 3 == 0 && now.vertex_count() > 0);
    // The clouds took over air cells of the planet, at several heights,
    // some of them under the highest peaks and some above them.
    const procgen::PlanetCells& field = *cloudy.planet_cells;
    const RadialLayers& radial = cloudy.planet->grid().layers();
    std::size_t covered = 0;
    std::uint32_t lowest = radial.num_shells(), highest = 0, peak = 0;
    bool in_air = true;
    for (std::size_t c = 0; c < field.column_count(); ++c) {
        peak = std::max(peak, planet_columns[c].rock_shells);
        const auto [first, end] = field.cloud_shells(c);
        if (first >= end) continue;
        ++covered;
        in_air = in_air && planet_columns[c].material(first) == procgen::Material::Air &&
                 cell_kind(cloudy, c, first) == procgen::CellKind::Cloud && end <= radial.num_shells();
        lowest = std::min(lowest, first);
        highest = std::max(highest, end);
    }
    EXPECT(covered > field.column_count() / 10 && covered < field.column_count() * 9 / 10);
    EXPECT(in_air && highest > lowest + 1 && lowest < peak && highest > peak);
    EXPECT(field.count(procgen::CellKind::Cloud) > covered);
    // Their faces lie on the grid's shell boundaries or in its walls.
    bool on_grid = true;
    for (std::size_t i = 0; i < now.positions.size(); i += 9) {
        const Vec3 n{now.normals[i], now.normals[i + 1], now.normals[i + 2]};
        const Vec3 p{now.positions[i], now.positions[i + 1], now.positions[i + 2]};
        if (std::abs(dot(n, p.normalized())) < 0.5) continue;  // a wall
        const double r = p.length();
        double nearest = 1.0;
        for (std::uint32_t k = 0; k <= radial.num_shells(); ++k) nearest = std::min(nearest, std::abs(radial.boundary(k) - r));
        on_grid = on_grid && nearest < 1e-5;
    }
    EXPECT(on_grid);
    const std::vector<float> clouds_then = now.positions;
    EXPECT(update_clouds(cloudy, 10.25, 10.25));
    EXPECT(cloudy.cloud_layer.positions != clouds_then);
    EXPECT(update_clouds(cloudy, 10.0, 10.0));
    EXPECT(cloudy.cloud_layer.positions == clouds_then);
    // The same clouds when only the colours change; other ones from another seed.
    EXPECT(rain.clouds == seasonal.clouds);
    ViewSettings reseeded = seasonal.settings;
    reseeded.config.clouds.lifetime_hours = 30.0;
    const Scene relooked = build_scene(reseeded, &seasonal);
    EXPECT(relooked.climate == seasonal.climate && relooked.clouds != seasonal.clouds);
    ViewSettings detailed = seasonal.settings;
    detailed.config.clouds.octaves = 3;
    const Scene redetailed = build_scene(detailed, &seasonal);
    EXPECT(redetailed.climate == seasonal.climate && redetailed.clouds != seasonal.clouds);
    EXPECT(redetailed.clouds->params().octaves == 3);
    ViewSettings cut = seasonal.settings;
    cut.cut = HemisphereCut::PositiveX;
    EXPECT(!clouds_fit(cut));
    EXPECT(cloud_color({0.0, 0.0, 0.0, {}}).a == 0);
    EXPECT(cloud_color({1.0, 1.0, 20.0, {}}).r < cloud_color({1.0, 1.0, 0.0, {}}).r);

    // Rivers: from the precipitation on this planet, kept when only their
    // looks or the colours change, redone for their own parameters. They
    // take over cells of the planet from depth 6 on, cut or not.
    EXPECT(seasonal.rivers != nullptr && seasonal.rivers->column_count() == seasonal.planet->columns().size());
    EXPECT(rain.rivers == seasonal.rivers && relooked.rivers == seasonal.rivers);
    Scene coarse = seasonal;
    EXPECT(seasonal.settings.depth < kRiverMinDepth && !rivers_fit(seasonal.settings));
    bool only_materials = true;
    for (const SceneCell& cell : coarse.cells) {
        const procgen::CellKind kind = cell_kind(coarse, cell.column, cell.cell.id.shell());
        only_materials = only_materials && (kind == procgen::CellKind::Rock || kind == procgen::CellKind::Sea ||
                                            kind == procgen::CellKind::SeaIce);
    }
    EXPECT(only_materials);
    // Without rivers the sea still freezes and thaws: the scene starts with
    // the sea ice of t = 0, and update_water() sets that of its time.
    const procgen::PlanetCells& coarse_cells = *coarse.planet_cells;
    std::size_t most_ice = coarse_cells.count(procgen::CellKind::SeaIce);
    const std::size_t sea_cells = coarse_cells.count(procgen::CellKind::Sea) + most_ice;
    bool white = true;
    for (int q = 1; q < 4; ++q) {
        const double t = 0.25 * q * coarse.climate->year_days();
        EXPECT(update_water(coarse, t) && coarse.water_time_days == t);
        const std::size_t frozen = coarse_cells.count(procgen::CellKind::SeaIce);
        EXPECT(coarse_cells.count(procgen::CellKind::Sea) + frozen == sea_cells);
        most_ice = std::max(most_ice, frozen);
        for (const SceneCell& cell : coarse.cells) {
            if (cell_kind(coarse, cell.column, cell.cell.id.shell()) != procgen::CellKind::SeaIce) continue;
            white = white && cell.color.r > 200 && cell.color.g > 200 && cell.color.b > 200;
        }
    }
    EXPECT(most_ice > 0 && white);
    ViewSettings fine = seasonal.settings;
    fine.depth = kRiverMinDepth;
    Scene wet = build_scene(fine);
    EXPECT(rivers_fit(wet.settings) && update_water(wet, 10.0) && wet.water_time_days == 10.0);
    std::size_t river_cells = 0, lake_cells = 0;
    bool coloured = true;
    for (const SceneCell& cell : wet.cells) {
        const procgen::CellKind kind = cell_kind(wet, cell.column, cell.cell.id.shell());
        if (kind == procgen::CellKind::River) ++river_cells;
        if (kind == procgen::CellKind::Lake) ++lake_cells;
        const Rgba expected = water_cell_color(wet, cell.column, kind, 10.0, cell.color);
        coloured = coloured && cell.color.r == expected.r && cell.color.g == expected.g && cell.color.b == expected.b;
    }
    EXPECT(river_cells > 0 && lake_cells > 0 && coloured);
    // A lake fills its column up to its level.
    bool lakes_fill = true;
    for (std::size_t c = 0; c < wet.planet->columns().size(); ++c) {
        if (wet.rivers->kind(c) != procgen::WaterKind::Lake) continue;
        const std::uint32_t top = wet.planet->columns()[c].rock_shells - 1;
        for (std::uint32_t shell = top; shell <= top + wet.rivers->lake_shells(c); ++shell) {
            lakes_fill = lakes_fill && cell_kind(wet, c, shell) == procgen::CellKind::Lake;
        }
        lakes_fill = lakes_fill && cell_kind(wet, c, top + wet.rivers->lake_shells(c) + 1) == procgen::CellKind::Air;
    }
    EXPECT(lakes_fill);
    ViewSettings dry = fine;
    dry.show_rivers = false;
    EXPECT(!rivers_fit(dry));
    // Hiding the rivers and showing them again keeps them, on their planet.
    const Scene hidden = build_scene(dry, &wet);
    const Scene shown = build_scene(fine, &hidden);
    EXPECT(hidden.rivers == wet.rivers && shown.rivers == wet.rivers);
    EXPECT(&shown.rivers->planet() == shown.planet.get());
    EXPECT(cell_kind(shown, wet.cells.front().column, wet.cells.front().cell.id.shell()) ==
           cell_kind(wet, wet.cells.front().column, wet.cells.front().cell.id.shell()));
    ViewSettings cut_fine = fine;
    cut_fine.cut = HemisphereCut::PositiveX;
    EXPECT(rivers_fit(cut_fine));
    ViewSettings fewer = seasonal.settings;
    fewer.config.rivers.river_min_discharge_m3s *= 4.0;
    const Scene sparse = build_scene(fewer, &seasonal);
    EXPECT(sparse.climate == seasonal.climate && sparse.rivers != seasonal.rivers);
    EXPECT(sparse.rivers->river_columns() < seasonal.rivers->river_columns());
    EXPECT(river_color(0.0, true).r > river_color(0.0, false).r);
    bool mentions_discharge = false;
    for (const SceneCell& cell : seasonal.cells) {
        if (seasonal.rivers->kind(cell.column) != procgen::WaterKind::River) continue;
        for (const auto& line : describe_cell(cell, seasonal)) {
            mentions_discharge = mentions_discharge || line.find("m3/s") != std::string::npos;
        }
        break;
    }
    EXPECT(mentions_discharge);

    // An ice age: the climate and the star are those after it; going on
    // continues the previous run (which is left untouched).
    s = seasonal.settings;
    s.glacial_kyr = 2.0;
    const Scene ice_age = build_scene(s, &seasonal);
    EXPECT(ice_age.glaciation != nullptr && ice_age.glaciation->years() == 2000.0);
    EXPECT(ice_age.climate == ice_age.glaciation->shared_climate());
    EXPECT(ice_age.precipitation == ice_age.glaciation->shared_precipitation());
    EXPECT(seasonal.glaciation == nullptr);
    // Its ice sheets lower the sea the rivers run to (whole shells; the
    // climate keeps the sea of the settings).
    const procgen::VoxelPlanet& before_ice = *ice_age.glaciation->planet();
    EXPECT(ice_age.planet->sea_level_km() <= before_ice.sea_level_km());
    EXPECT(std::abs(1000.0 * (ice_age.planet->sea_level_km() - before_ice.sea_level_km()) -
                    ice_age.glaciation->sea_level_change_m()) <= 500.0 * ice_age.planet->km_per_shell() + 1e-6);
    EXPECT(&ice_age.rivers->planet() == ice_age.planet.get());
    // Its ice sheets are cells over the land.
    const procgen::PlanetCells& ice_cells = *ice_age.planet_cells;
    EXPECT(ice_cells.climate() == ice_age.climate.get());
    bool sheets_match = true;
    for (std::size_t c = 0; c < ice_age.planet->columns().size(); ++c) {
        const auto [first, end] = ice_cells.ice_sheet_shells(c);
        const bool land = ice_age.planet->columns()[c].water_shells == 0;
        const double ice_m = ice_age.climate->land_ice_m(ice_age.climate->column_cell(c));
        sheets_match = sheets_match && (first == end || (land && ice_m > 0.0));
    }
    EXPECT(sheets_match);
    for (std::size_t c = 0; c < ice_age.planet->columns().size(); ++c) {
        const bool sea = ice_age.planet->columns()[c].water_shells > 0;
        EXPECT(sea == (ice_age.rivers->kind(c) == procgen::WaterKind::Sea));
    }
    s.glacial_kyr = 3.0;
    const Scene later = build_scene(s, &ice_age);
    EXPECT(later.glaciation->years() == 3000.0 && later.glaciation->history().size() == 4u);
    EXPECT(ice_age.glaciation->years() == 2000.0);
    EXPECT(build_scene(s, &later).climate == later.climate);
    // The star changes the climate, not the terrain; orbit and spin set by
    // hand as the seed drew them give the same star system.
    procgen::PlanetConfig heavier = planet_config(seasonal.settings);
    heavier.star_system.star_mass_solar = 1.5;
    EXPECT(same_terrain(planet_config(seasonal.settings), heavier));
    EXPECT(!same_climate(planet_config(seasonal.settings), heavier));
    {
        const procgen::PlanetConfig base = planet_config(seasonal.settings);
        procgen::StarSystemParams fixed = procgen::resolve_star_system(base.star_system, base.tectonics.seed);
        fixed.random = false;
        const procgen::StarSystem drawn(base.star_system, base.tectonics.seed), kept(fixed, base.tectonics.seed);
        EXPECT(std::abs(drawn.params().obliquity_deg - kept.params().obliquity_deg) < 1e-12);
        EXPECT(std::abs(drawn.params().eccentricity - kept.params().eccentricity) < 1e-12);
        EXPECT(std::abs(drawn.year_days() - kept.year_days()) < 1e-9);
    }

    // Climate parameters keep the terrain and solve the climate again; a
    // coarser climate mesh carries its own clouds and rivers.
    {
        ViewSettings coarser = seasonal.settings;
        coarser.config.climate.grid_depth = seasonal.climate->mesh_depth() - 1;
        coarser.config.climate.diffusion_wm2k += 0.1;
        EXPECT(same_terrain(planet_config(seasonal.settings), planet_config(coarser)));
        const Scene recast = build_scene(coarser, &seasonal);
        EXPECT(recast.climate != seasonal.climate && recast.climate->mesh_depth() == seasonal.climate->mesh_depth() - 1);
        EXPECT(recast.precipitation->cell_count() == recast.climate->cell_count());
        EXPECT(recast.clouds != seasonal.clouds && recast.rivers != seasonal.rivers);
        EXPECT(recast.rivers->column_count() == recast.planet->columns().size());
    }

    // Rain parameters keep the terrain and solve the climate again.
    procgen::PlanetConfig drier = planet_config(seasonal.settings);
    drier.precipitation.soil_capacity_mm *= 0.5;
    EXPECT(same_terrain(planet_config(seasonal.settings), drier));
    EXPECT(!same_climate(planet_config(seasonal.settings), drier));

    // Relief parameters give another terrain.
    procgen::PlanetConfig higher = planet_config(seasonal.settings);
    higher.tectonics.relief.collision_height_km += 1.0;
    EXPECT(!same_terrain(planet_config(seasonal.settings), higher));
    procgen::PlanetConfig rougher = planet_config(seasonal.settings);
    rougher.tectonics.roughness_km += 0.5;
    EXPECT(!same_terrain(planet_config(seasonal.settings), rougher));

    // Glacial parameters run the ice age again from the start; without an
    // ice age they do not touch the climate.
    procgen::PlanetConfig melt = planet_config(s);
    melt.glacial.melt_m_per_degree_day *= 2.0;
    EXPECT(!same_climate(planet_config(s), melt) && same_climate(planet_config(s), melt, false));
    ViewSettings faster = s;
    faster.config.glacial.melt_m_per_degree_day *= 2.0;
    const Scene remelted = build_scene(faster, &later);
    EXPECT(remelted.glaciation != later.glaciation && remelted.glaciation->years() == 3000.0);
    ViewSettings no_ice = seasonal.settings;
    no_ice.config.glacial.cycles.obliquity_amplitude_deg += 1.0;
    EXPECT(build_scene(no_ice, &seasonal).climate == seasonal.climate);
    s.glacial_kyr = 0.0;
    EXPECT(build_scene(s, &later).glaciation == nullptr);
    bool mentions_sheet = false;
    for (const auto& line : describe_cell(later.cells.front(), later)) {
        mentions_sheet = mentions_sheet || line.find("ice sheet") != std::string::npos ||
                         line.find("sea ice") != std::string::npos;
    }
    EXPECT(mentions_sheet);
}

}  // namespace

int main() {
    test_planet();
    test_counts_and_filters();
    test_kites_and_pairs();
    test_picking_agrees_with_core();
    test_planet_picking_agrees_with_core();
    test_budget();
    test_edges_and_description();
    if (g_failures == 0) {
        std::cout << "viewer scene tests passed\n";
        return EXIT_SUCCESS;
    }
    std::cout << g_failures << " viewer scene check(s) failed\n";
    return EXIT_FAILURE;
}
