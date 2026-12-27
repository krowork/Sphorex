// Tests of the climate of a planet at any place and height: as its columns'
// where they are, colder up a mountain, and smooth between them.
#include "planet_fixtures.hpp"
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>

#include <array>
#include <cmath>
#include <memory>
#include <numbers>

using namespace sphorex;
using namespace sphorex::procgen;
using namespace sphorex::surface;
using namespace sphorex_test;

namespace {

const PlanetModels& models() {
    static const PlanetModels m = [] {
        PlanetConfig c;
        c.columns.depth = 6;
        c.climate.grid_depth = 4;
        c.star_system = fixed_star_system();
        return build_planet_models(c);
    }();
    return m;
}

const DeepClimate& deep_climate() {
    static const DeepClimate c(models());
    return c;
}

}  // namespace

TEST_CASE(deep_climate_warmth_of_a_sine) {
    for (const double mean : {-20.0, -5.0, 0.0, 3.0, 12.0, 30.0}) {
        for (const double half : {0.0, 2.0, 10.0, 25.0}) {
            double sum = 0.0;
            const int n = 200'000;
            for (int k = 0; k < n; ++k) {
                sum += std::max(0.0, mean + half * std::sin(2.0 * std::numbers::pi * (k + 0.5) / n));
            }
            CHECK_NEAR(sinusoid_warmth(mean, half), sum / n, 1e-6);
        }
    }
}

TEST_CASE(deep_climate_of_the_columns) {
    const DeepClimate& deep = deep_climate();
    const terrain::ColumnPlanet& planet = *models().climate_planet;
    const Biomes& biomes = *models().biomes;
    const climate::ClimateMap& map = models().climate.map();
    std::size_t land = 0, same = 0;
    double mean_error = 0.0;
    for (ColumnIndex c{0}; c < planet.columns().size(); ++c) {
        if (biomes.kind(c) == Biome::Sea) continue;
        const Vec3 dir = surface_triangle(planet.columns()[c].surface.id).centroid();
        const double height_m = 1000.0 * std::max(0.0, planet.columns()[c].terrain.elevation_km - planet.sea_level_km());
        const BiomeClimate here = deep.climate_at(dir, height_m);
        ++land;
        if (deep.biome_at(dir, height_m) == biomes.kind(c)) ++same;
        mean_error += std::abs(here.mean_c - map.column_year(c).mean);
        CHECK(here.precipitation_mm_day >= 0.0);
        CHECK(here.warmest_c >= here.mean_c);
    }
    CHECK(land > 100u);
    // Smoothed over the columns around: near, not the same (0.3 °C and 92%
    // when this was written).
    CHECK(mean_error / static_cast<double>(land) < 1.0);
    CHECK(static_cast<double>(same) > 0.85 * static_cast<double>(land));
}

TEST_CASE(deep_climate_is_colder_up_a_mountain) {
    const DeepClimate& deep = deep_climate();
    CHECK_NEAR(deep.lapse_rate_k_per_km(), models().config.climate.lapse_rate_k_per_km, 1e-12);
    std::size_t warm = 0;
    for (const Vec3& dir : random_directions(300, 21)) {
        const BiomeClimate low = deep.climate_at(dir, 0.0);
        const BiomeClimate high = deep.climate_at(dir, 2000.0);
        CHECK_NEAR(low.mean_c - high.mean_c, 2.0 * deep.lapse_rate_k_per_km(), 1e-9);
        CHECK(high.warmth_c <= low.warmth_c);
        CHECK_NEAR(deep.climate_at(dir, -300.0).mean_c, low.mean_c, 1e-12);  // under the sea level: at it
        if (low.warmest_c > 15.0) {
            ++warm;
            // Eight kilometres up, nothing grows.
            const Biome top = deep.biome_at(dir, 8000.0);
            CHECK(top == Biome::Ice || top == Biome::Tundra);
        }
    }
    CHECK(warm > 0u);
}

TEST_CASE(deep_climate_needs_its_models) {
    CHECK_THROWS(DeepClimate(PlanetModels{}));
}

TEST_CASE(deep_surface_of_the_biomes) {
    using terrain::DeepMaterial;
    using terrain::GroundLayers;
    // The sea floor and the beaches.
    CHECK(BiomeSurface::of_sea_floor(5.0).top == DeepMaterial::Sand);
    CHECK(BiomeSurface::of_sea_floor(500.0).top == DeepMaterial::Silt);
    BiomeClimate warm{.mean_c = 15.0, .warmest_c = 22.0, .warmth_c = 15.0, .precipitation_mm_day = 3.0,
                      .evaporation_mm_day = 3.0, .ice_sheet = false};
    CHECK(BiomeSurface::of_land(warm, 1.0).top == DeepMaterial::Sand);
    CHECK(BiomeSurface::of_land(warm, 50.0).top == DeepMaterial::Forest);
    BiomeClimate frozen = warm;
    frozen.mean_c = -20.0;
    frozen.warmest_c = -5.0;
    frozen.warmth_c = 0.0;
    frozen.evaporation_mm_day = 0.0;
    CHECK(BiomeSurface::of_land(frozen, 1.0).top == DeepMaterial::Snow);  // no beach where it never thaws
    frozen.ice_sheet = true;
    CHECK(BiomeSurface::of_land(frozen, 300.0).top == DeepMaterial::Ice);
    CHECK_THROWS(BiomeSurface(nullptr));
    CHECK_THROWS(BiomeSurface(std::make_shared<const DeepClimate>(models()), 0.0));

    // Every layer of the planet within the bound, and some of each.
    const BiomeSurface surface(std::make_shared<const DeepClimate>(models()));
    std::array<std::size_t, terrain::kDeepMaterialCount> seen{};
    for (const Vec3& dir : random_directions(2000, 22)) {
        for (const double elevation : {-800.0, -10.0, 0.5, 100.0, 1500.0, 4000.0}) {
            const GroundLayers l = surface.layers(dir, elevation, dir);
            CHECK(l.under_m >= 0.0 && l.under_m <= surface.max_under_m());
            CHECK(l.top != DeepMaterial::Air && l.top != DeepMaterial::Water);
            ++seen[static_cast<std::size_t>(l.top)];
        }
    }
    for (const DeepMaterial m : {DeepMaterial::Sand, DeepMaterial::Silt, DeepMaterial::Snow, DeepMaterial::Tundra,
                                 DeepMaterial::Forest}) {
        CHECK(seen[static_cast<std::size_t>(m)] > 0u);
    }
}

TEST_CASE(deep_surface_mingles_the_biomes_at_their_borders) {
    const auto climate = std::make_shared<const DeepClimate>(models());
    const BiomeSurface surface(climate);
    const auto directions = random_directions(20000, 24);
    // Across the tree line, each over as much of the ground as its share.
    BiomeClimate at{.mean_c = -2.0, .warmest_c = 10.0, .warmth_c = 3.0, .precipitation_mm_day = 2.0,
                    .evaporation_mm_day = 0.6, .ice_sheet = false};
    double before = 1.0;
    for (const double warmest_c : {8.0, 9.2, 9.6, 10.0, 10.4, 10.8, 12.0}) {
        at.warmest_c = warmest_c;
        const BiomeWeights weights = biome_weights(at);
        std::size_t tundra = 0;
        for (const Vec3& dir : directions) {
            const Biome biome = surface.biome_at(dir, at);
            CHECK(biome == Biome::Tundra || biome == Biome::Taiga);
            tundra += biome == Biome::Tundra ? 1 : 0;
        }
        const double share = static_cast<double>(tundra) / static_cast<double>(directions.size());
        CHECK_NEAR(share, weights[static_cast<std::size_t>(Biome::Tundra)], 0.03);
        CHECK(share <= before);
        before = share;
    }
    CHECK(before == 0.0);
    // Ice never but where the climate has it.
    at.warmest_c = 0.5;
    for (const Vec3& dir : directions) CHECK(surface.biome_at(dir, at) == Biome::Tundra);
    at.warmest_c = -0.5;
    CHECK(surface.biome_at(directions[0], at) == Biome::Ice);
}

TEST_CASE(deep_surface_starts_the_snow_unevenly) {
    using terrain::DeepMaterial;
    const auto climate = std::make_shared<const DeepClimate>(models());
    const BiomeSurface surface(climate);
    // Ground leaning by `degrees` towards the equator (under 0: from it).
    const auto leaning = [](const Vec3& dir, double degrees) {
        const Vec3 pole{0.0, 0.0, dir.z > 0.0 ? 1.0 : -1.0};
        const Vec3 away = (pole - dir * dot(pole, dir)).normalized();
        const double a = degrees * std::numbers::pi / 180.0;
        return dir * std::cos(a) - away * std::sin(a);
    };
    double lowest = 1e9, highest = -1e9;
    std::size_t places = 0;
    for (const Vec3& dir : random_directions(3000, 23)) {
        if (std::abs(dir.z) < 0.3 || std::abs(dir.z) > 0.9) continue;
        const surface::BiomeClimate low = climate->climate_at(dir, 0.0);
        if (low.ice_sheet || low.warmest_c < 8.0) continue;
        ++places;
        const double start = low.warmest_c * 1000.0 / climate->lapse_rate_k_per_km();
        const double rise = surface.snow_rise_m(dir, dir);
        lowest = std::min(lowest, rise);
        highest = std::max(highest, rise);
        // It starts there: the ground is as in the tundra just under it.
        CHECK(surface.layers(dir, start + rise + 1.0, dir).top == DeepMaterial::Snow);
        CHECK(surface.layers(dir, start + rise - 1.0, dir).top != DeepMaterial::Snow);
        if (rise > 2.0) CHECK(surface.layers(dir, start + rise - 1.0, dir).top == DeepMaterial::Tundra);
        // Higher where the sun shines on it.
        CHECK(surface.snow_rise_m(dir, leaning(dir, 35.0)) > rise + 50.0);
        CHECK(surface.snow_rise_m(dir, leaning(dir, -35.0)) < rise - 50.0);
        // Far over it all is snow, but the steepest slopes; far under it none.
        const double most = BiomeSurface::kMostSnowRiseM;
        CHECK(surface.layers(dir, start + most + 1.0, leaning(dir, 40.0)).top == DeepMaterial::Snow);
        CHECK(surface.layers(dir, start + most + 1.0, leaning(dir, 65.0)).top == DeepMaterial::Rock);
        CHECK(surface.layers(dir, start - most - 1.0, leaning(dir, -40.0)).top != DeepMaterial::Snow);
    }
    CHECK(places > 300u);
    CHECK(lowest < -100.0 && highest > 100.0);
}
