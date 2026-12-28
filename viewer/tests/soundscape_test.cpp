// Tests of what is heard where the eye is (no window or audio device).
#include "scene/soundscape.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kFrame = 1.0 / 60.0;

const DeepWorld& world() {
    static const DeepWorld made(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    return made;
}

HeardWater at(double distance_m, double speed_m_s = 1.0) { return {distance_m, Vec3{1.0, 0.0, 0.0}, speed_m_s}; }

/// A place on the shore: dry land with sea within some metres.
Vec3 shore() {
    const DeepCamera land = world().stand(20.0, 10.0);
    const Vec3 from = land.eye.normalized();
    const DeepCamera::Frame l = land.local();
    const auto elevation = [&](const Vec3& d) { return world().terrain().elevation(d, 0); };
    for (int k = 0; k < 16; ++k) {
        const double angle = 0.39 * k;
        const Vec3 way = l.ahead * std::cos(angle) + l.right * std::sin(angle);
        for (double far = 0.001; far < 1.5; far += 0.001) {
            double dry = far - 0.001, wet = far;
            const auto dir = [&](double x) { return from * std::cos(x) + way * std::sin(x); };
            if (elevation(dir(wet)) >= 0.0) continue;
            while (wet - dry > 1e-7) {
                const double mid = 0.5 * (dry + wet);
                (elevation(dir(mid)) < 0.0 ? wet : dry) = mid;
            }
            return dir(dry);
        }
    }
    CHECK(false);
    return from;
}

}  // namespace

TEST_CASE(sound_mix_fades_with_the_distance) {
    Surroundings around;
    around.river = at(2.0);
    around.coast = at(5.0);
    around.sea = at(5.0);
    const SoundMix near = sound_mix(around);
    around.river = at(80.0);
    around.coast = at(300.0);
    around.sea = at(300.0);
    const SoundMix far = sound_mix(around);
    CHECK(near.river > 0.4 && near.coast > 0.5 && near.sea > 0.5);
    CHECK(far.river > 0.0 && far.river < 0.3 * near.river);
    CHECK(far.coast > 0.0 && far.coast < 0.3 * near.coast);
    around.sea = at(WaterAround::kReachM);
    CHECK(sound_mix(around).sea == 0.0);

    const SoundMix none = sound_mix(Surroundings{});
    CHECK(none.river == 0.0 && none.coast == 0.0 && none.sea == 0.0 && none.rain == 0.0);
}

TEST_CASE(sound_mix_follows_the_weather) {
    Surroundings around;
    around.wind_m_s = 3.0;
    const double breeze = sound_mix(around).wind;
    around.wind_m_s = 18.0;
    const double gale = sound_mix(around).wind;
    CHECK(breeze > 0.0 && gale > 2.0 * breeze);

    around.rain_mm_day = 5.0;
    const double drizzle = sound_mix(around).rain;
    around.rain_mm_day = 60.0;
    const double pours = sound_mix(around).rain;
    CHECK(drizzle > 0.0 && pours > 2.0 * drizzle);
    around.roofed = true;
    CHECK(sound_mix(around).rain < pours);
}

TEST_CASE(sound_mix_is_silent_in_space_and_deep_in_a_cave) {
    Surroundings around;
    around.wind_m_s = 15.0;
    around.rain_mm_day = 30.0;
    around.over_ground_m = around.over_sea_m = 200'000.0;
    CHECK(sound_mix(around).wind == 0.0 && sound_mix(around).rain == 0.0);
    around.over_sea_m = 100.0;
    around.over_ground_m = -40.0;
    CHECK(sound_mix(around).wind == 0.0 && sound_mix(around).rain == 0.0);
    around.over_ground_m = 1.7;
    around.under_water = true;
    CHECK(sound_mix(around).wind == 0.0 && sound_mix(around).muffled == 1.0);
}

TEST_CASE(sound_mix_a_river_comes_from_its_side) {
    Surroundings around;
    around.right = Vec3{1.0, 0.0, 0.0};
    around.river = at(20.0, 2.5);
    CHECK(sound_mix(around).river_pan > 0.9 && sound_mix(around).river_rush == 1.0);
    around.right = Vec3{-1.0, 0.0, 0.0};
    around.river = at(20.0, 0.3);
    CHECK(sound_mix(around).river_pan < -0.9 && sound_mix(around).river_rush == 0.0);
}

TEST_CASE(water_around_finds_the_coast) {
    const Vec3 dir = shore();
    const double sea = world().terrain().sea_radius();
    const Vec3 eye = dir * (sea + world().surface_elevation(dir) + 1.7);
    WaterAround around;
    for (int i = 0; i < 300; ++i) around.look(world(), eye);
    const auto coast = around.coast(eye), water = around.sea(eye);
    CHECK(coast && coast->distance_m < 12.0);
    CHECK(water && water->distance_m < 12.0);
    CHECK(!around.river(eye));
    // Far over it, nothing is left.
    const Vec3 high = dir * (sea + 5'000.0);
    around.look(world(), high);
    CHECK(!around.coast(high) && !around.sea(high));
}

TEST_CASE(water_around_finds_a_river) {
    // Over dry land, a river along a great circle.
    const terrain::DeepTerrainParams params;
    const DeepWorld dry(params, DeepWorldOptions{});
    const DeepCamera camera = dry.stand(20.0, 10.0);
    const Vec3 middle = camera.eye.normalized();
    const DeepCamera::Frame l = camera.local();
    const double radius = dry.terrain().sea_radius();
    const double level = std::max(5.0, dry.terrain().elevation(middle, 0));
    terrain::RiverStretch river;
    river.from = (middle - l.ahead * (3'000.0 / radius)).normalized();
    river.to = (middle + l.ahead * (3'000.0 / radius)).normalized();
    river.width_m = 30.0;
    river.depth_m = 3.0;
    river.levels_m = {level + 1.0, level};
    const auto waters = std::make_shared<const terrain::DeepWaters>(
        std::vector{river}, std::vector<terrain::LakeArea>{}, radius);
    const DeepWorld wet(params, DeepWorldOptions{}, waters);
    const Vec3 there = waters->unwarp(middle);
    const Vec3 eye = there * (radius + wet.surface_elevation(there) + 1.7);
    WaterAround around;
    for (int i = 0; i < 300; ++i) around.look(wet, eye);
    const auto heard = around.river(eye);
    CHECK(heard && heard->distance_m < 60.0 && heard->speed_m_s > 0.0);
    around.forget();
    CHECK(!around.river(eye));
    // Nor does the land on the way to it hide it from farther off.
    const Vec3 off = waters->unwarp((middle + l.right * (90.0 / radius)).normalized());
    const Vec3 far = off * (radius + wet.surface_elevation(off) + 1.7);
    for (int i = 0; i < 1'500; ++i) around.look(wet, far);
    const auto from_far = around.river(far);
    CHECK(from_far && from_far->distance_m > 30.0 && from_far->distance_m < 200.0);
}

TEST_CASE(footsteps_come_with_the_way_walked) {
    DeepCamera camera = world().stand(20.0, 10.0, DeepWalker::kEyeHeight);
    DeepWalker walker;
    walker.set_walking(true);
    Footsteps steps;
    Theme theme = default_theme();
    const auto feet = [&](const DeepInput& input, double seconds) {
        std::vector<Footfall> out;
        for (double t = 0.0; t < seconds; t += kFrame) {
            walker.step(world(), camera, input, kFrame);
            if (const auto foot = steps.step(world(), camera, walker, theme, kFrame)) out.push_back(*foot);
        }
        return out;
    };
    (void)feet({}, 1.0);  // it settles on the ground
    CHECK(feet({}, 2.0).empty());

    const Vec3 from = camera.eye;
    const std::vector<Footfall> walk = feet({.forward = 1.0}, 4.0);
    const double way = (camera.eye - from).length();
    CHECK(way > 5.0);
    CHECK(static_cast<double>(walk.size()) > 0.5 * way / Footsteps::stride_m(walker.speed()));
    CHECK(static_cast<double>(walk.size()) < 1.5 * way / Footsteps::stride_m(walker.speed()) + 2.0);
    // On bare rock, one foot and the other.
    CHECK(std::ranges::all_of(walk, [](const Footfall& f) { return f.footing == Footing::Stone; }));
    CHECK(walk.size() > 1 && walk[0].pan * walk[1].pan < 0.0);

    // As the theme has it.
    theme.materials[static_cast<std::size_t>(terrain::DeepMaterial::Rock)].step = Footing::Snow;
    const std::vector<Footfall> crunch = feet({.forward = 1.0}, 2.0);
    CHECK(!crunch.empty() && crunch[0].footing == Footing::Snow);

    // A jump sounds once, as it lands.
    (void)feet({}, 0.5);
    walker.step(world(), camera, {.jump = true}, kFrame);
    CHECK(!steps.step(world(), camera, walker, theme, kFrame));
    CHECK(feet({}, 2.0).size() == 1);

    // Flying, there are none.
    walker.set_walking(false);
    CHECK(feet({.forward = 1.0}, 1.0).empty());
}
