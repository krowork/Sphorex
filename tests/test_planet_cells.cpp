// Tests of the ice, clouds and rain in the cells of the planet.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::clouds;
using namespace sphorex::surface;
using namespace sphorex::star;
using namespace sphorex::procgen;
using namespace sphorex_test;

namespace {

/// The clouds over every column of the cells, with their rain, on day 40.
std::vector<CloudField::Sample> clouds_of_day_40(const PlanetCells& cells) {
    const CloudField& clouds = *test_clouds();
    const CloudField::Frame at40 = clouds.frame(40.0);
    std::vector<CloudField::Sample> rain_samples;
    for (const CloudField::Probe& at : cells.cloud_probes()) rain_samples.push_back(clouds.sample(at, at40));
    return rain_samples;
}

/// The test clouds with their bases let down to the ground, for fogs.
std::shared_ptr<const CloudField> clouds_on_the_ground() {
    CloudParams params = test_clouds()->params();
    params.lowest_base_km = 0.0;
    return std::make_shared<const CloudField>(test_world().climate, params, 42);
}

/// A column whose ground is a little over the land and sea around it, where
/// clouds_on_the_ground() of saturated air touch it.
std::size_t foggy_column(const PlanetCells& cells) {
    const VoxelPlanet& planet = *test_world().planet;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        std::uint32_t ground = 0;
        while (planet.material(planet.columns()[c], ground) != Material::Air) ++ground;
        const double over = planet.terrain().boundary_elevation_km(ground) - planet.sea_level_km() -
                            test_clouds()->ground_km(cells.cloud_probes()[c]);
        if (over > 0.0 && over < 0.3) return c;
    }
    throw std::runtime_error("no foggy column");
}

/// A clear sky over every column but this one, under a low cloud of this
/// much water that rains this much.
std::vector<CloudField::Sample> fog_over(std::size_t column, const PlanetCells& cells, double rain_mm_day,
                                         double water_mm = 0.1) {
    std::vector<CloudField::Sample> fog(cells.column_count());
    fog[column] = cloud_sample(1.0, 1.0, water_mm, 1.0);
    fog[column].rain_mm_day = rain_mm_day;
    return fog;
}

/// The water of a fog_over() the column that takes a single cell (how deep a
/// fog is depends on the cells' heights there).
double one_cell_fog_mm(std::size_t column, const PlanetCells& cells) {
    double water = 0.1;
    for (int i = 0; i < 12; ++i, water *= 0.5) {
        const auto [first, end] = cells.cloud_cells(fog_over(column, cells, 0.1, water), 40.0).shells[column];
        if (end == first + 1) return water;
    }
    throw std::runtime_error("no fog of a single cell");
}

}  // namespace

TEST_CASE(planet_cells_ice) {
    const auto planet = std::make_shared<const VoxelPlanet>(climate_test_planet(0.7));
    const StarSystem earth(fixed_star_system());
    const ClimateMap open(*planet, earth, ClimateParams{});
    // Ice sheets 2 km thick on the land of the mostly dry mesh cells.
    std::vector<double> sheet(open.cell_count(), 0.0);
    for (MeshCellIndex i{0}; i < sheet.size(); ++i) {
        if (open.land_fraction(i) > 0.5) sheet[i] = 2000.0;
    }
    const auto m = std::make_shared<const ClimateMap>(*planet, earth, ClimateParams{},
                                                     ClimateInputs{.warm_start = &open, .land_ice_m = sheet});
    PlanetCells cells(planet, nullptr, nullptr, m);
    CHECK(cells.climate() == m.get());
    const auto& cols = planet->columns();
    const RadialLayers& layers = planet->grid().layers();
    std::size_t iced = 0;
    for (ColumnIndex c{0}; c < cols.size(); ++c) {
        const auto [first, end] = cells.ice_sheet_shells(c);
        const double ice_m = planet->water_shells(cols[c]) > 0 ? 0.0 : m->land_ice_m(m->column_cell(c));
        if (ice_m == 0.0) {
            CHECK(first == end);
            continue;
        }
        if (first == end) continue;
        ++iced;
        // On the ground, up to the top of the ice.
        CHECK(first == cols[c].rock_shells && cells.kind(c, first - 1) == CellKind::Rock);
        for (std::uint32_t s = first; s < end; ++s) CHECK(cells.kind(c, s) == CellKind::IceSheet);
        CHECK(end == cells.num_shells() || cells.kind(c, end) == CellKind::Air);
        const auto [ri, ro] = layers.shell_interval(end - 1);
        CHECK(0.5 * (ri + ro) < planet->terrain().radius_of(cols[c].terrain.elevation_km + 2.0));
    }
    CHECK(iced > 0 && cells.count(CellKind::IceSheet) >= iced);

    // The sea ice freezes the top sea cell where it covers the sea, and
    // thaws with the seasons.
    CHECK(cells.count(CellKind::SeaIce) == 0);
    const std::size_t sea = cells.count(CellKind::Sea);
    std::size_t most = 0;
    double t_most = 0.0;
    for (int k = 0; k < 4; ++k) {
        const double t = 0.25 * k * m->year_days();
        cells.set_sea_ice(t);
        const std::size_t frozen = cells.count(CellKind::SeaIce);
        CHECK(cells.count(CellKind::Sea) + frozen == sea);
        if (frozen > most) most = frozen, t_most = t;
        for (ColumnIndex c{0}; c < cols.size(); c += 5) {
            const std::uint32_t shell = cells.sea_ice_shell(c);
            const bool covered = planet->water_shells(cols[c]) > 0 &&
                                 m->sea_ice_cover(m->sea_ice_thickness(t, c)) >= PlanetCells::kMinSeaIceCover;
            CHECK(covered == (shell < cells.num_shells()));
            if (covered) {
                CHECK(shell + 1 == planet->sea_shells());
                CHECK(cells.kind(c, shell) == CellKind::SeaIce && cells.kind(c, shell + 1) == CellKind::Air);
            }
        }
    }
    CHECK(most > 0);
    // In two halves, from an open sea to the season of most ice (on some
    // planets the ice hardly changes with the seasons): the first changes
    // nothing, and toggling twice undoes it.
    cells.clear_sea_ice();
    const std::size_t before = cells.count(CellKind::SeaIce);
    const std::vector<std::uint32_t> changes = cells.sea_ice_changes(t_most);
    CHECK(!changes.empty() && cells.count(CellKind::SeaIce) == before);
    cells.toggle_sea_ice(changes);
    CHECK(cells.sea_ice_changes(t_most).empty());
    cells.toggle_sea_ice(changes);
    CHECK(cells.count(CellKind::SeaIce) == before);
    CHECK(info(CellKind::SeaIce).changes && !info(CellKind::IceSheet).changes && info(CellKind::IceSheet).opaque);
    cells.clear_sea_ice();
    CHECK(cells.count(CellKind::SeaIce) == 0 && cells.count(CellKind::Sea) == sea);

    // Without a climate there is no ice; a climate of another grid is refused.
    PlanetCells bare(planet);
    CHECK(bare.count(CellKind::IceSheet) == 0);
    CHECK_THROWS(bare.set_sea_ice(0.0));
    VoxelTerrainParams coarser = planet->terrain().params();
    coarser.grid.depth = 5;
    const auto other = std::make_shared<const VoxelPlanet>(TectonicPlanet(TectonicParams{}), coarser, planet->sea());
    CHECK_THROWS(PlanetCells(other, nullptr, nullptr, m));
}

TEST_CASE(planet_cells_clouds) {
    const VoxelPlanet& planet = *test_world().planet;
    const CloudField& clouds = *test_clouds();
    PlanetCells cells(test_world().planet, nullptr, test_clouds());
    // The clouds take over air cells of the planet, from their base up, and
    // give them back.
    CHECK(cells.cloud_probes().size() == planet.columns().size());
    const std::size_t air = cells.count(CellKind::Air);
    cells.set_clouds(cells.cloud_cells(40.0, 40.0));
    CHECK(cells.count(CellKind::Cloud) > 0 && cells.count(CellKind::Air) + cells.count(CellKind::Cloud) +
                                                  cells.count(CellKind::Rain) + cells.count(CellKind::Snow) == air);
    std::size_t cloudy = 0;
    bool in_air = true;
    std::uint32_t low = cells.num_shells(), high = 0;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        const auto [first, end] = cells.cloud_shells(c);
        if (first >= end) continue;
        ++cloudy;
        CHECK(cells.cloud(c).cover >= PlanetCells::kMinCloudCover);
        in_air = in_air && planet.material(planet.columns()[c], first) == Material::Air &&
                 cells.kind(c, first) == CellKind::Cloud;
        in_air = in_air && (end == cells.num_shells() || cells.kind(c, end) == CellKind::Air ||
                            cells.high_cloud_shells(c)[0] == end);
        low = std::min(low, first);
        high = std::max(high, end);
    }
    CHECK(in_air && cloudy > cells.column_count() / 10 && high > low + 2);
    // Each cloud lies above its condensation level over the land or sea
    // around, most of them off the ground, and under the tropopause.
    const RadialLayers& layers = planet.grid().layers();
    bool above_base = true, under_top = true;
    std::size_t lifted = 0;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        const auto [first, end] = cells.cloud_shells(c);
        if (first >= end) continue;
        std::uint32_t ground = 0;
        while (planet.material(planet.columns()[c], ground) != Material::Air) ++ground;
        const double around = planet.sea_level_km() + clouds.ground_km(cells.cloud_probes()[c]);
        above_base = above_base && first >= ground &&
                     layers.boundary(first) >= planet.terrain().radius_of(around + clouds.genera().local_base_km(cells.cloud(c))) - 1e-12;
        under_top = under_top && layers.boundary(end - 1) <
                                     planet.terrain().radius_of(planet.sea_level_km() + clouds.params().tropopause_km);
        if (first > ground) ++lifted;
    }
    CHECK(above_base && under_top && lifted > cloudy / 2);
    // They rise from their edges: no top is more than a step over a cloudy
    // neighbour's, or over its own base next to clear sky, unless it is the
    // cloud's only cell (see also planet_cells_wide_clouds_heap_up).
    const std::uint32_t step = cells.cloud_step_shells();
    bool heaps = step >= 1;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        const auto [first, end] = cells.cloud_shells(c);
        if (first >= end) continue;
        const std::uint32_t base = cells.falling(c) != CellKind::Air ? first - 1 : first;
        if (end == first + 1) continue;
        for (const std::uint32_t n : planet.columns()[c].neighbors) {
            const auto [nf, ne] = cells.cloud_shells(n);
            const bool clear = nf >= ne && cells.falling(n) == CellKind::Air;
            heaps = heaps && end <= (clear ? base : ne) + step;
        }
    }
    CHECK(heaps);
    // The high clouds lie over the others, at least as high as their own
    // base, under the tropopause; some over other clouds, some over clear sky.
    std::size_t high_columns = 0, over_clouds = 0;
    bool high_right = true;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        const auto [first, end] = cells.high_cloud_shells(c);
        if (first >= end) continue;
        ++high_columns;
        const auto [low_first, low_end] = cells.cloud_shells(c);
        if (low_first < low_end) ++over_clouds;
        const double around = planet.sea_level_km() + clouds.ground_km(cells.cloud_probes()[c]);
        high_right = high_right && cells.cloud(c).high_cover >= PlanetCells::kMinCloudCover &&
                     (low_first >= low_end || first >= low_end) && planet.material(planet.columns()[c], first) == Material::Air &&
                     layers.boundary(first) >= planet.terrain().radius_of(around + clouds.genera().high_base_km(cells.cloud(c))) - 1e-12 &&
                     layers.boundary(end - 1) < planet.terrain().radius_of(planet.sea_level_km() + clouds.params().tropopause_km);
        for (std::uint32_t s = first; s < end; ++s) high_right = high_right && cells.kind(c, s) == CellKind::Cloud;
    }
    CHECK(high_right && high_columns > cells.column_count() / 20 && over_clouds > 0 && over_clouds < high_columns);
    CHECK(info(CellKind::Cloud).phase == Phase::Gas && !info(CellKind::Cloud).opaque && info(CellKind::Cloud).changes);
    CHECK(info(CellKind::Rock).opaque && std::string(to_string(CellKind::Lake)) == "lake");
    cells.clear_clouds();
    CHECK(cells.count(CellKind::Cloud) == 0 && cells.count(CellKind::Rain) == 0 && cells.count(CellKind::Air) == air);
}

TEST_CASE(planet_cells_peaks_stand_above_low_clouds) {
    // Under an overcast sky of the lowest, thin clouds, the columns whose
    // ground is over the clouds' top have none; all the others have.
    const VoxelPlanet& planet = *test_world().planet;
    const CloudField& clouds = *test_clouds();
    PlanetCells cells(test_world().planet, nullptr, test_clouds());
    const CloudField::Sample thin = cloud_sample(1.0, 1.0, 0.02, 1.0);
    const PlanetCells::CloudCells low =
        cells.cloud_cells(std::vector<CloudField::Sample>(cells.column_count(), thin), 40.0);
    std::size_t peaks = 0;
    bool right = true;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        std::uint32_t ground = 0;
        while (planet.material(planet.columns()[c], ground) != Material::Air) ++ground;
        const double top = planet.sea_level_km() + clouds.ground_km(cells.cloud_probes()[c]) +
                           clouds.genera().local_base_km(thin) + clouds.genera().cloud_depth_km(thin);
        const bool peak = planet.terrain().boundary_elevation_km(ground) >= top;
        if (peak) ++peaks;
        right = right && peak == (low.shells[c][0] >= low.shells[c][1]);
    }
    CHECK(right && peaks > 0 && peaks < cells.column_count() / 20);
    cells.set_clouds(low);
    CHECK(cells.count(CellKind::Cloud) >= cells.column_count() - peaks);
}

TEST_CASE(planet_cells_rain) {
    const VoxelPlanet& planet = *test_world().planet;
    const std::shared_ptr<const ClimateMap>& m = test_world().climate.shared_map();
    const std::shared_ptr<const Precipitation>& pr = test_world().climate.shared_precipitation();
    const CloudField& clouds = *test_clouds();
    // Rain falls from the cloud's lowest cell to the ground or water, where
    // there is enough of it; as snow where it is cold, which takes a climate.
    PlanetCells wet_cells(test_world().planet, nullptr, test_clouds(), test_world().climate.shared_map());
    const std::size_t dry_air = wet_cells.count(CellKind::Air);
    std::vector<CloudField::Sample> dry_samples = clouds_of_day_40(wet_cells);
    for (CloudField::Sample& s : dry_samples) s.rain_mm_day = 0.0;
    const PlanetCells::CloudCells dry = wet_cells.cloud_cells(dry_samples, 40.0);  // the same clouds, without rain
    const auto& dry_shells = dry.shells;
    wet_cells.set_clouds(wet_cells.cloud_cells(40.0, 40.0));
    std::size_t raining = 0, snowing = 0;
    bool falls = true, right_kind = true, enough = true;
    for (ColumnIndex c{0}; c < wet_cells.column_count(); ++c) {
        const CellKind what = wet_cells.falling(c);
        const auto [first, end] = wet_cells.rain_shells(c);
        const bool wanted = dry_shells[c][0] < dry_shells[c][1] &&
                            clouds.genera().local_rain_mm_day(wet_cells.cloud(c)) >= CloudParams{}.rain_from_mm_day;
        enough = enough && wanted == (what != CellKind::Air);
        if (what == CellKind::Air) {
            falls = falls && first == end;
            continue;
        }
        ++(what == CellKind::Snow ? snowing : raining);
        falls = falls && first < end && end == wet_cells.cloud_shells(c)[0] &&
                wet_cells.cloud_shells(c)[1] == dry_shells[c][1] && end == dry_shells[c][0] + 1 &&
                first > 0 && planet.material(planet.columns()[c], first - 1) != Material::Air;
        for (std::uint32_t s = first; s < end; ++s) falls = falls && wet_cells.kind(c, s) == what;
        const double surface_c = m->surface_temperature(40.0, c) + wet_cells.cloud(c).warmth_k;
        right_kind = right_kind && (what == CellKind::Snow) == (surface_c < pr->params().snow.snow_temperature_c);
    }
    CHECK(falls && right_kind && enough);
    CHECK(raining > 0 && snowing > 0 && raining + snowing < wet_cells.column_count() / 2);
    CHECK(wet_cells.count(CellKind::Rain) >= raining && wet_cells.count(CellKind::Snow) >= snowing);
    CHECK(info(CellKind::Rain).phase == Phase::Gas && !info(CellKind::Rain).opaque && info(CellKind::Snow).changes);
    // The rain goes with the clouds it fell from.
    wet_cells.set_clouds(dry);
    CHECK(wet_cells.count(CellKind::Rain) == 0 && wet_cells.count(CellKind::Snow) == 0);
    wet_cells.clear_clouds();
    CHECK(wet_cells.count(CellKind::Air) == dry_air);
}

TEST_CASE(planet_cells_rain_takes_the_lowest_cloud_cell) {
    PlanetCells wet_cells(test_world().planet, nullptr, clouds_on_the_ground(), test_world().climate.shared_map());
    const std::size_t column = foggy_column(wet_cells);
    const std::size_t dry_air = wet_cells.count(CellKind::Air);
    // A cloud that rains gives it its lowest cell, even on the ground and its
    // only one; a drizzle takes none.
    std::vector<CloudField::Sample> deep = fog_over(column, wet_cells, 0.1);
    deep[column].cloud_water_mm = 2.0;
    const PlanetCells::CloudCells drizzle = wet_cells.cloud_cells(deep, 40.0);
    const auto [floor, top] = drizzle.shells[column];
    CHECK(drizzle.falling[column] == CellKind::Air && floor + 1 < top);
    deep[column].rain_mm_day = 10.0;
    const PlanetCells::CloudCells pouring = wet_cells.cloud_cells(deep, 40.0);
    CHECK(pouring.falling[column] != CellKind::Air &&
          pouring.shells[column][0] == floor + 1 && pouring.shells[column][1] == top);
    const double thin = one_cell_fog_mm(column, wet_cells);
    const PlanetCells::CloudCells fog = wet_cells.cloud_cells(fog_over(column, wet_cells, 0.1, thin), 40.0);
    CHECK(fog.shells[column][0] == floor && fog.shells[column][1] == floor + 1);
    const PlanetCells::CloudCells all_rain = wet_cells.cloud_cells(fog_over(column, wet_cells, 10.0, thin), 40.0);
    CHECK(all_rain.shells[column][0] == all_rain.shells[column][1]);
    wet_cells.set_clouds(all_rain);
    CHECK(wet_cells.kind(column, floor) == all_rain.falling[column] && all_rain.falling[column] != CellKind::Air);
    CHECK(wet_cells.count(CellKind::Cloud) == 0 && wet_cells.count(CellKind::Air) == dry_air - 1);
    wet_cells.clear_clouds();
    CHECK(wet_cells.count(CellKind::Air) == dry_air);
}

TEST_CASE(planet_cells_clouds_of_a_moment) {
    PlanetCells cells(test_world().planet, nullptr, test_clouds(), test_world().climate.shared_map());
    // The samples, cells and rain of every column, as worked out one by one;
    // nothing changes until they are set.
    const std::size_t air = cells.count(CellKind::Air);
    const PlanetCells::CloudCells moment = cells.cloud_cells(40.0, 40.0);
    CHECK(cells.count(CellKind::Air) == air);
    const std::vector<CloudField::Sample> samples = clouds_of_day_40(cells);
    const PlanetCells::CloudCells sampled = cells.cloud_cells(samples, 40.0);
    CHECK(moment.shells == sampled.shells && moment.falling == sampled.falling);
    bool same = moment.samples.size() == samples.size();
    for (std::size_t c = 0; same && c < samples.size(); ++c) {
        same = moment.samples[c].cover == samples[c].cover && moment.samples[c].rain_mm_day == samples[c].rain_mm_day;
    }
    CHECK(same);
    cells.set_clouds(moment);
    CHECK(cells.count(CellKind::Cloud) > 0 && cells.count(CellKind::Air) < air);
    // Over other clouds, they leave the same cells as over a clear sky.
    PlanetCells moved = cells;
    moved.set_clouds(moved.cloud_cells(43.0, 43.0));
    bool other = false;
    for (std::size_t c = 0; c < cells.column_count(); ++c) other = other || moved.cloud_shells(c) != cells.cloud_shells(c);
    CHECK(other);
    moved.set_clouds(moment);
    bool same_cells = true;
    for (std::size_t c = 0; c < cells.column_count(); ++c) {
        for (std::uint32_t s = 0; s < cells.num_shells(); ++s) {
            same_cells = same_cells && moved.kind(c, s) == cells.kind(c, s);
        }
    }
    for (int k = 0; k < kCellKindCount; ++k) {
        same_cells = same_cells && moved.count(static_cast<CellKind>(k)) == cells.count(static_cast<CellKind>(k));
    }
    CHECK(same_cells);
    moved.clear_clouds();
    CHECK(moved.count(CellKind::Air) == air);
    CHECK_THROWS(PlanetCells(test_world().planet).cloud_cells(40.0, 40.0));  // no clouds
}

TEST_CASE(planet_cells_wide_clouds_heap_up) {
    // A cloud far wider than a step and deeper than one rises in its middle
    // more than a step over its edge: the deepest sample of test_clouds(),
    // made thick and spread over a cap of the sky, over test_world()'s planet
    // on a finer grid. (On its own coarse grid a step is about as deep as
    // the sky, and its clouds are seldom wide and deep enough by themselves.)
    VoxelTerrainParams fine;
    fine.grid.depth = 8;
    fine.grid.num_shells = 24;
    const auto finer =
        std::make_shared<const VoxelPlanet>(TectonicPlanet(TectonicParams{}), fine, SeaLevel::ocean_fraction(0.7));
    const VoxelPlanet& planet = *finer;
    const CloudField& clouds = *test_clouds();
    const PlanetCells cells(finer, nullptr, test_clouds());
    const CloudField::Frame frame = clouds.frame(40.0);
    const auto& probes = cells.cloud_probes();
    std::vector<CloudField::Sample> samples(probes.size());
    std::size_t deepest = 0;
    double depth = -1.0;
    for (std::size_t c = 0; c < probes.size(); ++c) {
        samples[c] = clouds.sample(probes[c], frame);
        if (samples[c].cover < 0.5) continue;
        const double base = clouds.genera().local_base_km(samples[c]);
        if (clouds.genera().top_km(samples[c], base) - base > depth) {
            depth = clouds.genera().top_km(samples[c], base) - base;
            deepest = c;
        }
    }
    CloudField::Sample thick = samples[deepest];
    thick.cover = thick.cell_cover = 1.0;
    thick.thickness = thick.puff = 2.0;
    thick.high_cover = thick.high_cell_cover = 0.0;
    thick.rain_mm_day = 0.0;
    const Vec3 centre = planet.columns()[deepest].surface.tri.vertex_centroid().normalized();
    std::size_t inside = 0;
    for (ColumnIndex c{0}; c < probes.size(); ++c) {
        const bool in_cap = dot(planet.columns()[c].surface.tri.vertex_centroid().normalized(), centre) > std::cos(0.6);
        CloudField::Sample& s = samples[c];
        if (in_cap) {
            s = thick;
            ++inside;
        } else {
            s.cover = s.cell_cover = s.high_cover = s.high_cell_cover = 0.0;
        }
    }
    const PlanetCells::CloudCells cap = cells.cloud_cells(samples, 40.0);
    const std::uint32_t step = cells.cloud_step_shells();
    std::size_t tall = 0;
    for (ColumnIndex c{0}; c < probes.size(); ++c) {
        const auto [first, end] = cap.shells[c];
        if (first >= end) continue;
        if (end > first + step) ++tall;
    }
    CHECK(inside > 500 && tall > inside / 2);
}

TEST_CASE(planet_cells_fresh_water_freezes) {
    const TestWorld& w = test_world();
    RiverParams params;
    params.river_min_discharge_m3s = 15.0;  // small rivers too, on this coarse grid
    const auto rivers = std::make_shared<const Rivers>(w.planet, w.climate, params);
    const PlanetCells cells(w.planet, rivers, nullptr, w.climate.shared_map());
    const PlanetCells no_climate(w.planet, rivers);
    // Through the year, so that some freeze and some do not on any planet.
    std::size_t frozen = 0, open = 0;
    bool right = true;
    for (int quarter = 0; quarter < 4; ++quarter) {
        const double t = 20.0 + 0.25 * quarter * w.climate.map().year_days();
        for (ColumnIndex c{0}; c < cells.column_count(); ++c) {
            const bool fresh = rivers->kind(c) == WaterKind::River || rivers->kind(c) == WaterKind::Lake;
            const bool cold = w.climate.map().surface_temperature(t, c) < PlanetCells::kFreshWaterFreezingC;
            right = right && cells.fresh_water_frozen(t, c) == (fresh && cold) && !no_climate.fresh_water_frozen(t, c);
            if (fresh) ++(cold ? frozen : open);
        }
    }
    CHECK(right && frozen > 0 && open > 0);
}

TEST_CASE(planet_cells_reject_misplaced_clouds) {
    PlanetCells cells(test_world().planet, nullptr, clouds_on_the_ground(), test_world().climate.shared_map());
    const std::size_t column = foggy_column(cells);
    CHECK_THROWS(cells.cloud_cells(std::vector<CloudField::Sample>(3), 40.0));
    CHECK_THROWS(cells.set_clouds({}));
    const PlanetCells::CloudCells low = cells.cloud_cells(fog_over(column, cells, 0.1), 40.0);
    PlanetCells::CloudCells bad = low;
    bad.falling[column] = CellKind::Rain;
    CHECK_THROWS(cells.set_clouds(bad));  // no room under the cloud
    bad.falling[column] = CellKind::Rock;
    CHECK_THROWS(cells.set_clouds(bad));
    bad.falling.resize(3);
    CHECK_THROWS(cells.set_clouds(bad));
    bad = low;
    bad.shells[column] = {0u, 1u};  // in the rock
    CHECK_THROWS(cells.set_clouds(bad));
    bad = low;
    bad.high[column] = {low.shells[column][0], low.shells[column][1] + 1};  // in the cloud
    CHECK_THROWS(cells.set_clouds(bad));
    bad.high[column] = {0u, 1u};  // in the rock
    CHECK_THROWS(cells.set_clouds(bad));
    bad.high.resize(3);
    CHECK_THROWS(cells.set_clouds(bad));
    CHECK(cells.count(CellKind::Cloud) == 0);
    cells.set_clouds(low);
    CHECK(cells.count(CellKind::Cloud) == low.shells[column][1] - low.shells[column][0]);
}

TEST_CASE(planet_cells_tell_what_the_storms_do_to_a_column) {
    const PlanetCells cells(test_world().planet, nullptr, test_clouds());
    const clouds::CloudField::Weather weather = test_clouds()->weather(40.0, 40.0);
    // Without storms, or without clouds, the weather is the model's.
    const clouds::CloudField::StormEffect calm = cells.storm_effect(ColumnIndex{3}, std::nullopt);
    CHECK(calm.rain == 1.0 && calm.warmth_k == 0.0);
    CHECK(PlanetCells(test_world().planet).storm_effect(ColumnIndex{3}, weather).rain == 1.0);
    // With them, that of the storms at the column's centre.
    for (ColumnIndex c{0}; c < cells.cloud_probes().size(); c += 997) {
        const clouds::CloudField::StormEffect e = cells.storm_effect(c, weather);
        const clouds::CloudField::Probe& at = cells.cloud_probes()[c];
        CHECK(e.rain == clouds::CloudField::at(at, weather.rain) &&
              e.warmth_k == clouds::CloudField::at(at, weather.warmth_k));
    }
}
