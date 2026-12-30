// Tests of the valleys that water cuts in a deep terrain: smooth across the
// faces of their cube, always running down, within the chunks' bounds, the
// same from the cache; and without them the ground as it was.
#include "cache_fixtures.hpp"
#include "sphere_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex_test;

namespace {

/// A small planet, whose nodes at the default spacing are quick to carve.
constexpr double kRadius = 800'000.0;  // m

DeepBall ball() { return DeepBall({.radius = kRadius + 20'000.0, .depth = 42}); }

DeepTerrainParams ground_params() {
    DeepTerrainParams params;
    params.tectonics.planet_radius_km = kRadius / 1000.0;
    return params;
}

const DeepTerrain& plain() {
    static const DeepTerrain terrain(ball(), ground_params());
    return terrain;
}

const std::shared_ptr<const DeepValleys>& valleys() {
    static const std::shared_ptr<const DeepValleys> carved = carve_valleys(plain());
    return carved;
}

const DeepTerrain& carved() {
    static const DeepTerrain terrain(ball(), ground_params(), {}, {}, {}, valleys());
    return terrain;
}

bool same(const DeepValleys& a, const DeepValleys& b) {
    return a.tiles() == b.tiles() && a.slots() == b.slots() && a.heights() == b.heights() && a.name() == b.name();
}

/// Some direction across a unit one.
Vec3 any_tangent(const Vec3& p) {
    return p.cross(std::abs(p.z) < 0.7 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
}

/// A folder of its own, removed at the end.
struct TemporaryDirectory {
    std::filesystem::path path;

    TemporaryDirectory() {
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               ("sphorex_waters_" + std::to_string(random()) + std::to_string(random()));
    }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}  // namespace

TEST_CASE(deep_valleys_need_sound_parameters) {
    CHECK_THROWS(carve_valleys(plain(), {.spacing_km = 0.0}));
    CHECK_THROWS(carve_valleys(plain(), {.cut = -1.0}));
    CHECK_THROWS(carve_valleys(carved()));  // carved already
    const std::vector<std::uint32_t> none(6, DeepValleys::kNoTile);
    CHECK_THROWS(DeepValleys({.gullies = 0.5}, kRadius, 1, none, {}, 1));
    CHECK_THROWS(DeepValleys({.rough = 2.0}, kRadius, 1, none, {}, 1));
    CHECK_THROWS(DeepValleys({}, kRadius, 2, none, {}, 1));                          // too few tiles
    CHECK_THROWS(DeepValleys({}, kRadius, 1, std::vector<std::uint32_t>(6, 0), {}, 1));  // not kept
    // Those of a planet of another size.
    CHECK_THROWS(DeepTerrain(ball(), ground_params(), {}, {}, {},
                             std::make_shared<const DeepValleys>(DeepValleyParams{}, 2.0 * kRadius, 1, none,
                                                                 std::vector<std::uint16_t>{}, 1)));
    CHECK(carve_valleys_cost(6371.0) > carve_valleys_cost(6371.0, {.spacing_km = 5.0}));
}

TEST_CASE(deep_valleys_leave_the_deep_sea_alone) {
    std::size_t sea = 0, land = 0;
    for (const Vec3& dir : random_directions(4000, 401)) {
        const DeepValleys::Place place = valleys()->at(dir);
        if (place.share == 0.0) {
            CHECK(carved().elevation(dir, 0) == plain().elevation(dir, 0));  // to the bit
            ++sea;
        } else if (place.share == 1.0) {
            CHECK(place.height_m >= DeepValleys::kShoreM);
            ++land;
        }
    }
    CHECK(sea > 100 && land > 100);
}

TEST_CASE(deep_valleys_slope_as_their_ground_does_across_the_faces) {
    // Half of the places by the edges and corners of the cube.
    std::mt19937_64 rng(402);
    std::normal_distribution<double> normal;
    std::size_t seen = 0;
    for (int i = 0; i < 12000; ++i) {
        Vec3 dir{normal(rng), normal(rng), normal(rng)};
        if (i % 4 == 0) dir = {1.0, 1.0 + 0.005 * normal(rng), 0.6 * std::tanh(dir.z)};
        if (i % 4 == 1) dir = {1.0, 1.0 + 0.005 * normal(rng), 1.0 + 0.005 * normal(rng)};
        dir = dir.normalized();
        const DeepValleys::Place here = valleys()->at(dir);
        if (here.share < 1.0) continue;
        ++seen;
        CHECK(std::abs(dot(here.slope, dir)) < 1e-9);
        const Vec3 way = dir.cross(Vec3{normal(rng), normal(rng), normal(rng)}).normalized();
        const double step_m = 1.0;
        const double ahead = valleys()->at((dir + way * (step_m / kRadius)).normalized()).height_m;
        const double behind = valleys()->at((dir - way * (step_m / kRadius)).normalized()).height_m;
        // Where faces are blended the slope leaves out how the weights change.
        CHECK(std::abs((ahead - behind) / (2.0 * step_m) - dot(here.slope, way)) < 0.15);
        CHECK(std::abs(ahead - here.height_m) < 1.5 * step_m);  // no step
    }
    CHECK(seen > 1000);
}

TEST_CASE(deep_valleys_run_down_from_node_to_node) {
    // Over the land, every node has a lower one by it, but in the few hollows
    // left for lakes; the long waves of the ground without valleys have many
    // more places lower than all around.
    constexpr std::ptrdiff_t kRow = DeepValleys::kTile;
    const std::vector<std::uint16_t>& heights = valleys()->heights();
    std::size_t land = 0, hollows = 0;
    for (std::size_t k = 0; k < heights.size(); ++k) {
        const std::ptrdiff_t i = static_cast<std::ptrdiff_t>(k) % kRow;
        const std::ptrdiff_t j = static_cast<std::ptrdiff_t>(k) / kRow % kRow;
        if (std::min(i, j) == 0 || std::max(i, j) == kRow - 1) continue;  // by another tile
        if (DeepValleys::kLowestM + DeepValleys::kStepM * heights[k] < 1.0) continue;
        ++land;
        const auto lower = [&](std::ptrdiff_t by) {
            return heights[static_cast<std::size_t>(static_cast<std::ptrdiff_t>(k) + by)] < heights[k];
        };
        const std::array<std::ptrdiff_t, 8> around{-kRow - 1, -kRow, -kRow + 1, -1, 1, kRow - 1, kRow, kRow + 1};
        hollows += std::ranges::any_of(around, lower) ? 0u : 1u;
    }
    CHECK(land > 10000);
    CHECK(hollows * 500 < land);

    std::size_t places = 0, low = 0;
    for (const Vec3& dir : random_directions(8000, 403)) {
        const Vec3 u = any_tangent(dir) * (2250.0 / kRadius), v = dir.cross(u);
        std::array<Vec3, 9> at{dir};
        for (int e = 0; e < 8; ++e) {
            const double x = std::cos(e * kPi / 4.0), y = std::sin(e * kPi / 4.0);
            at[static_cast<std::size_t>(e) + 1] =
                (dir + (u * x + v * y) * (e % 2 == 0 ? 1.0 : std::sqrt(2.0))).normalized();
        }
        std::array<double, 9> h{};
        plain().long_waves(at, valleys()->long_wave_m(), h);
        if (h[0] < 1.0) continue;
        ++places;
        low += *std::ranges::min_element(h) == h[0] ? 1u : 0u;
    }
    CHECK(low * 100 > places);
}

TEST_CASE(deep_valleys_gullies_within_their_bounds) {
    std::array<double, DeepValleys::kGullies> adds{}, again{};
    DeepValleys::Cells cells;
    double most = 0.0;
    for (const Vec3& dir : random_directions(6000, 404)) {
        const DeepValleys::Place place = valleys()->at(dir);
        if (place.share < 1.0) continue;
        valleys()->gullies(dir, place, adds, &cells);
        valleys()->gullies(dir, place, again);
        CHECK(adds == again);  // to the bit, with the lattices' points kept or not
        for (int k = 0; k < DeepValleys::kGullies; ++k) {
            const auto [down, up] = valleys()->gully_bounds(k);
            const double add = adds[static_cast<std::size_t>(k)];
            CHECK(add >= down && add <= up);
            most = std::max(most, std::abs(add) / up);
        }
    }
    CHECK(most > 0.3);
    // Nor do they change faster than the bounds of a chunk take them to.
    std::mt19937_64 rng(407);
    std::normal_distribution<double> normal;
    for (const Vec3& dir : random_directions(20000, 408)) {
        const Vec3 by = (dir + Vec3{normal(rng), normal(rng), normal(rng)} * (0.2 / kRadius)).normalized();
        const DeepValleys::Place here = valleys()->at(dir), there = valleys()->at(by);
        if (here.share < 1.0 || there.share < 1.0) continue;
        valleys()->gullies(dir, here, adds);
        valleys()->gullies(by, there, again);
        const double apart_m = (by - dir).length() * kRadius;
        double together = 0.0;
        for (std::size_t k = 0; k < adds.size(); ++k) {
            together += again[k] - adds[k];
        }
        CHECK(std::abs(together) <= valleys()->gullies_slope() * apart_m + 1e-6);
    }
    CHECK(valleys()->gullies_over(1e9) == 0);
    CHECK(valleys()->gullies_over(1.0) == DeepValleys::kGullies);
    const DeepValleys smooth({.gullies = 0.0}, kRadius, 1, std::vector<std::uint32_t>(6, DeepValleys::kNoTile), {}, 1);
    CHECK(smooth.gullies_over(1.0) == 0);
}

TEST_CASE(deep_valleys_within_the_chunks_bounds) {
    const DeepTerrain& terrain = carved();
    std::mt19937_64 rng(405);
    std::uniform_real_distribution<double> uniform01;
    std::size_t chunks = 0, known = 0;
    for (const Vec3& dir : random_directions(1500, 406)) {
        const double ground = terrain.elevation(dir, 0);
        if (ground < -350.0) continue;
        for (const int level : {0, 2, 5, 8, 11, 14}) {
            for (const double offset : {0.0, 800.0}) {
                const ChunkKey key =
                    terrain.ball().chunk_of(*terrain.ball().locate(dir * (kRadius + ground + offset)), level);
                const ChunkBounds b = terrain.ball().bounds(key);
                const auto [low, high] = terrain.elevation_range(b);
                ++chunks;
                for (int k = 0; k < 40; ++k) {
                    const double x = uniform01(rng), y = uniform01(rng);
                    const std::array<Vec3, 4>& at = b.quad.at;
                    const double e =
                        terrain.elevation(((at[0] * (1.0 - x) + at[1] * x) * (1.0 - y) + (at[3] * (1.0 - x) + at[2] * x) * y).normalized(), level);
                    CHECK(e >= low && e <= high);
                }
                if (chunks % 8 != 0) continue;
                const std::optional<DeepMaterial> uniform = terrain.uniform_material(b);
                if (!uniform) continue;
                ++known;
                ChunkHalo halo;  // every cell sampled
                const ChunkCells cells = terrain.generate(terrain.ball().geometry(key), halo);
                CHECK(cells.is_uniform() && cells.uniform == static_cast<std::uint8_t>(*uniform));
            }
        }
    }
    CHECK(chunks > 1000 && known > 5);
}

TEST_CASE(deep_valleys_kept_in_a_cache) {
    const TemporaryDirectory folder;
    const std::filesystem::path cache = folder.path / "cache";
    const DeepValleyParams params{.spacing_km = 8.0};  // quick
    DeepValleysSource source{};
    const auto made = carve_valleys(plain(), params, cache, &source);
    CHECK(source == DeepValleysSource::CarvedAndCached);
    CHECK(same(*made, *carve_valleys(plain(), params, cache, &source)));
    CHECK(source == DeepValleysSource::Cache);
    CHECK(same(*made, *carve_valleys(plain(), params, {}, &source)));  // to the bit
    CHECK(source == DeepValleysSource::Carved);

    // Shallower gullies are over the same valleys; a deeper cut is not.
    const auto shallow = carve_valleys(plain(), {.spacing_km = 8.0, .gullies = 0.02}, cache, &source);
    CHECK(source == DeepValleysSource::Cache && shallow->heights() == made->heights() && !same(*shallow, *made));
    CHECK(!same(*made, *carve_valleys(plain(), {.spacing_km = 8.0, .cut = 3.0}, cache, &source)));
    CHECK(source == DeepValleysSource::CarvedAndCached);

    // A file cut short is carved again, and written over.
    for (const auto& f : std::filesystem::directory_iterator(cache)) {
        std::filesystem::resize_file(f.path(), std::filesystem::file_size(f.path()) / 2);
    }
    CHECK(same(*made, *carve_valleys(plain(), params, cache, &source)));
    CHECK(source == DeepValleysSource::CarvedAndCached);

    // A folder that cannot be made only leaves them uncached.
    { std::ofstream(folder.path / "file") << "x"; }
    CHECK(same(*made, *carve_valleys(plain(), params, folder.path / "file" / "c", &source)));
    CHECK(source == DeepValleysSource::Carved);
}

TEST_CASE(deep_valleys_keep_the_key_of_their_cache) {
    const TemporaryDirectory folder;
    const DeepValleyParams params{.spacing_km = 8.0};
    (void)carve_valleys(plain(), params, folder.path);
    KeyBytes key;
    key.add(std::uint64_t{2});  // kCarving: raised with it
    key.add(plain().sea_radius());
    key.add(params.spacing_km);
    key.add(params.cut);
    const std::vector<Vec3> places = key_places(1024);
    std::vector<double> ground(places.size());
    plain().long_waves(places, DeepValleys::long_wave_m_of(params), ground);
    for (const double g : ground) key.add(g);
    CHECK(!plain().tectonics().volcanoes().empty());
    key.add_volcanoes(plain().tectonics());
    CHECK(holds_key(folder.path, "deep-valleys-", "sphorex deep valleys\n", key.value));
}

TEST_CASE(deep_valleys_report_their_progress_and_can_be_cancelled) {
    Progress progress;
    (void)carve_valleys(plain(), {.spacing_km = 8.0}, {}, nullptr, ProgressSpan(&progress));
    CHECK(progress.fraction() == 1.0);
    Progress cancelled;
    cancelled.cancel();
    bool stopped = false;
    try {
        (void)carve_valleys(plain(), {.spacing_km = 8.0}, {}, nullptr, ProgressSpan(&cancelled));
    } catch (const Cancelled&) {
        stopped = true;
    }
    CHECK(stopped);
}
