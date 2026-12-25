// Tests of a whole deep planet from its configuration, and of its parameters
// by name.
#include "planet_fixtures.hpp"
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>

#include <sstream>
#include <stdexcept>
#include <string>

using namespace sphorex;
using namespace sphorex::procgen;
using namespace sphorex_test;

namespace {

PlanetConfig coarse_config() {
    PlanetConfig c;
    c.columns.depth = 6;
    c.climate.grid_depth = 4;
    c.star_system = fixed_star_system();
    return c;
}

/// Its water runs over nodes far apart, in few rivers, to be quick.
DeepPlanetConfig coarse_ground() {
    DeepPlanetConfig deep;
    deep.valleys.spacing_km = 20.0;
    deep.rivers.min_discharge_m3s = 2'000.0;
    deep.rivers.step_m = 5'000.0;
    return deep;
}

const DeepPlanet& planet() {
    static const DeepPlanet p = build_deep_planet(coarse_config(), coarse_ground());
    return p;
}

/// What a file of these lines is refused with; empty if it is taken.
std::string refusal(const std::string& lines) {
    PlanetConfig config;
    DeepPlanetConfig deep;
    std::istringstream in(lines);
    try {
        load_parameters(config, deep, in);
    } catch (const std::invalid_argument& e) {
        return e.what();
    }
    return {};
}

}  // namespace

TEST_CASE(deep_planet_has_all_its_parts) {
    const DeepPlanet& p = planet();
    CHECK(p.config == coarse_ground() && p.models.config == coarse_config());
    CHECK(p.climate && p.valleys && p.waters && p.terrain);
    CHECK(!p.waters->rivers().empty());
    CHECK(p.terrain->ball().depth() == 45);
    CHECK_NEAR(p.terrain->sea_radius(), 6'371'000.0, 1e-3);
    CHECK_NEAR(p.terrain->ball().radius(), 6'391'000.0, 1e-3);
    CHECK(p.terrain->waters() == p.waters);
    CHECK(p.terrain->cover() != nullptr);
    CHECK(p.report.models_s > 0.0 && p.report.valleys_s > 0.0 && p.report.waters_s > 0.0);
    CHECK(p.report.valleys_source == terrain::DeepValleysSource::Carved);
    CHECK(p.report.waters_source == DeepWatersSource::Laid);

    // Its ground is that of the parts put together by hand.
    const terrain::DeepTerrain by_hand(p.terrain->ball(), deep_terrain_params(p.models, p.config), {}, p.waters, {},
                                       p.valleys);
    for (const Vec3& dir : {Vec3{1, 0, 0}, Vec3{0.3, -0.8, 0.5}, Vec3{-0.2, 0.4, 0.9}, Vec3{0.1, 0.9, -0.4}}) {
        CHECK(p.terrain->elevation(dir.normalized(), 0) == by_hand.elevation(dir.normalized(), 0));
    }
}

TEST_CASE(deep_planet_keeps_the_models_under_another_ground) {
    DeepPlanetConfig deep = coarse_ground();
    deep.carved = false;
    deep.rivers.min_discharge_m3s = -1.0;
    deep.cover = 0.0;
    deep.depth = 44;
    deep.sky_m = 10'000.0;
    Progress progress;
    const DeepPlanet bare = build_deep_planet(coarse_config(), deep, {}, &planet(), ProgressSpan(&progress));
    CHECK(progress.fraction() == 1.0);
    CHECK(bare.climate == planet().climate && bare.models.rivers == planet().models.rivers);
    CHECK(bare.report.models_s == 0.0);
    CHECK(!bare.valleys && !bare.waters && !bare.terrain->cover());
    CHECK(bare.terrain->ball().depth() == 44);
    CHECK_NEAR(bare.terrain->ball().radius(), 6'381'000.0, 1e-3);
    CHECK(deep_planet_cost(coarse_config(), deep, &planet()) < deep_planet_cost(coarse_config(), deep));

    // Another planet: another climate, on the terrain it can keep.
    PlanetConfig other = coarse_config();
    other.sea = terrain::SeaLevel::at_elevation(0.5);
    const DeepPlanet flooded = build_deep_planet(other, deep, {}, &planet());
    CHECK(flooded.climate != planet().climate && flooded.report.models_s > 0.0);
    CHECK(flooded.models.planet->shared_terrain() == planet().models.planet->shared_terrain());
    const Vec3 dir = Vec3{0.3, -0.8, 0.5}.normalized();
    CHECK_NEAR(flooded.terrain->elevation(dir, 0) + 500.0, bare.terrain->elevation(dir, 0), 1e-6);
}

TEST_CASE(deep_planet_can_be_cancelled) {
    Progress progress;
    progress.cancel();
    bool cancelled = false;
    try {
        (void)build_deep_planet(coarse_config(), coarse_ground(), {}, nullptr, ProgressSpan(&progress));
    } catch (const Cancelled&) {
        cancelled = true;
    }
    CHECK(cancelled);
}

TEST_CASE(deep_planet_config_defaults_to_its_parts) {
    terrain::DeepTerrainParams terrain =
        terrain::deep_terrain_params(planet().models.config.tectonics, *planet().models.climate_planet);
    CHECK(deep_terrain_params(planet().models, {}) == terrain);
    DeepPlanetConfig deep;
    deep.detail_gain = 0.45;
    deep.caves.entrance_threshold = -0.25;
    terrain.detail_gain = 0.45;
    terrain.caves.entrance_threshold = -0.25;
    CHECK(deep_terrain_params(planet().models, deep) == terrain);
}

TEST_CASE(deep_planets_of_the_same_ground) {
    DeepPlanetConfig a, b;
    CHECK(same_ground(a, b));
    a.valleys.cut = 0.0;
    CHECK(!same_ground(a, b));
    a.carved = false;
    CHECK(!same_ground(a, b));
    b.carved = false;
    CHECK(same_ground(a, b));  // no valleys, whatever they would be
    a.rivers.step_m = 250.0;
    CHECK(!same_ground(a, b));
    a.rivers.min_discharge_m3s = b.rivers.min_discharge_m3s = -1.0;
    CHECK(same_ground(a, b));  // nor rivers
    a.sky_m = 30'000.0;
    CHECK(!same_ground(a, b));
}

TEST_CASE(deep_parameters_are_saved_and_read_back) {
    PlanetConfig config;
    config.tectonics.seed = 77;
    DeepPlanetConfig deep;
    deep.depth = 47;
    deep.detail_gain = 0.45;
    deep.caves.entrance_threshold = -0.25;
    deep.carved = false;
    deep.valleys.cut = 2.5;
    deep.rivers.min_discharge_m3s = -1.0;
    deep.rivers.step_m = 250.0;
    deep.rivers.lakes = false;
    deep.rivers.shapes.meander_octaves = 3;
    deep.rivers.shapes.shore_slope = 0.125;
    std::stringstream file;
    save_parameters(config, deep, file);
    CHECK(file.str().find("deep.rivers_m3s = off") != std::string::npos);
    CHECK(file.str().find("deep.rivers.lakes = false") != std::string::npos);
    const std::string text = file.str();
    PlanetConfig read;
    DeepPlanetConfig read_deep;
    load_parameters(read, read_deep, file);
    CHECK(read == config && read_deep == deep);

    // The planet alone is read from it too.
    std::istringstream again(text);
    PlanetConfig alone;
    load_parameters(alone, again);
    CHECK(alone == config);

    set_parameter(read, read_deep, " deep.depth = 44 ");
    set_parameter(read, read_deep, "seed=6");
    CHECK(read_deep.depth == 44 && read.tectonics.seed == 6u);
}

TEST_CASE(bad_parameters_of_a_deep_planet_are_refused) {
    CHECK(refusal("deep.rivers_m3s = 0\ndeep.rivers.lakes = on  # and a comment\n\n").empty());
    CHECK(refusal("seed = 1\ndeep.depth = 45.5\n").starts_with("line 2: bad value"));
    CHECK(refusal("deep.depth = 99\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.sky_m = off\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.rivers.lakes = maybe\n").starts_with("line 1: bad value"));
    CHECK(refusal("deep.caves.depthm = 3\n").starts_with("line 1: unknown parameter"));
    CHECK(refusal("no_such = 3\n").starts_with("line 1: unknown parameter"));
    CHECK(refusal("deep.depth\n").starts_with("line 1: expected name=value"));
    // The viewer's are skipped.
    CHECK(refusal("viewer.haze = 2\ndeep.pixels = 9\ndeep.view.air_m = 5\ndeep.heaps.sets = 2\n").empty());
    // One bad line changes nothing.
    PlanetConfig config;
    DeepPlanetConfig deep;
    std::istringstream in("seed = 5\ndeep.depth = 44\ndeep.cover = -1\n");
    CHECK_THROWS(load_parameters(config, deep, in));
    CHECK(config == PlanetConfig{} && deep == DeepPlanetConfig{});
}
