// Tests of the flat hash map of chunk keys, against std::map.
#include "scene/flat_key_map.hpp"
#include "test_framework.hpp"

#include <map>
#include <memory>
#include <random>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

ChunkKey key_of(std::uint64_t n) {
    // Keys that differ in each field, and many alike but for the path.
    return ChunkKey{n % 97, static_cast<std::uint32_t>(n % 7), static_cast<std::uint8_t>(n % 48), 40,
                    static_cast<std::uint8_t>(n % 3)};
}

}  // namespace

TEST_CASE(flat_key_map_as_a_map_does) {
    FlatKeyMap<int> flat;
    std::map<ChunkKey, int> map;
    std::mt19937_64 rng(5);
    for (int step = 0; step < 200'000; ++step) {
        const ChunkKey key = key_of(rng() % 5000);
        switch (rng() % 4) {
        case 0:
        case 1: {
            const int value = static_cast<int>(rng() % 1000);
            flat[key] = value;
            map[key] = value;
            break;
        }
        case 2:
            CHECK(flat.erase(key) == map.erase(key));
            break;
        default: {
            const auto found = flat.find(key);
            const auto expected = map.find(key);
            CHECK((found == flat.end()) == (expected == map.end()));
            if (found != flat.end() && expected != map.end()) CHECK(found->second == expected->second);
        }
        }
        CHECK(flat.size() == map.size());
    }
    std::map<ChunkKey, int> walked;
    for (const auto& [key, value] : flat) walked.emplace(key, value);
    CHECK(walked == map);
    flat.clear();
    CHECK(flat.empty() && flat.begin() == flat.end() && !flat.contains(key_of(1)));
}

TEST_CASE(flat_key_map_lets_go_of_what_it_erases) {
    FlatKeyMap<std::shared_ptr<int>> flat;
    const auto held = std::make_shared<int>(1);
    for (std::uint64_t n = 0; n < 100; ++n) flat[key_of(n)] = held;
    CHECK(held.use_count() == 101);
    for (std::uint64_t n = 0; n < 50; ++n) flat.erase(key_of(n));
    CHECK(held.use_count() == 51);
    flat.clear();
    CHECK(held.use_count() == 1);
}
