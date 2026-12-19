// Tests of the clouds, their storms and their rain.
#include "planet_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>
#include <sphorex/sphorex.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;
using namespace sphorex::climate;
using namespace sphorex::clouds;
using namespace sphorex::star;
using namespace sphorex_test;

namespace {

/// Random directions, the same every run.
std::vector<Vec3> random_directions() {
    std::vector<Vec3> dirs;
    std::uint64_t h = 1;
    auto unit = [&]() { return static_cast<double>((h = mix64(h)) >> 11) * 0x1.0p-52 - 1.0; };
    while (dirs.size() < 3000) {
        const double x = unit();
        const double y = unit();
        const double z = unit();
        const Vec3 d{x, y, z};
        if (d.length_squared() <= 1.0 && d.length_squared() > 1e-6) dirs.push_back(d.normalized());
    }
    return dirs;
}

CloudParams stormless() {
    CloudParams p;
    p.storms = 0;
    return p;
}

}  // namespace

TEST_CASE(clouds_probes_interpolate) {
    const CloudField& clouds = *test_clouds();
    const std::vector<Vec3> dirs = random_directions();
    // Probes interpolate within the mesh.
    for (std::size_t s = 0; s < dirs.size(); s += 50) {
        const CloudField::Probe p = clouds.probe(dirs[s]);
        double sum = 0.0;
        for (double w : p.weight) sum += w;
        CHECK_NEAR(sum, 1.0, 1e-12);
    }
}

TEST_CASE(clouds_follow_the_cover_of_the_model) {
    const CloudField& clouds = *test_clouds();  // whole systems: the single clouds cover less (see below)
    const std::vector<Vec3> dirs = random_directions();
    // On average the clouds hide what the model says, and only where it has clouds.
    const CloudField::Frame frame = clouds.frame(40.0);
    CHECK(frame.cover.size() == 12288 / 2 + 2);  // the clouds' own finer mesh: its vertices (Euler)
    CHECK(frame.wind.size() == frame.cover.size() && frame.origin.size() == frame.cover.size());
    double seen = 0.0;
    double model = 0.0;
    for (const Vec3& d : dirs) {
        const CloudField::Sample s = clouds.sample(clouds.probe(d), frame);
        CHECK(s.cover >= 0.0 && s.cover <= 1.0);
        CHECK(std::abs(dot(s.wind, d)) < 1e-9);
        if (s.cell_cover <= 1e-4) CHECK(s.cover == 0.0);
        seen += s.cover;
        model += s.cell_cover;
    }
    const auto count = static_cast<double>(dirs.size());
    CHECK_NEAR(seen / count, model / count, 0.06);
    CHECK(clouds.threshold(0.2) > clouds.threshold(0.8));
    for (const double c : {0.05, 0.3, 0.77}) CHECK_NEAR(clouds.share_above(clouds.threshold(c)), c, 1e-9);
    CHECK(clouds.share_above(1e9) == 0.0 && clouds.share_above(-1e9) == 1.0);
}

TEST_CASE(clouds_thickness_shares_out_their_water) {
    const CloudField& clouds = *test_clouds();
    const std::vector<Vec3> dirs = random_directions();
    const CloudField::Frame frame = clouds.frame(40.0);
    // The thickness shares out the clouds' water: its mean over them is 1.
    double thick = 0.0;
    double in_clouds = 0.0;
    for (const Vec3& d : dirs) {
        const CloudField::Sample s = clouds.sample(clouds.probe(d), frame);
        CHECK(s.thickness >= 0.0 && s.thickness <= 2.0);
        if (s.thickness > 0.0 && s.cell_cover > 1e-4) {
            thick += s.thickness;
            in_clouds += 1.0;
        }
    }
    CHECK_NEAR(thick / in_clouds, 1.0, 0.1);
}

TEST_CASE(clouds_come_from_the_seed) {
    const CloudField& clouds = *test_clouds();
    const std::vector<Vec3> dirs = random_directions();
    const auto count = static_cast<double>(dirs.size());
    // The same seed draws the same clouds; another seed, others.
    const CloudField same(test_world().climate, CloudParams{}, 42);
    const CloudField other(test_world().climate, CloudParams{}, 43);
    double differ = 0.0;
    for (std::size_t s = 0; s < dirs.size(); s += 10) {
        const CloudField::Origins calm{dirs[s], dirs[s]};
        CHECK(same.pattern(calm, 3.0) == clouds.pattern(calm, 3.0));
        differ += std::abs(other.pattern(calm, 3.0) - clouds.pattern(calm, 3.0));
    }
    CHECK(differ > 0.05 * count / 10.0);
}

TEST_CASE(clouds_pattern_drifts_with_the_wind) {
    const std::shared_ptr<const ClimateMap>& m = test_world().climate.shared_map();
    const CloudField& clouds = *test_clouds();
    const std::vector<Vec3> dirs = random_directions();
    const double radius_m = m->planet_radius_km() * 1000.0;
    // The clouds drift with the wind, however it changes from place to place:
    // hours later, the pattern where the wind has carried the air is closer
    // to what it was than the pattern in place (it also evolves, so it is
    // not the same).
    const double t0 = 40.3;
    const double hours = 6.0;
    const CloudField::Frame before = clouds.frame(t0);
    const CloudField::Frame after = clouds.frame(t0 + hours / 24.0);
    double moved = 0.0;
    double still = 0.0;
    for (std::size_t s = 0; s < dirs.size(); s += 3) {
        const CloudField::Probe from = clouds.probe(dirs[s]);
        Vec3 at = dirs[s];
        for (int step = 0; step < 6; ++step) {
            const Vec3 wind = clouds.sample(clouds.probe(at), before).wind;
            at = (at + wind * (hours * 600.0 / radius_m)).normalized();
        }
        const double now = clouds.pattern(clouds.origins(from, before), t0);
        const double later = t0 + hours / 24.0;
        moved += std::abs(clouds.pattern(clouds.origins(clouds.probe(at), after), later) - now);
        still += std::abs(clouds.pattern(clouds.origins(from, after), later) - now);
    }
    CHECK(moved < 0.6 * still);
}

TEST_CASE(clouds_drawn_drift_with_the_wind) {
    // The clouds as drawn, with the cover and water of their air, drift too.
    const std::shared_ptr<const ClimateMap>& m = test_world().climate.shared_map();
    const CloudField& clouds = *test_clouds();
    const std::vector<Vec3> dirs = random_directions();
    const double radius_m = m->planet_radius_km() * 1000.0;
    const double t0 = 40.3;
    const double hours = 6.0;
    const CloudField::Frame before = clouds.frame(t0);
    const CloudField::Frame after = clouds.frame(t0 + hours / 24.0);
    double carried = 0.0;
    double in_place = 0.0;
    for (std::size_t s = 0; s < dirs.size(); s += 3) {
        const CloudField::Probe from = clouds.probe(dirs[s]);
        Vec3 at = dirs[s];
        for (int step = 0; step < 6; ++step) {
            at = (at + clouds.sample(clouds.probe(at), before).wind * (hours * 600.0 / radius_m)).normalized();
        }
        const double now = clouds.genera().cloud_depth_km(clouds.sample(from, before));
        carried += std::abs(clouds.genera().cloud_depth_km(clouds.sample(clouds.probe(at), after)) - now);
        in_place += std::abs(clouds.genera().cloud_depth_km(clouds.sample(from, after)) - now);
    }
    CHECK(carried < 0.7 * in_place);
}

TEST_CASE(clouds_have_no_seams) {
    const std::shared_ptr<const ClimateMap>& m = test_world().climate.shared_map();
    const CloudField& clouds = *test_clouds();
    const double t0 = 40.3;
    const CloudField::Frame before = clouds.frame(t0);
    // The clouds have no seams between the cells of the mesh: on either side
    // of an edge the air's origins and the model's state are the same.
    const SurfaceMesh& mesh = m->mesh();
    for (std::size_t i = 0; i < mesh.size(); i += 7) {
        const auto [p, q] = mesh.tri(i).edge(static_cast<int>(i % 3));
        const Vec3 on_edge = (p * 0.3 + q * 0.7).normalized();
        const Vec3 in = (mesh.centroid(i) - on_edge) * 1e-7;
        const CloudField::Probe inside = clouds.probe(on_edge + in);
        const CloudField::Probe outside = clouds.probe(on_edge - in);
        const CloudField::Origins a = clouds.origins(inside, before);
        const CloudField::Origins b = clouds.origins(outside, before);
        for (std::size_t j = 0; j < 2; ++j) CHECK((a[j] - b[j]).length() < 1e-5);
        const CloudField::Sample sa = clouds.sample(inside, before);
        const CloudField::Sample sb = clouds.sample(outside, before);
        CHECK_NEAR(sa.cell_cover, sb.cell_cover, 1e-5);
        CHECK_NEAR(sa.cloud_water_mm, sb.cloud_water_mm, 1e-5);
        CHECK_NEAR(sa.humidity, sb.humidity, 1e-5);
        CHECK_NEAR(sa.cover, sb.cover, 1e-3);
    }
}

TEST_CASE(clouds_without_wind) {
    const std::shared_ptr<const ClimateMap>& m = test_world().climate.shared_map();
    const std::shared_ptr<const Precipitation>& pr = test_world().climate.shared_precipitation();
    const StarSystem& earth = test_world().star;
    const CloudField& clouds = *test_clouds();
    const std::vector<Vec3> dirs = random_directions();
    const double t0 = 40.3;
    // Without wind the air stays where it is, and the clouds still change.
    PrecipitationParams windless;
    windless.cloud_wind_scale = 0.0;
    windless.thermal_wind = 0.0;
    const CloudField calm_clouds({m, std::make_shared<const Precipitation>(*m, earth, windless, pr.get())}, stormless(), 42);
    CHECK(calm_clouds.storms(t0, t0).empty());
    const CloudField::Frame calm_frame = calm_clouds.frame(t0);
    for (std::size_t s = 0; s < dirs.size(); s += 50) {
        for (const Vec3& o : calm_clouds.origins(calm_clouds.probe(dirs[s]), calm_frame)) {
            CHECK((o - dirs[s]).length() < 1e-12);
        }
    }
    const CloudField::Origins calm{dirs[0], dirs[0]};
    CHECK(clouds.pattern(calm, 0.0) != clouds.pattern(calm, 0.4));
}

TEST_CASE(clouds_storms_travel_and_turn) {
    const std::shared_ptr<const ClimateMap>& m = test_world().climate.shared_map();
    const CloudField& clouds = *test_clouds();
    const double radius_m = m->planet_radius_km() * 1000.0;
    const double t0 = 40.3;
    const CloudField::Frame before = clouds.frame(t0);
    // Storms: lows in the mid-latitudes that travel, and whose winds turn
    // anticlockwise around them in the north and clockwise in the south.
    const std::vector<CloudField::Storm> lows = clouds.storms(t0, t0);
    const std::vector<CloudField::Storm> soon = clouds.storms(t0, t0 + 0.01);
    CHECK(!lows.empty() && lows.size() <= 2u * static_cast<std::size_t>(CloudParams{}.storms));
    const CloudField still_air(test_world().climate, stormless(), 42);
    const CloudField::Frame no_storms = still_air.frame(t0);
    std::size_t strong = 0;
    for (const CloudField::Storm& low : lows) {
        CHECK(low.strength >= 0.0 && low.strength < 1.5);
        CHECK(low.turn * low.center.z > 0.0);
        // No jumps: a moment later it is still about there.
        double nearest = 10.0;
        for (const CloudField::Storm& s : soon) nearest = std::min(nearest, angle_between(s.center, low.center));
        CHECK(low.strength < 0.05 || nearest * radius_m < 0.01 * 86400.0 * 60.0);
        if (low.strength < 0.4) continue;
        ++strong;
        const TangentFrame f = tangent_frame(low.center);
        const double reach = CloudParams{}.storm_radius_km * 1000.0 / radius_m;
        double around = 0.0;
        for (int q = 0; q < 8; ++q) {
            const double a = q * kPi / 4.0;
            const Vec3 at = (low.center + (f.east * std::cos(a) + f.north * std::sin(a)) * reach).normalized();
            const Vec3 ahead = f.north * std::cos(a) - f.east * std::sin(a);  // anticlockwise
            const Vec3 added = clouds.sample(clouds.probe(at), before).wind - still_air.sample(still_air.probe(at), no_storms).wind;
            around += dot(added, ahead) / 8.0;
        }
        CHECK(around * low.turn > 0.0);
    }
    CHECK(strong > 0);
}

TEST_CASE(clouds_storms_bring_weather) {
    const std::shared_ptr<const ClimateMap>& m = test_world().climate.shared_map();
    const std::shared_ptr<const Precipitation>& pr = test_world().climate.shared_precipitation();
    const CloudField& clouds = *test_clouds();
    const double radius_m = m->planet_radius_km() * 1000.0;
    const double t0 = 40.3;
    const std::vector<CloudField::Storm> lows = clouds.storms(t0, t0);
    const CloudField still_air(test_world().climate, stormless(), 42);
    // The storms' weather: rain under their clouds, taken from around them (the
    // total stays), warm air ahead of them and cold behind (their winds blow
    // from the equator there, and from the pole here).
    const CloudField::Weather weather = clouds.weather(t0, t0);
    const SurfaceMesh fine(8);  // the clouds' mesh
    CHECK(weather.rain.size() == fine.vertices().size() && weather.warmth_k.size() == weather.rain.size());
    const VertexField<double> season_rain = m->mesh().at_vertices(pr->precipitation().field(t0));
    double rain_before = 0.0;
    double rain_after = 0.0;
    double most = 0.0;
    double warmest = 0.0;
    double coldest = 0.0;
    for (std::size_t v = 0; v < fine.vertices().size(); ++v) {
        const std::size_t i = surface_index(locate_surface(fine.vertices()[v], m->mesh_depth()));
        const std::array<std::uint32_t, 3> corner = m->mesh().cell_vertices(i);
        const std::array<double, 3> part = m->mesh().vertex_weights(i, fine.vertices()[v]);
        double mm = 0.0;
        for (std::size_t j = 0; j < 3; ++j) mm += season_rain[corner[j]] * part[j];
        rain_before += fine.vertex_area(v) * mm;
        rain_after += fine.vertex_area(v) * mm * weather.rain[v];
        most = std::max(most, weather.rain[v]);
        warmest = std::max(warmest, weather.warmth_k[v]);
        coldest = std::min(coldest, weather.warmth_k[v]);
    }
    CHECK_NEAR(rain_after, rain_before, 1e-9 * rain_before);
    CHECK(most > 1.5);
    CHECK(warmest > 2.0 && warmest <= CloudField::kMaxStormWarmth);
    CHECK(coldest < -2.0 && coldest >= -CloudField::kMaxStormWarmth);
    double contrast = 0.0;
    for (const CloudField::Storm& low : lows) {
        const Vec3 east = tangent_frame(low.center).east * (CloudParams{}.storm_radius_km * 1000.0 / radius_m);
        contrast += low.strength * (CloudField::at(clouds.probe((low.center + east).normalized()), weather.warmth_k) -
                                    CloudField::at(clouds.probe((low.center - east).normalized()), weather.warmth_k));
    }
    CHECK(contrast > 0.0);
    const CloudField::Weather quiet = still_air.weather(t0, t0);
    for (std::size_t v = 0; v < quiet.rain.size(); v += 97) CHECK(quiet.rain[v] == 1.0 && quiet.warmth_k[v] == 0.0);
}

TEST_CASE(clouds_base_and_depth) {
    const std::shared_ptr<const Precipitation>& pr = test_world().climate.shared_precipitation();
    const CloudField& clouds = *test_clouds();
    // Heights: the base at the condensation level (the lowest in saturated
    // air, higher in drier air), the depth holding the cloud's water.
    const double a_per_k = pr->params().vapor_per_k;
    const double lowest = clouds.params().lowest_base_km;
    CHECK_NEAR(clouds.genera().cloud_base_km(cloud_sample(0, 0, 0, 1.0)), lowest, 1e-12);
    CHECK_NEAR(clouds.genera().cloud_base_km(cloud_sample(0, 0, 0, 0.8)), lowest + 0.125 * std::log(1.0 / 0.8) / a_per_k, 1e-12);
    CHECK(clouds.genera().cloud_base_km(cloud_sample(0, 0, 0, 0.4)) > clouds.genera().cloud_base_km(cloud_sample(0, 0, 0, 0.7)));
    // The bases are lower in the cores of the systems and higher at their
    // edges, and higher or lower from one single cloud to the next, never
    // under the ground around.
    // (Air dry enough for a base over the relief, which never goes under the ground.)
    CloudField::Sample point = cloud_sample(1.0, 0.5, 0.2, 0.6);
    const double mean_base = clouds.genera().cloud_base_km(point);
    const double relief = clouds.params().base_relief_km;
    CHECK(mean_base > relief);
    CHECK(relief > 0.0 && clouds.genera().local_base_km(point) == mean_base);  // thickness 1, no shift
    point.thickness = 2.0;
    CHECK_NEAR(clouds.genera().local_base_km(point), mean_base - 0.5 * relief, 1e-12);
    point.thickness = 0.0;
    CHECK_NEAR(clouds.genera().local_base_km(point), mean_base + 0.5 * relief, 1e-12);
    point.thickness = 1.0;
    point.base_shift = -1.0;
    CHECK_NEAR(clouds.genera().local_base_km(point), mean_base - relief, 1e-12);
    point.base_shift = 0.0;
    CloudParams steep = clouds.params();
    steep.lowest_base_km = 0.0;
    steep.base_relief_km = 5.0;
    const CloudField low(test_world().climate, steep, 42);
    point.thickness = 2.0;
    CHECK(low.genera().local_base_km(point) == 0.0);
    steep.base_relief_km = -1.0;
    CHECK_THROWS(CloudField(test_world().climate, steep, 42));
    CHECK_NEAR(clouds.genera().cloud_depth_km(cloud_sample(1.0, 0.5, 0.0, 0.0)), 0.0, 1e-12);
    const CloudField::Sample wet = cloud_sample(1.0, 0.5, 0.4, 0.0);
    CHECK_NEAR(clouds.genera().cloud_depth_km(wet), 0.4 / 0.5 / clouds.params().water_content_g_m3, 1e-12);
    CHECK(clouds.genera().body_depth_km(wet) == clouds.genera().cloud_depth_km(wet));  // whole systems
    // With single clouds, the mean one (thickness and puff 1) is a little
    // deeper than the mean (the root of their product has a mean of 8/9), and
    // its body as deep as its genus typically is where its water is that
    // deep, the square root of their ratio elsewhere.
    const CloudField single(test_world().climate, CloudParams{}, 42);
    CHECK_NEAR(single.genera().cloud_depth_km(wet), 9.0 / 8.0 * clouds.genera().cloud_depth_km(wet), 1e-12);
    const double typical = CloudGenera::typical_depth_km(single.genera().genus(wet));
    CHECK_NEAR(single.genera().body_depth_km(wet), typical * std::sqrt(single.genera().cloud_depth_km(wet) / typical), 1e-12);
    // The towers stop under the tropopause, the deepest at it and the
    // thinnest kTopSpread of it lower; their tops bend over near the limit,
    // and are left alone well under it.
    CloudField::Sample tower = wet;
    const double tropopause = single.params().tropopause_km;
    tower.thickness = tower.puff = 2.0;
    CHECK_NEAR(single.genera().top_limit_km(tower), tropopause, 1e-12);
    tower.thickness = tower.puff = 0.0;
    CHECK_NEAR(single.genera().top_limit_km(tower), (1.0 - CloudGenera::kTopSpread) * tropopause, 1e-12);
    tower.thickness = tower.puff = 1.0;
    const double limit = single.genera().top_limit_km(tower);
    CHECK(limit > (1.0 - CloudGenera::kTopSpread) * tropopause && limit < tropopause);
    const double low_base = limit - CloudGenera::kTopSoftKm - single.genera().body_depth_km(tower) - 0.1;
    CHECK_NEAR(single.genera().top_km(tower, low_base), low_base + single.genera().body_depth_km(tower), 1e-12);
    double last = single.genera().top_km(tower, low_base);
    for (double base = low_base; base < limit + 20.0; base += 0.25) {
        const double top = single.genera().top_km(tower, base);
        CHECK(top >= last && top < limit);
        last = top;
    }
    CHECK(last > limit - 0.2);
    CHECK(CloudGenera::typical_depth_km(CloudGenus::Stratus) < CloudGenera::typical_depth_km(CloudGenus::Cumulus) &&
          CloudGenera::typical_depth_km(CloudGenus::Cumulus) < CloudGenera::typical_depth_km(CloudGenus::Cumulonimbus));
    CHECK(clouds.genera().cloud_depth_km(cloud_sample(1.0, 0.5, 0.8, 0.0)) > clouds.genera().cloud_depth_km(wet));
    CHECK(clouds.genera().cloud_depth_km(cloud_sample(0.5, 0.5, 0.4, 0.0)) < clouds.genera().cloud_depth_km(wet));
}

TEST_CASE(clouds_have_genera) {
    const CloudField& clouds = *test_clouds();
    // Air of a kind: its temperature and ascent, its humidity (the base: 0.9
    // low, 0.4 middle, 0.1 high), its cover, cloud water (the depth) and rain.
    auto air = [](double t_c, double ascent_ms, double humidity, double cell_cover, double water_mm, double rain) {
        CloudField::Sample s = cloud_sample(1.0, cell_cover, water_mm, humidity);
        s.temperature_c = t_c;
        s.ascent_ms = ascent_ms;
        s.rain_mm_day = rain;
        return s;
    };
    const double warm = 28.0, rising = 0.005, cool = 5.0, sinking = -0.005;
    CHECK(clouds.genera().instability(air(warm, rising, 0.9, 1.0, 2.0, 0.0)) > 0.0);
    CHECK(clouds.genera().instability(air(cool, sinking, 0.9, 1.0, 2.0, 0.0)) < 0.0);
    CloudField::Sample behind = air(cool, 0.0, 0.9, 1.0, 2.0, 0.0);
    behind.warmth_k = -CloudField::kMaxStormWarmth;  // the cold air behind a storm
    CHECK(clouds.genera().instability(behind) > clouds.genera().instability(air(cool, 0.0, 0.9, 1.0, 2.0, 0.0)));
    // Heaps in unstable air, layers in stable air; towers where they are deep.
    CHECK(clouds.genera().genus(air(warm, rising, 0.9, 1.0, 2.0, 40.0)) == CloudGenus::Cumulonimbus);
    CHECK(clouds.genera().genus(air(warm, rising, 0.9, 1.0, 2.0, 0.0)) == CloudGenus::Cumulus);
    CHECK(clouds.genera().genus(air(warm, rising, 0.9, 0.4, 0.08, 0.0)) == CloudGenus::Cumulus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.9, 1.0, 2.0, 10.0)) == CloudGenus::Nimbostratus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.9, 1.0, 2.0, 0.0)) == CloudGenus::Altostratus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.98, 0.9, 0.1, 0.0)) == CloudGenus::Stratus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.9, 0.5, 0.05, 0.0)) == CloudGenus::Stratocumulus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.4, 0.7, 0.1, 0.0)) == CloudGenus::Altostratus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.4, 0.4, 0.05, 0.0)) == CloudGenus::Altocumulus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.1, 0.9, 0.1, 0.0)) == CloudGenus::Cirrostratus);
    CHECK(clouds.genera().genus(air(warm, rising, 0.1, 0.4, 0.05, 0.0)) == CloudGenus::Cirrocumulus);
    CHECK(clouds.genera().genus(air(cool, sinking, 0.1, 0.4, 0.05, 0.0)) == CloudGenus::Cirrus);
    CHECK(clouds.genera().genus(air(-30.0, sinking, 0.9, 0.5, 0.05, 0.0)) == CloudGenus::Cirrus);  // thin and icy
    CloudField::Sample clear = air(warm, rising, 0.9, 1.0, 2.0, 40.0);
    clear.cover = 0.0;
    CHECK(clouds.genera().genus(clear) == CloudGenus::None);
    CHECK(std::string(to_string(CloudGenus::Cumulonimbus)) == "cumulonimbus" &&
          std::string(abbreviation(CloudGenus::Stratocumulus)) == "Sc");
    // On the planet several genera form, the heaps mostly in the tropics.
    const CloudField::Frame at40 = clouds.frame(40.0);
    std::array<int, kCloudGenusCount> count{};
    int tropical_heaps = 0, heaps = 0;
    for (int i = 0; i < 4000; ++i) {
        const double z = -1.0 + 2.0 * (i + 0.5) / 4000.0;
        const double phi = 2.399963 * i;  // golden-angle spiral
        const double r = std::sqrt(1.0 - z * z);
        const Vec3 dir{r * std::cos(phi), r * std::sin(phi), z};
        const CloudGenus g = clouds.genera().genus(clouds.sample(clouds.probe(dir), at40));
        ++count[static_cast<std::size_t>(g)];
        if (g == CloudGenus::Cumulus || g == CloudGenus::Cumulonimbus) {
            ++heaps;
            if (std::abs(z) < 0.5) ++tropical_heaps;
        }
    }
    int kinds = 0;
    for (int g = 1; g < kCloudGenusCount; ++g) kinds += count[static_cast<std::size_t>(g)] > 0 ? 1 : 0;
    CHECK(kinds >= 6 && heaps > 0 && tropical_heaps > heaps / 2);
}

TEST_CASE(clouds_have_a_high_layer) {
    const CloudField& clouds = *test_clouds();
    // The air under them: temperature, instability, humidity and rain.
    auto air = [](double t_c, double ascent_ms, double humidity, double rain) {
        CloudField::Sample s = cloud_sample(1.0, 0.5, 0.5, humidity);
        s.temperature_c = t_c;
        s.ascent_ms = ascent_ms;
        s.rain_mm_day = rain;
        s.high_cover = 1.0;
        s.high_thickness = 1.0;
        return s;
    };
    // Some thin cirrus in damp air, more in the warm air ahead of a storm
    // and over the anvils of the storms of warm, rainy air.
    const CloudField::Sample damp = air(10.0, 0.0, 0.9, 0.0);
    CloudField::Sample ahead = damp;
    ahead.warmth_k = CloudGenera::kFrontWarmthK;
    const CloudField::Sample storms = air(28.0, 0.005, 0.9, 20.0);
    CHECK(clouds.genera().high_cell_cover(air(10.0, 0.0, 0.1, 0.0)) < clouds.genera().high_cell_cover(damp));
    CHECK(clouds.genera().high_cell_cover(damp) > 0.0 && clouds.genera().high_cell_cover(damp) <= CloudGenera::kDampCover);
    CHECK(clouds.genera().high_cell_cover(ahead) >= CloudGenera::kLayerCover && clouds.genera().high_cell_cover(ahead) < 1.0);
    CHECK(clouds.genera().anvil(storms) == 1.0 && clouds.genera().anvil(damp) == 0.0 && clouds.genera().anvil(air(28.0, 0.005, 0.9, 0.0)) == 0.0);
    CHECK(clouds.genera().high_cell_cover(storms) >= CloudGenera::kLayerCover);
    // More over the storm tracks, where the storms lift the air, but not
    // where the season's air sinks as fast as they lift it.
    CloudField::Sample lifted = damp;
    lifted.storm_ascent_ms = CloudGenera::kLiftedAscentMs;
    CHECK_NEAR(clouds.genera().high_cell_cover(lifted),
               1.0 - (1.0 - clouds.genera().high_cell_cover(damp)) * (1.0 - CloudGenera::kLiftedCover), 1e-12);
    lifted.ascent_ms = -CloudGenera::kLiftedAscentMs;
    CHECK_NEAR(clouds.genera().high_cell_cover(lifted), clouds.genera().high_cell_cover(damp), 1e-12);
    // Over the ice level, highest in warm air, deeper in the anvils.
    CHECK(clouds.genera().high_base_km(air(-40.0, 0.0, 0.9, 0.0)) == CloudGenera::kHighBaseKm);
    CHECK(clouds.genera().high_base_km(storms) > clouds.genera().high_base_km(damp) && clouds.genera().high_base_km(damp) > CloudGenera::kHighBaseKm);
    CHECK_NEAR(clouds.genera().high_depth_km(damp), clouds.params().high_depth_km, 1e-12);
    CHECK_NEAR(clouds.genera().high_depth_km(storms), CloudGenera::kAnvilDepth * clouds.params().high_depth_km, 1e-12);
    // A sheet where they cover most of the sky, ripples in unstable air, threads elsewhere.
    CloudField::Sample sheet = ahead;
    sheet.high_cell_cover = clouds.genera().high_cell_cover(sheet);
    CHECK(clouds.genera().high_genus(sheet) == CloudGenus::Cirrostratus);
    CloudField::Sample patchy = damp;
    patchy.high_cell_cover = clouds.genera().high_cell_cover(patchy);
    CHECK(clouds.genera().high_genus(patchy) == CloudGenus::Cirrus);
    patchy.temperature_c = 30.0;
    CHECK(clouds.genera().high_genus(patchy) == CloudGenus::Cirrocumulus);
    patchy.high_cover = 0.0;
    CHECK(clouds.genera().high_genus(patchy) == CloudGenus::None);
    CloudParams none = clouds.params();
    none.high_depth_km = 0.0;
    CHECK(CloudField(test_world().climate, none, 1).genera().high_cell_cover(storms) == 0.0);
    CloudParams negative = none;
    negative.high_depth_km = -1.0;
    CHECK_THROWS(CloudField(test_world().climate, negative, 1));
    // On the planet they are sampled with a pattern of their own: some of
    // the sky has them, some over other clouds and some over a clear sky.
    const CloudField::Frame at40 = clouds.frame(40.0);
    int high = 0, over_clouds = 0, over_clear = 0, n = 4000;
    for (int i = 0; i < n; ++i) {
        const double z = -1.0 + 2.0 * (i + 0.5) / n;
        const double phi = 2.399963 * i;
        const double r = std::sqrt(1.0 - z * z);
        const CloudField::Sample s = clouds.sample(clouds.probe({r * std::cos(phi), r * std::sin(phi), z}), at40);
        if (s.high_cover < 0.5) continue;
        ++high;
        ++(s.cover >= 0.5 ? over_clouds : over_clear);
    }
    CHECK(high > n / 20 && high < n / 2 && over_clouds > high / 5 && over_clear > high / 5);
}

TEST_CASE(clouds_break_into_single_clouds_with_their_own_bases) {
    const CloudField clouds(test_world().climate, CloudParams{}, 42);
    const CloudField& whole = *test_clouds();
    CHECK(whole.params().cloud_km == 0.0 && clouds.params().cloud_km > 0.0);
    const CloudField::Frame at40 = clouds.frame(40.0), whole40 = whole.frame(40.0);
    // Over the planet: the single clouds cover as much of the sky as their
    // systems leave to their genus, with domes from their edges to their cores.
    const std::vector<Vec3> dirs = random_directions();
    double single_cover = 0.0, expected = 0.0;
    bool in_range = true, whole_flat = true;
    for (const Vec3& d : dirs) {
        const CloudField::Sample s = clouds.sample(clouds.probe(d), at40);
        const CloudField::Sample w = whole.sample(whole.probe(d), whole40);
        single_cover += s.cover;
        expected += w.cover * CloudGenera::small_share(whole.genera().genus(w));
        in_range = in_range && s.cover >= 0.0 && s.cover <= 1.0 && s.puff >= 0.0 && s.puff <= 2.0 &&
                   std::abs(s.base_shift) <= 1.0;
        whole_flat = whole_flat && w.puff == 1.0 && w.base_shift == 0.0;
    }
    CHECK(in_range && whole_flat);
    CHECK(single_cover < 1.15 * expected && single_cover > 0.75 * expected);
    // Along lines through cloudy skies: the bases differ from one cloud to
    // the next, hundreds of km apart, but hardly within a cloud, 10 km apart.
    const double step = 10.0 / 6371.0;
    double far_change = 0.0, near_change = 0.0;
    int far_count = 0, near_count = 0;
    for (std::size_t d = 0; d < dirs.size(); d += 10) {
        const Vec3 up = dirs[d];
        const Vec3 east = cross(std::abs(up.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, up).normalized();
        double first = 0.0, last = 0.0;
        bool cloudy = true;
        for (int i = 0; i <= 40 && cloudy; ++i) {
            const CloudField::Sample s = clouds.sample(clouds.probe((up + east * (i * step)).normalized()), at40);
            cloudy = s.cover > 0.0;
            if (i == 0) first = s.base_shift;
            else near_change += std::abs(s.base_shift - last), ++near_count;
            last = s.base_shift;
        }
        if (!cloudy) continue;
        far_change += std::abs(last - first);
        ++far_count;
    }
    CHECK(far_count > 10 && near_count > 200);
    CHECK(near_change / near_count < 0.25 * far_change / far_count);
    // A higher base shift is a higher base.
    CloudField::Sample up_base = clouds.sample(clouds.probe(dirs[0]), at40);
    CloudField::Sample down_base = up_base;
    up_base.base_shift = 1.0;
    down_base.base_shift = -1.0;
    CHECK(clouds.genera().local_base_km(up_base) > clouds.genera().local_base_km(down_base) || clouds.genera().local_base_km(up_base) == 0.0);
    // The heaps and ripples leave gaps even where they fill the sky; the sheets need not.
    for (const CloudGenus g : {CloudGenus::Cumulus, CloudGenus::Stratocumulus, CloudGenus::Altocumulus,
                               CloudGenus::Cirrus, CloudGenus::Cirrocumulus, CloudGenus::Cumulonimbus}) {
        CHECK(CloudGenera::small_share(g) > 0.0 && CloudGenera::small_share(g) < 1.0);
    }
    for (const CloudGenus g : {CloudGenus::Stratus, CloudGenus::Nimbostratus, CloudGenus::Altostratus,
                               CloudGenus::Cirrostratus}) {
        CHECK(CloudGenera::small_share(g) == 1.0);
    }
    CloudParams negative = clouds.params();
    negative.cloud_km = -1.0;
    CHECK_THROWS(CloudField(test_world().climate, negative, 1));
}

TEST_CASE(clouds_genera_shade_and_warm_the_climate) {
    const CloudField& clouds = *test_clouds();
    // Low layers shade more and warm less than the mean deck, high ice the
    // other way round; towers do both.
    const CloudRadiation stratus = radiation(CloudGenus::Stratus), cirrus = radiation(CloudGenus::Cirrus);
    const CloudRadiation tower = radiation(CloudGenus::Cumulonimbus);
    CHECK(stratus.shade > 1.0 && stratus.greenhouse < 0.5 && cirrus.shade < 0.5 && cirrus.greenhouse > 1.0);
    CHECK(tower.shade > 1.0 && tower.greenhouse > 1.0);
    CHECK(radiation(CloudGenus::None).shade == 0.0 && radiation(CloudGenus::None).greenhouse == 0.0);
    for (int g = 1; g < kCloudGenusCount; ++g) {
        const CloudRadiation r = radiation(static_cast<CloudGenus>(g));
        CHECK(r.shade > 0.0 && r.greenhouse > 0.0);
    }
    // The climate's cells: one value per snapshot and cell, as many mean
    // decks as their cover on average, but not everywhere.
    const CloudGenera::RadiativeCover kinds = clouds.genera().radiative_cover(test_world().climate);
    const std::span<const double> cover = clouds.precipitation().cloud_cover().samples();
    const std::span<const double> shade = kinds.shade.samples(), warm = kinds.greenhouse.samples();
    CHECK(shade.size() == cover.size() && warm.size() == cover.size());
    CHECK(kinds.shade.kind() == SampleKind::Mean && kinds.shade.samples_per_year() == clouds.precipitation().samples_per_year());
    double sum_cover = 0.0, sum_shade = 0.0, sum_warm = 0.0, differs = 0.0;
    for (std::size_t j = 0; j < cover.size(); ++j) {
        sum_cover += cover[j];
        sum_shade += shade[j];
        sum_warm += warm[j];
        if (std::abs(shade[j] - cover[j]) > 0.05 || std::abs(warm[j] - cover[j]) > 0.05) ++differs;
    }
    CHECK(std::abs(sum_shade / sum_cover - 1.0) < 0.15 && std::abs(sum_warm / sum_cover - 1.0) < 0.2);
    CHECK(differs > 0.2 * static_cast<double>(cover.size()));
    // The mean air of a cell is that of the model.
    const CloudSample mean = clouds.genera().mean_sample(test_world().climate, 3, MeshCellIndex{7});
    CHECK(mean.cell_cover == clouds.precipitation().cloud_cover().sample(3, 7) && mean.cover == 1.0);
    // Without the feedback of the genera the climate sees the cover alone.
    CloudParams plain = clouds.params();
    plain.genus_feedback = 0.0;
    const CloudGenera::RadiativeCover as_cover =
        CloudGenera(plain, test_world().climate).radiative_cover(test_world().climate);
    CHECK(std::ranges::equal(as_cover.shade.samples(), cover) && std::ranges::equal(as_cover.greenhouse.samples(), cover));
    plain.genus_feedback = 1.5;
    CHECK_THROWS(CloudField(test_world().climate, plain, 42));
    CHECK_THROWS(CloudGenera(plain, test_world().climate));
}

TEST_CASE(clouds_read_the_fields_of_the_model) {
    const CloudField& clouds = *test_clouds();
    const CloudField::Frame at40 = clouds.frame(40.0);
    CHECK(at40.cloud_water.size() == at40.cover.size() && at40.humidity.size() == at40.cover.size());
    double humid = 0.0;
    for (const double rh : at40.humidity) humid = std::max(humid, rh);
    CHECK(humid > 0.5 && humid < 1.5);
}

TEST_CASE(clouds_gather_the_rain_in_their_cores) {
    const CloudField& clouds = *test_clouds();
    // Rain: from the cores of the clouds, none out of them, about the model's
    // on average.
    CloudField::Sample pouring = cloud_sample(1.0, 0.5, 0.4, 0.0);
    pouring.rain_mm_day = 4.0;
    pouring.thickness = 2.0;
    CHECK_NEAR(clouds.genera().local_rain_mm_day(pouring), 4.0 * 0.75 * 4.0 / 0.5, 1e-12);
    pouring.thickness = 0.0;
    CHECK(clouds.genera().local_rain_mm_day(pouring) == 0.0 && clouds.genera().local_rain_mm_day(cloud_sample(0.0, 0.5, 0.4, 0.5)) == 0.0);
    const CloudField::Frame at40 = clouds.frame(40.0);
    double model_rain = 0.0, shown_rain = 0.0;
    for (const Column& column : test_world().planet->columns()) {
        const CloudField::Sample s = clouds.sample(clouds.probe(column.surface.tri.centroid()), at40);
        model_rain += s.rain_mm_day;
        shown_rain += clouds.genera().local_rain_mm_day(s);
    }
    CHECK_NEAR(shown_rain / model_rain, 1.0, 0.25);
}

TEST_CASE(clouds_reject_invalid_parameters) {
    CloudParams bad;
    bad.octaves = 0;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    bad = CloudParams{};
    bad.rain_from_mm_day = -1.0;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    bad = CloudParams{};
    bad.lifetime_hours = 0.0;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    bad = CloudParams{};
    bad.water_content_g_m3 = 0.0;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    bad = CloudParams{};
    bad.lowest_base_km = -1.0;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    bad = CloudParams{};
    bad.storms = -1;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    bad = CloudParams{};
    bad.storm_days = 0.0;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    bad = CloudParams{};
    bad.storm_air_hours = -1.0;
    CHECK_THROWS(CloudField(test_world().climate, bad, 1));
    CHECK_THROWS(CloudField({}, CloudParams{}, 1));
}
