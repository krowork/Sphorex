// Tests of the biomes of the land.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/climate.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::clouds;
using namespace sphorex::surface;
using namespace sphorex_test;

namespace {

/// A climate with no frost to speak of unless the mean is below 0 °C.
BiomeClimate climate_of(double mean_c, double warmest_c, double moisture) {
    BiomeClimate c;
    c.mean_c = mean_c;
    c.warmest_c = warmest_c;
    c.warmth_c = std::max(mean_c, 0.25 * std::max(0.0, warmest_c));
    c.evaporation_mm_day = RiverParams{}.pet_mm_per_day_per_k * c.warmth_c;
    c.precipitation_mm_day = moisture * c.evaporation_mm_day;
    return c;
}

}  // namespace

TEST_CASE(biomes_go_by_warmth_and_moisture) {
    CHECK(classify_biome(climate_of(26.0, 30.0, 0.1)) == Biome::Desert);
    CHECK(classify_biome(climate_of(26.0, 30.0, 0.5)) == Biome::Savanna);
    CHECK(classify_biome(climate_of(26.0, 30.0, 1.2)) == Biome::TropicalForest);
    CHECK(classify_biome(climate_of(11.0, 20.0, 0.1)) == Biome::ColdDesert);
    CHECK(classify_biome(climate_of(11.0, 20.0, 0.4)) == Biome::Grassland);
    CHECK(classify_biome(climate_of(11.0, 20.0, 1.0)) == Biome::TemperateForest);
    CHECK(classify_biome(climate_of(-3.0, 16.0, 0.1)) == Biome::ColdSteppe);
    CHECK(classify_biome(climate_of(-3.0, 16.0, 1.0)) == Biome::Taiga);
    CHECK(classify_biome(climate_of(-8.0, 6.0, 1.0)) == Biome::Tundra);
    CHECK(classify_biome(climate_of(-30.0, -5.0, 1.0)) == Biome::Ice);
    // An ice sheet covers any climate.
    BiomeClimate covered = climate_of(26.0, 30.0, 1.2);
    covered.ice_sheet = true;
    CHECK(classify_biome(covered) == Biome::Ice);
    // The rain of a temperate forest leaves a hot land drier.
    BiomeClimate cool = climate_of(8.0, 18.0, 0.7);
    BiomeClimate hot = climate_of(28.0, 32.0, 0.0);
    hot.precipitation_mm_day = cool.precipitation_mm_day;
    CHECK(classify_biome(cool) == Biome::TemperateForest);
    CHECK(classify_biome(hot) == Biome::Desert);
}

TEST_CASE(biome_weights_blend_across_the_borders) {
    for (double mean = -30.0; mean <= 35.0; mean += 0.7) {
        for (double moisture = 0.0; moisture <= 1.5; moisture += 0.07) {
            const BiomeWeights w = biome_weights(climate_of(mean, mean + 12.0, moisture));
            CHECK_NEAR(std::accumulate(w.begin(), w.end(), 0.0), 1.0, 1e-12);
            CHECK(*std::min_element(w.begin(), w.end()) >= 0.0);
            CHECK(w[static_cast<std::size_t>(Biome::Sea)] == 0.0);
        }
    }
    auto share = [](const BiomeClimate& c, Biome b) { return biome_weights(c)[static_cast<std::size_t>(b)]; };
    CHECK(share(climate_of(26.0, 30.0, 1.2), Biome::TropicalForest) == 1.0);
    const BiomeClimate border = climate_of(Biomes::kWarmMeanC, 30.0, 0.05);
    CHECK_NEAR(share(border, Biome::Desert), 0.5, 1e-12);
    CHECK_NEAR(share(border, Biome::ColdDesert), 0.5, 1e-12);
}

TEST_CASE(biomes_cover_the_land_of_a_planet) {
    const TestWorld& world = test_world();
    const Biomes biomes(*world.planet, world.climate);
    const ClimateMap& map = world.climate.map();
    const auto& columns = world.planet->columns();
    CHECK(biomes.column_count() == columns.size());
    std::array<std::size_t, kBiomeCount> count{};
    for (ColumnIndex c{0}; c < columns.size(); ++c) {
        const Biome kind = biomes.kind(c);
        ++count[static_cast<std::size_t>(kind)];
        CHECK((kind == Biome::Sea) == (world.planet->water_shells(columns[c]) > 0));
        if (c % 97 != 0) continue;
        const BiomeClimate& climate = biomes.climate(c);
        const ClimateMap::ColumnYear year = map.column_year(c);
        CHECK(climate.mean_c == year.mean && climate.warmest_c == year.max);
        CHECK(climate.warmth_c >= std::max(0.0, climate.mean_c) - 1e-9 &&
              climate.warmth_c <= std::max(0.0, climate.warmest_c) + 1e-9);
        CHECK_NEAR(climate.precipitation_mm_day * map.year_days() / 1000.0,
                   map.column_field(c, world.climate.precipitation().annual_precipitation_m()), 1e-9);
        CHECK(climate.evaporation_mm_day == RiverParams{}.pet_mm_per_day_per_k * climate.warmth_c);
        if (kind != Biome::Sea) CHECK(classify_biome(climate) == kind);
        CHECK((biomes.weights(c)[0] == 1.0) == (kind == Biome::Sea));
    }
    // A planet like the Earth has many of them (whether it has deserts, or
    // which, depends on where its land lies: classify_biome() is checked on
    // its own above).
    CHECK(std::count_if(count.begin(), count.end(), [](std::size_t n) { return n > 0; }) >= 7);
}

TEST_CASE(biomes_dry_out_as_more_evaporates) {
    // The rivers' potential evaporation: the more of it, the drier the land.
    const TestWorld& world = test_world();
    const Biomes usual(*world.planet, world.climate);
    const Biomes thirsty(*world.planet, world.climate, 3.0 * RiverParams{}.pet_mm_per_day_per_k);
    auto dry = [](const Biomes& b) {
        std::size_t n = 0;
        for (std::size_t c = 0; c < b.column_count(); ++c) {
            const Biome k = b.kind(c);
            n += k == Biome::Desert || k == Biome::ColdDesert || k == Biome::ColdSteppe;
        }
        return n;
    };
    CHECK(dry(thirsty) > dry(usual));
}

TEST_CASE(biomes_check_their_input) {
    const TestWorld& world = test_world();
    CHECK_THROWS(Biomes(*world.planet, climate::SurfaceClimate{}));
    CHECK_THROWS(Biomes(*world.planet, world.climate, -0.1));
}
