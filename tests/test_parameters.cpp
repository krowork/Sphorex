// Tests of the named parameters.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <cstddef>
#include <memory>
#include <sstream>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::surface;
using namespace sphorex::star;
using namespace sphorex::procgen;
using namespace sphorex_test;

TEST_CASE(parameters_round_trip) {
    PlanetConfig config;
    set_parameter(config, "seed", "99");
    set_parameter(config, "relief.trench_depth_km = 8.5");
    set_parameter(config, "grid.depth=6");
    set_parameter(config, "fit_elevation_range", "false");
    set_parameter(config, "sea.mode", "ocean_fraction");
    set_parameter(config, "sea.value", "0.7");
    set_parameter(config, "orbit.random", "false");
    set_parameter(config, "spin.obliquity_deg", "31.5");
    set_parameter(config, "climate.olr_a_wm2", "195.5");
    set_parameter(config, "glacial.step_years", "500");
    set_parameter(config, "cycles.obliquity_kyr", "50");
    set_parameter(config, "glacial.snowfall_from_precipitation", "false");
    set_parameter(config, "precip.condensation_humidity", "0.85");
    set_parameter(config, "clouds.lifetime_hours", "30");
    CHECK(config.tectonics.seed == 99u);
    CHECK(!config.star_system.random);
    CHECK(config.star_system.obliquity_deg == 31.5);
    CHECK(config.climate.olr_a_wm2 == 195.5);
    CHECK(config.glacial.step_years == 500.0);
    CHECK(config.glacial.cycles.obliquity_kyr == 50.0);
    CHECK(!config.glacial.snowfall_from_precipitation);
    CHECK(config.precipitation.condensation_humidity == 0.85);
    CHECK(config.clouds.lifetime_hours == 30.0);
    CHECK(config.tectonics.relief.trench_depth_km == 8.5);
    CHECK(config.columns.depth == 6);
    CHECK(!config.columns.fit_elevation_range);
    CHECK(config.sea.mode == SeaLevel::Mode::OceanFraction);

    std::stringstream file;
    save_parameters(config, file);
    PlanetConfig loaded;
    load_parameters(loaded, file);
    const auto a = list_parameters(config);
    const auto b = list_parameters(loaded);
    CHECK(a.size() == b.size() && a.size() > 50u);
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) CHECK(a[i].name == b[i].name && a[i].value == b[i].value);

    CHECK_THROWS(set_parameter(config, "no_such_parameter", "1"));
    CHECK_THROWS(set_parameter(config, "plate_count", "twelve"));
    CHECK_THROWS(set_parameter(config, "plate_count", "12abc"));
    CHECK_THROWS(set_parameter(config, "grid.radial_mode", "spiral"));
    CHECK_THROWS(set_parameter(config, "seed 5"));
    std::stringstream bad("# comment\nseed = 3\nplate_count = x\n");
    CHECK_THROWS(load_parameters(config, bad));
}

TEST_CASE(former_parameter_names) {
    PlanetConfig config;
    const std::size_t count = list_parameters(config).size();
    set_parameter(config, "rivers.snow_temperature_c", "1.5");
    CHECK(config.precipitation.snow.snow_temperature_c == 1.5);
    set_parameter(config, "glacial.melt_m_per_degree_day", "0.01");
    CHECK_NEAR(config.precipitation.snow.melt_mm_per_degree_day, 9.17, 1e-12);
    set_parameter(config, "rivers.melt_mm_per_degree_day", "3");
    CHECK(config.precipitation.snow.melt_mm_per_degree_day == 3.0);
    std::stringstream speeds("min_plate_speed = 0.4\nmax_plate_speed = 2\nreference_rate = 2\n");
    load_parameters(config, speeds);
    CHECK(config.tectonics.min_plate_speed == 0.2 && config.tectonics.max_plate_speed == 1.0);
    // One radius, whatever the old second one says.
    std::stringstream radii("planet_radius_km = 3000\nprecip.planet_radius_km = 6371\nclimate.bands = 60\nprecip.moisture_scale_km = 2.5\n");
    load_parameters(config, radii);
    CHECK(config.tectonics.planet_radius_km == 3000.0);
    std::stringstream fixed("precip.condensation_hours = 12\nprecip.cloud_level_km = 5\n");
    load_parameters(config, fixed);
    const PlanetConfig before = config;
    std::stringstream dropped(
        "orbit.periapsis_longitude_deg = 90\narea_samples = 1000\nclimate.tolerance_k = 0.5\n"
        "climate.max_spinup_years = 10\nclimate.cloud_reference_cover = 0.6\n");
    load_parameters(config, dropped);
    // Those of the shells the planet was once made of.
    std::stringstream shells("grid.radius = 1\ngrid.r_min = 0.7\ngrid.num_shells = 70\ngrid.radial_mode = linear\n"
                             "sky_km = 12\nequalization = 0.5\n");
    load_parameters(config, shells);
    CHECK(config == before);
    CHECK(list_parameters(config).size() == count);
    for (const ParameterInfo& p : list_parameters(config)) {
        CHECK(p.name != "precip.condensation_hours" && p.name != "precip.cloud_level_km");
        CHECK(p.name != "orbit.periapsis_longitude_deg" && p.name != "area_samples" && p.name != "climate.tolerance_k");
        CHECK(p.name != "climate.max_spinup_years" && p.name != "climate.cloud_reference_cover");
        CHECK(p.name != "precip.planet_radius_km" && p.name != "reference_rate" && p.name != "climate.bands");
    }
    CHECK_THROWS(set_parameter(config, "reference_rate", "0"));
    CHECK_THROWS(set_parameter(config, "precip.planet_radius_km", "big"));
    CHECK_THROWS(set_parameter(config, "precip.cloud_level_km", "high"));
}

TEST_CASE(every_parameter_feeds_a_model) {
    for (const ParameterInfo& p : list_parameters(PlanetConfig{})) CHECK(any(p.affects));
}

TEST_CASE(changed_parameters_name_their_models) {
    const PlanetConfig base;
    CHECK(changed(base, base) == Affects::None);
    PlanetConfig c = base;
    c.sea = SeaLevel::ocean_fraction(0.5);
    CHECK(changed(base, c) == Affects::Sea);
    c.rivers.seasons += 1;
    CHECK(changed(base, c) == (Affects::Sea | Affects::Rivers));
    c = base;
    c.tectonics.seed += 1;
    CHECK(changed(base, c) == (Affects::Terrain | Affects::Star | Affects::Moon | Affects::Clouds));
    c = base;
    c.clouds.cloud_km = 0.0;
    CHECK(changed(base, c) == (Affects::Clouds | Affects::CloudGenera));
    c = base;
    c.precipitation.snow.melt_mm_per_degree_day += 1.0;
    CHECK(changed(base, c) == (Affects::Rivers | Affects::IceAge));
    c = base;
    c.rivers.pet_mm_per_day_per_k += 0.1;
    CHECK(changed(base, c) == (Affects::Rivers | Affects::Biomes));
    c = base;
    c.glacial.max_ice_m += 1.0;
    CHECK(changed(base, c) == Affects::IceAge);
    CHECK(any(changed(base, c) & climate_inputs(true)) && !any(changed(base, c) & climate_inputs(false)));
    // A field without a name may feed anything, with named ones or alone.
    c.climate.bands += 1;
    CHECK(changed(base, c) == Affects::All);
    c = base;
    c.climate.max_spinup_years += 1;
    CHECK(changed(base, c) == Affects::All);
}

TEST_CASE(one_planet_radius) {
    // The radius of the tectonics reaches the winds and the rivers.
    TectonicParams small;
    small.planet_radius_km = 3000.0;
    const auto planet = std::make_shared<const ColumnPlanet>(TectonicPlanet(small), ColumnTerrainParams{.depth = 5}, SeaLevel::ocean_fraction(0.7));
    const StarSystem earth(fixed_star_system());
    const auto m = std::make_shared<const ClimateMap>(*planet, earth, ClimateParams{});
    CHECK(planet->planet_radius_km() == 3000.0 && m->planet_radius_km() == 3000.0);
    const auto pr = std::make_shared<const Precipitation>(*m, earth, PrecipitationParams{});
    const Rivers rivers(planet, {m, pr});
    double area = 0.0;
    for (std::size_t c = 0; c < rivers.column_count(); ++c) area += rivers.area_km2(c);
    const double sphere = 4.0 * kPi * 3000.0 * 3000.0;
    CHECK_NEAR(area, sphere, 1e-6 * sphere);
}
