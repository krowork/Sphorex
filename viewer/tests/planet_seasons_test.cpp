// Tests of the trees' leaves and the sea's ice as the year goes (planet_seasons.hpp).
#include "scene/planet_seasons.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kYear = 360.0;
const Vec3 kSomewhere{1.0, 0.0, 0.0};

/// All of a planet with a climate alike: warmest (25 °C) at the start of the
/// year and coldest (-15 °C) at its middle, when all of its sea is frozen.
std::shared_ptr<const SeasonMap> a_map() {
    constexpr std::size_t kTexels = std::size_t{SeasonMap::kWidth} * SeasonMap::kHeight;
    auto map = std::make_shared<SeasonMap>();
    for (std::size_t i = 0; i < kTexels; ++i) map->texels.insert(map->texels.end(), {5.0f, 20.0f, 0.0f, 2.0f});
    map->heights.assign(kTexels, 0.0f);
    map->ice.assign(kTexels * SeasonMap::kIceTimes, 0);
    const auto middle = map->ice.begin() + static_cast<std::ptrdiff_t>(kTexels) * (SeasonMap::kIceTimes / 2 - 1);
    std::fill(middle, middle + static_cast<std::ptrdiff_t>(kTexels) * 3, std::uint8_t{255});
    map->year_days = kYear;
    return map;
}

/// What the seasons change of a planet.
procgen::DeepPlanet a_planet() {
    procgen::DeepPlanet planet;
    planet.leaves = std::make_shared<procgen::TreeLeaves>();
    planet.sea_ice = std::make_shared<terrain::SeaIce>();
    return planet;
}

/// One with bare trees in winter; of its pictures, none is looked at.
Theme a_theme() {
    return load_theme("four_seasons", SPHOREX_THEMES, {}, [](const std::filesystem::path&) { return Texels{}; });
}

double in_leaf(const procgen::DeepPlanet& planet) {
    return planet.leaves->share(terrain::DeepMaterial::BeechLeaves, kSomewhere, 0.0);
}

}  // namespace

TEST_CASE(planet_seasons_bare_the_trees_in_winter_and_only_when_the_step_changes) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const procgen::DeepPlanet planet = a_planet();
    const Theme theme = a_theme();
    CHECK(theme.has_bare_trees());
    PlanetSeasons seasons(a_map(), -1);
    CHECK(seasons.dress_trees(planet, world, theme, "four_seasons", 0.0));
    CHECK_NEAR(in_leaf(planet), 1.0, 1e-9);
    CHECK(!seasons.dress_trees(planet, world, theme, "four_seasons", 1.0));
    CHECK(seasons.dress_trees(planet, world, theme, "four_seasons", 0.5 * kYear));
    CHECK(in_leaf(planet) < 0.01);
    // The chunks made between two steps go by the time of set_time().
    seasons.set_time(0.0);
    CHECK_NEAR(in_leaf(planet), 1.0, 1e-9);
    seasons.set_time(0.5 * kYear);
    // A theme without bare trees gives them their leaves again, once.
    CHECK(seasons.dress_trees(planet, world, default_theme(), "", 0.5 * kYear));
    CHECK_NEAR(in_leaf(planet), 1.0, 1e-9);
    CHECK(!seasons.dress_trees(planet, world, default_theme(), "", 0.5 * kYear));
}

TEST_CASE(planet_seasons_freeze_the_sea_in_winter_and_only_when_the_step_changes) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const procgen::DeepPlanet planet = a_planet();
    PlanetSeasons seasons(a_map(), -1);
    CHECK(seasons.freeze(planet, world, true, 0.0));
    CHECK_NEAR(planet.sea_ice->cover(kSomewhere), 0.0, 1e-9);
    CHECK(!seasons.freeze(planet, world, true, 1.0));
    CHECK(seasons.freeze(planet, world, true, 0.5 * kYear));
    CHECK_NEAR(planet.sea_ice->cover(kSomewhere), 1.0, 1e-9);
    // Hidden, it goes; and it is not made again while it is hidden.
    CHECK(seasons.freeze(planet, world, false, 0.5 * kYear));
    CHECK_NEAR(planet.sea_ice->cover(kSomewhere), 0.0, 1e-9);
    CHECK(!seasons.freeze(planet, world, false, 0.0));
}

TEST_CASE(planet_seasons_start_with_the_ice_the_planet_has) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    const procgen::DeepPlanet planet = a_planet();
    const std::shared_ptr<const SeasonMap> map = a_map();
    PlanetSeasons seasons(map, ice_step(*map, 0.5 * kYear));
    CHECK(!seasons.freeze(planet, world, true, 0.5 * kYear));
    CHECK(planet.sea_ice->version() == 0);
    // Without a map there is neither ice nor a season for the trees.
    PlanetSeasons none;
    CHECK(!none.freeze(planet, world, true, 0.5 * kYear));
    CHECK(!none.dress_trees(planet, world, a_theme(), "four_seasons", 0.5 * kYear));
}
