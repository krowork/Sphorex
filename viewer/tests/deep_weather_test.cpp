// Tests of the weather of a deep planet as cells: its map, its single
// clouds and the cells of its chunks.
#include "deep_clouds.hpp"
#include "planet_scene_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/math_geo.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <optional>
#include <thread>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kT = 30.25;  // days: some time of the year

const clouds::CloudField& cloud_field() { return *test::base_scene().models.clouds; }
double sea_radius() { return 1000.0 * test::base_scene().models.config.tectonics.planet_radius_km; }
std::uint64_t seed() { return test::base_scene().models.config.tectonics.seed; }

/// The direction, among some spread over the planet, where the clouds' share
/// of the sky (that of their single clouds) scores best.
template <class Score>
Vec3 best_place(Score score) {
    const clouds::CloudField::Frame frame = cloud_field().frame(kT, kT);
    Vec3 out{1.0, 0.0, 0.0};
    double best = -1e9;
    constexpr int kTries = 400;
    for (int i = 0; i < kTries; ++i) {
        // A Fibonacci spiral.
        const double z = 1.0 - (2.0 * i + 1.0) / kTries;
        const double phi = i * std::numbers::pi * (3.0 - std::sqrt(5.0));
        const Vec3 dir{std::sqrt(1.0 - z * z) * std::cos(phi), std::sqrt(1.0 - z * z) * std::sin(phi), z};
        const clouds::CloudField::Sample s = cloud_field().sample(cloud_field().probe(dir), frame);
        const clouds::CloudGenus genus = cloud_field().genera().genus(s);
        if (genus == clouds::CloudGenus::None) continue;
        const double value = score(s.cover * clouds::CloudGenera::small_share(genus));
        if (value > best) {
            best = value;
            out = dir;
        }
    }
    return out;
}

/// The cloudiest place, and one with clouds over half of its sky.
Vec3 cloudy_place() {
    static const Vec3 place = best_place([](double cover) { return cover; });
    return place;
}
Vec3 half_cloudy_place() {
    static const Vec3 place = best_place([](double cover) { return -std::abs(cover - 0.5); });
    return place;
}

const WeatherMap& cloudy_map() {
    static const WeatherMap map(cloud_field(), cloudy_place(), sea_radius(), kT, kT);
    return map;
}

const CloudShape& shape() {
    static const CloudShape s(test::base_scene().models.clouds, seed());
    return s;
}

/// A point `east_m` and `north_m` from a direction, on the sea.
Vec3 beside(const Vec3& dir, double east_m, double north_m) {
    const TangentFrame f = tangent_frame(dir);
    return (dir * sea_radius() + f.east * east_m + f.north * north_m).normalized();
}

}  // namespace

TEST_CASE(weather_map_has_the_cloud_field_at_its_points) {
    const WeatherMap& map = cloudy_map();
    const Vec3 centre = cloudy_place();
    const clouds::CloudField::Sample s = cloud_field().sample(cloud_field().probe(centre), cloud_field().frame(kT, kT));
    const WeatherPoint p = map.at(centre);
    CHECK(p.genus != clouds::CloudGenus::None);
    CHECK(std::abs(p.cover - s.cover * clouds::CloudGenera::small_share(p.genus)) < 1e-9);
    CHECK(p.cover > 0.3);
    std::printf("    %s: %.0f to %.0f m, ground %.0f m\n", clouds::to_string(p.genus), p.base_m, p.top_m, p.ground_m);
    CHECK(p.top_m > p.base_m && p.base_m >= p.ground_m);  // fog lies on the sea
    // Off the map, and on the far side of the planet, the sky is clear.
    CHECK(map.at(beside(centre, 1.2 * WeatherMap::kHalfWidthM, 0.0)).cover == 0.0);
    CHECK(map.at(-centre).cover == 0.0);
    const auto [low, high] = map.mean_cover(centre, 10'000.0);
    CHECK(low > 0.0 && low <= 1.0 && high >= 0.0 && high <= 1.0);
}

TEST_CASE(single_clouds_cover_the_share_of_the_sky_the_map_says) {
    const Vec3 centre = half_cloudy_place();
    const WeatherMap map(cloud_field(), centre, sea_radius(), kT, kT);
    int cloudy = 0, count = 0;
    double cover = 0.0;
    // Over some 20 km, some ten clouds across.
    for (int i = 0; i < 80; ++i) {
        for (int j = 0; j < 80; ++j) {
            const Vec3 dir = beside(centre, (i - 40) * 250.0, (j - 40) * 250.0);
            const WeatherPoint p = map.at(dir);
            const SkyColumn column = shape().column(map, dir, sea_radius(), kT);
            for (std::size_t r = 0; r < column.count; ++r) {
                if (column.runs[r].contents == cloud_contents(p.genus)) {
                    ++cloudy;
                    break;
                }
            }
            cover += p.cover;
            ++count;
        }
    }
    const double share = static_cast<double>(cloudy) / count;
    std::printf("    %s over %.2f of the sky, in %.2f of the columns\n", clouds::to_string(map.at(centre).genus),
                cover / count, share);
    CHECK(cover / count > 0.2 && cover / count < 0.8);
    CHECK(std::abs(share - cover / count) < 0.15);
}

TEST_CASE(sky_columns_are_in_order_and_made_again_the_same) {
    const WeatherMap& map = cloudy_map();
    int rainy = 0;
    for (int i = 0; i < 400; ++i) {
        const Vec3 dir = beside(cloudy_place(), (i % 20 - 10) * 700.0, (i / 20 - 10) * 700.0);
        const SkyColumn a = shape().column(map, dir, sea_radius(), kT);
        const SkyColumn b = shape().column(map, dir, sea_radius(), kT);
        CHECK(a.count == b.count);
        double below = 0.0;
        for (std::size_t r = 0; r < a.count; ++r) {
            CHECK(a.runs[r].from_m >= below - 1e-9);
            CHECK(a.runs[r].to_m > a.runs[r].from_m);
            CHECK(a.runs[r].to_m <= shape().ceiling_m());
            CHECK(a.runs[r].contents == b.runs[r].contents && a.runs[r].to_m == b.runs[r].to_m);
            CHECK(is_cloud(a.runs[r].contents) || is_falling(a.runs[r].contents));
            if (is_falling(a.runs[r].contents)) {
                ++rainy;
                CHECK(r + 1 < a.count && is_cloud(a.runs[r + 1].contents));  // under a cloud
            }
            below = a.runs[r].to_m;
        }
    }
    std::printf("    %d of 400 columns rain or snow\n", rainy);
}

TEST_CASE(single_clouds_change_slowly_and_drift_with_the_wind) {
    const Vec3 dir = cloudy_place();
    const Vec3 wind{0.0, 0.0, 0.0};
    double minute = 0.0, hours = 0.0;
    for (int i = 0; i < 200; ++i) {
        const Vec3 d = beside(dir, i * 300.0, 0.0);
        const double now = shape().pattern(d, sea_radius(), kT, wind, 0, CloudShape::kOctaves);
        minute += std::abs(shape().pattern(d, sea_radius(), kT + 1.0 / 1440.0, wind, 0, CloudShape::kOctaves) - now);
        hours += std::abs(shape().pattern(d, sea_radius(), kT + 0.5, wind, 0, CloudShape::kOctaves) - now);
    }
    CHECK(minute < 0.2 * hours);
    // With a wind, a minute later the pattern is where the wind took it.
    const TangentFrame f = tangent_frame(dir);
    const Vec3 east_wind = f.east * 10.0;  // m/s
    double carried = 0.0, still = 0.0;
    for (int i = 0; i < 200; ++i) {
        const Vec3 d = beside(dir, i * 150.0, 0.0);
        const Vec3 downwind = beside(dir, i * 150.0 + 600.0, 0.0);
        const double now = shape().pattern(d, sea_radius(), kT, east_wind, 0, CloudShape::kOctaves);
        const double later = kT + 60.0 / 86400.0;
        carried += std::abs(shape().pattern(downwind, sea_radius(), later, east_wind, 0, CloudShape::kOctaves) - now);
        still += std::abs(shape().pattern(d, sea_radius(), later, east_wind, 0, CloudShape::kOctaves) - now);
    }
    CHECK(carried < 0.5 * still);
}

TEST_CASE(sky_chunks_have_translucent_faces_made_again_the_same) {
    const DeepBall world({.radius = sea_radius() + 20'000.0, .depth = 45});
    const DeepBall ball({.radius = world.radius(), .depth = world.depth() - 2 * DeepClouds::kCloudLevel});
    // The chunk of the cells a little over a cloud's base.
    const Vec3 dir = cloudy_place();
    const WeatherPoint p = cloudy_map().at(dir);
    const auto cell = ball.locate(dir * (sea_radius() + p.base_m + 100.0));
    CHECK(cell.has_value());
    const ChunkKey key = ball.chunk_of(*cell, 0);
    const ChunkMesh a = sky_chunk_mesh(ball, key, shape(), cloudy_map(), sea_radius(), kT);
    const ChunkMesh b = sky_chunk_mesh(ball, key, shape(), cloudy_map(), sea_radius(), kT);
    CHECK(!a.empty());
    CHECK(a.opaque.empty());
    CHECK(a.vertices.size() == b.vertices.size() && a.translucent == b.translucent);
    for (const ChunkVertex& v : a.vertices) {
        CHECK(is_cloud(v.contents()) || is_falling(v.contents()));
    }
    // Far under the sea level, nothing.
    const auto deep = ball.locate(dir * (sea_radius() - 3000.0));
    CHECK(deep.has_value());
    CHECK(sky_chunk_mesh(ball, ball.chunk_of(*deep, 0), shape(), cloudy_map(), sea_radius(), kT).empty());
}

TEST_CASE(deep_clouds_make_the_sky_around_the_eye_when_it_moves_or_time_goes_on) {
    const DeepBall world({.radius = sea_radius() + 20'000.0, .depth = 45});
    DeepClouds sky(test::base_scene().models.clouds, seed(), world, sea_radius(), {.in_background = false});
    const Vec3 eye = cloudy_place() * (sea_radius() + 300.0);
    CHECK(!sky.take());
    sky.update(eye, 700.0, kT, kT);
    const auto first = sky.take();
    CHECK(first.has_value());
    std::size_t triangles = 0;
    for (const auto& m : first->meshes) triangles += m->triangle_count();
    std::printf("    %zu chunks picked, %zu with faces, %.1f k triangles, made in %.2f s\n", first->chunks,
                first->meshes.size(), static_cast<double>(triangles) / 1000.0, first->seconds);
    CHECK(first->chunks > 0 && !first->meshes.empty());
    CHECK(sky.map() != nullptr);
    CHECK(sky.weather_at(eye).cover > 0.0);
    // Not again for a small move or a moment.
    sky.update(eye + Vec3{1.0, 0.0, 0.0}, 700.0, kT, kT + 1.0 / 86400.0);
    CHECK(!sky.take());
    sky.update(eye, 700.0, kT, kT + 2.0 * DeepClouds::kStepDays);
    const auto second = sky.take();
    CHECK(second.has_value());
    // Only the finest chunks are made again; the others are kept, as they were.
    std::printf("    a moment later, %zu chunks of %zu made again\n", second->made, second->chunks);
    CHECK(second->made < second->chunks);
    std::size_t kept = 0;
    for (const auto& m : second->meshes) {
        for (const auto& before : first->meshes) kept += m == before ? 1u : 0u;
    }
    CHECK(kept > 0);
    // A cell of cloud in the sky over the eye is cloud at its middle.
    const SkyColumn column = sky.column_at(eye);
    for (std::size_t r = 0; r < column.count; ++r) {
        const double middle = 0.5 * (column.runs[r].from_m + column.runs[r].to_m);
        CHECK(sky.contents_at(eye.normalized() * (sea_radius() + middle)) == column.runs[r].contents);
    }
}

TEST_CASE(deep_clouds_are_made_in_the_background) {
    const DeepBall world({.radius = sea_radius() + 20'000.0, .depth = 45});
    DeepClouds sky(test::base_scene().models.clouds, seed(), world, sea_radius());
    const Vec3 eye = cloudy_place() * (sea_radius() + 300.0);
    sky.update(eye, 700.0, kT, kT);
    CHECK(sky.making());
    std::optional<DeepClouds::Sky> made;
    for (int i = 0; i < 6000 && !made; ++i) {
        made = sky.take();
        if (!made) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(made.has_value() && !sky.making());
}

TEST_CASE(rain_and_snow_fall_around_the_eye_fixed_to_the_world) {
    const Vec3 eye = cloudy_place() * (sea_radius() + 500.0);
    const auto rain = static_cast<std::uint8_t>(SkyContents::Rain);
    const auto snow = static_cast<std::uint8_t>(SkyContents::Snow);
    CHECK(falling_streaks(eye, cloud_contents(clouds::CloudGenus::Cumulus), 20.0, {}, 1.0).empty());
    const std::vector<FallingStreak> light = falling_streaks(eye, rain, 2.0, {}, 1.0);
    const std::vector<FallingStreak> hard = falling_streaks(eye, rain, 40.0, {}, 1.0);
    CHECK(!light.empty() && hard.size() > 2 * light.size());
    const Vec3 down = -eye.normalized();
    for (const FallingStreak& s : hard) {
        // Within the box around the eye, the tail over the head.
        for (const double v : {s.head.x, s.head.y, s.head.z}) CHECK(std::abs(v) <= 0.5 * kFallingBoxM + 1e-9);
        CHECK(dot(s.head - s.tail, down) > 0.0);
    }
    // A little later the drops have fallen; from an eye moved a little, they
    // are where they were in the world.
    const std::vector<FallingStreak> later = falling_streaks(eye, rain, 40.0, {}, 1.05);
    const Vec3 step{0.3, -0.2, 0.1};
    const std::vector<FallingStreak> moved = falling_streaks(eye + step, rain, 40.0, {}, 1.0);
    int fallen = 0, fixed = 0;
    for (std::size_t i = 0; i < hard.size(); ++i) {
        fallen += dot(later[i].head - hard[i].head, down) > 0.3 ? 1 : 0;
        fixed += (moved[i].head + step - hard[i].head).length() < 1e-6 ? 1 : 0;
    }
    CHECK(fallen > static_cast<int>(hard.size()) * 9 / 10);
    CHECK(fixed > static_cast<int>(hard.size()) * 9 / 10);  // but those that wrapped around
    // Snow falls slower, in shorter streaks.
    const std::vector<FallingStreak> flakes = falling_streaks(eye, snow, 40.0, {}, 1.0);
    CHECK(!flakes.empty() && (flakes[0].head - flakes[0].tail).length() < (hard[0].head - hard[0].tail).length());
}
