// Tests of the samples of what stands on the ground (no window or GPU
// required).
#include "scene/deep_samples.hpp"
#include "scene/options.hpp"
#include "test_framework.hpp"

using namespace sphorex;
using namespace sphorex::viewer;

TEST_CASE(deep_samples_names) {
    CHECK(biome_named("tropical-forest") == surface::Biome::TropicalForest);
    CHECK(biome_named("ice") == surface::Biome::Ice);
    CHECK(!biome_named("sea") && !biome_named("tropical forest") && !biome_named(kSamplesHere));
    CHECK(biome_words().starts_with("ice, tundra, cold-steppe"));
}

TEST_CASE(deep_samples_stand_over_the_ground) {
    DeepWorldOptions options;
    options.threads = 1;
    DeepWorld world(terrain::DeepTerrainParams{}, options);
    const DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    const std::size_t set = set_samples(world, camera, surface::Biome::Savanna);
    CHECK(set > 500);
    CHECK(world.edits().edit_count() == set);  // only cells that were air
    CHECK(!world.solid(camera.eye));
    CHECK(set_samples(world, camera, surface::Biome::Savanna) == 0);  // the same, already there
}
