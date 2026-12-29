// Tests of the map of the ground around the eye (no window or GPU required).
#include "scene/deep_camera.hpp"
#include "scene/deep_world.hpp"
#include "scene/minimap.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

std::shared_ptr<const terrain::DeepTerrain> ground() {
    static const auto made =
        std::make_shared<const terrain::DeepTerrain>(DeepWorld(terrain::DeepTerrainParams{}, {}).ball(),
                                                     terrain::DeepTerrainParams{});
    return made;
}

/// On dry land.
Vec3 land() {
    static const Vec3 at = DeepWorld(terrain::DeepTerrainParams{}, {}).stand(20.0, 10.0).eye.normalized();
    return at;
}

MinimapAsk ask_at(const Vec3& place) {
    static const auto colors = std::make_shared<const MinimapColors>(default_theme());
    return {.terrain = ground(), .colors = colors, .seasons = {}, .place = place, .half_m = 750.0};
}

/// Shows until the picture asked for is in.
void settle(Minimap& map, const MinimapAsk& ask, double radius_m) {
    map.show(ask, radius_m);
    while (!map.settled()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        map.show(ask, radius_m);
    }
}

}  // namespace

TEST_CASE(minimap_places_directions_with_the_north_up) {
    const std::atomic<bool> stop{true};  // only where it is
    const MinimapImage image = paint_minimap(ask_at(land()), stop);
    const double radius = ground()->sea_radius();
    const auto uv = [&](double east_m, double north_m) {
        return *image.at((land() + image.east * (east_m / radius) + image.north * (north_m / radius)).normalized());
    };
    CHECK_NEAR(uv(0.0, 0.0)[0], 0.5, 1e-6);
    CHECK_NEAR(uv(0.0, 0.0)[1], 0.5, 1e-6);
    CHECK_NEAR(uv(750.0, 0.0)[0], 1.0, 1e-6);   // the east on the right
    CHECK_NEAR(uv(0.0, 750.0)[1], 0.0, 1e-6);   // the north on the top row
    CHECK_NEAR(uv(0.0, -375.0)[1], 0.75, 1e-6);
    CHECK(image.north.z > 0.0);
    CHECK(!image.at(-land()));
}

TEST_CASE(minimap_paints_all_but_its_edge) {
    const std::atomic<bool> stop{false};
    const MinimapImage image = paint_minimap(ask_at(land()), stop);
    constexpr int n = MinimapImage::kSide;
    CHECK(image.texels.size() == std::size_t{4} * n * n);
    bool right = true;
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const bool edge = i == 0 || j == 0 || i == n - 1 || j == n - 1;
            const std::uint8_t opacity = image.texels[4 * static_cast<std::size_t>(j * n + i) + 3];
            right = right && opacity == (edge ? 0 : 255);
        }
    }
    CHECK(right);
}

TEST_CASE(minimap_is_the_same_with_help) {
    const std::atomic<bool> stop{false};
    WorkPool pool({.threads = 3});
    CHECK(paint_minimap(ask_at(land()), stop, &pool).texels == paint_minimap(ask_at(land()), stop).texels);
}

TEST_CASE(minimap_has_the_sea_blue_and_the_land_not) {
    const std::atomic<bool> stop{false};
    // A deep sea somewhere.
    Vec3 sea = land();
    for (int i = 0; i < 1000 && ground()->elevation(sea, 0) > -1000.0; ++i) {
        const double z = 0.8 * std::sin(i * 0.7);
        sea = Vec3{std::cos(i * 2.4) * std::sqrt(1.0 - z * z), std::sin(i * 2.4) * std::sqrt(1.0 - z * z), z};
    }
    CHECK(ground()->elevation(sea, 0) <= -1000.0);
    const auto middle = [&](const Vec3& place) {
        const MinimapImage image = paint_minimap(ask_at(place), stop);
        const std::size_t at = 4 * static_cast<std::size_t>(MinimapImage::kSide / 2 * (MinimapImage::kSide + 1));
        return std::array<int, 3>{image.texels[at], image.texels[at + 1], image.texels[at + 2]};
    };
    CHECK(middle(sea)[2] > middle(sea)[0]);
    CHECK(middle(land())[2] <= middle(land())[0] + 10);  // bare rock
}

TEST_CASE(minimap_is_made_again_only_when_it_must) {
    Minimap map;
    CHECK(map.image() == nullptr);
    const MinimapAsk here = ask_at(land());
    settle(map, here, 500.0);
    CHECK(map.made() == 1 && map.image() != nullptr && map.radius_m() == 500.0);

    const DeepCamera::Frame local = DeepCamera{land()}.local();
    const auto moved = [&](double metres) {
        MinimapAsk ask = here;
        ask.place = (land() + local.right * (metres / ground()->sea_radius())).normalized();
        return ask;
    };
    map.show(moved(100.0), 500.0);  // near enough
    CHECK(map.settled());
    settle(map, moved(200.0), 500.0);
    CHECK(map.made() == 2);
    settle(map, moved(200.0), 1000.0);  // farther around
    CHECK(map.made() == 3);
    MinimapAsk other = moved(200.0);
    other.colors = std::make_shared<const MinimapColors>(default_theme());
    settle(map, other, 1000.0);
    CHECK(map.made() == 4);
}

TEST_CASE(minimap_stops_at_once_when_it_goes) {
    const auto began = std::chrono::steady_clock::now();
    {
        Minimap map;
        map.show(ask_at(land()), 500.0);
    }
    CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(2));
}

TEST_CASE(minimap_widens_with_the_distance_in_steps) {
    CHECK(Minimap::radius_from(60.0, 0.0) == 500.0);
    CHECK(Minimap::radius_from(600.0, 0.0) == 500.0);
    CHECK(Minimap::radius_from(4000.0, 0.0) == 4000.0);
    // Not back and forth between two.
    CHECK(Minimap::radius_from(750.0, 500.0) == 500.0);
    CHECK(Minimap::radius_from(750.0, 1000.0) == 1000.0);
    CHECK(Minimap::radius_from(1200.0, 500.0) == 1000.0);
    CHECK(Minimap::radius_from(60.0, 1000.0) == 500.0);
}
