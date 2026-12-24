// Tests of the weather of a deep planet as cells: its map, its single
// clouds and the blocks of its chunks.
#include "deep_clouds.hpp"
#include "test_framework.hpp"

#include <sphorex/math_geo.hpp>
#include <sphorex/procgen.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <thread>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kT = 30.25;  // days: some time of the year

/// A coarse planet with the default parameters, built by the first test that
/// asks for it and shared by the others.
const procgen::PlanetModels& planet() {
    static const procgen::PlanetModels models = [] {
        procgen::PlanetConfig config;
        config.voxels.grid = {.radius = 1.0, .r_min = 0.7, .num_shells = 24, .radial_mode = RadialMode::Linear,
                              .depth = 5};
        config.climate.grid_depth = 3;  // a coarse climate keeps it quick
        return procgen::build_planet_models(config);
    }();
    return models;
}

const clouds::CloudField& cloud_field() { return *planet().clouds; }
double sea_radius() { return 1000.0 * planet().config.tectonics.planet_radius_km; }
std::uint64_t seed() { return planet().config.tectonics.seed; }

/// The air of a sample in a single cloud of it, as WeatherMap takes it.
clouds::CloudSample air_of(const clouds::CloudField::Sample& s) {
    clouds::CloudSample air = s;
    air.cover = 1.0;
    air.puff = 1.0;
    air.base_shift = 0.0;
    air.high_cover = s.high_cell_cover > 0.0 ? 1.0 : 0.0;
    air.high_puff = 1.0;
    return air;
}
/// Its genus, and the share of the sky its single clouds cover.
clouds::CloudGenus genus_of(const clouds::CloudField::Sample& s) {
    return s.cell_cover > 0.0 ? cloud_field().genera().genus(air_of(s)) : clouds::CloudGenus::None;
}
double cover_of(const clouds::CloudField::Sample& s) {
    const clouds::CloudGenus genus = genus_of(s);
    if (genus == clouds::CloudGenus::None) return 0.0;
    const double c = std::clamp(s.cell_cover, 0.0, 1.0);
    return clouds::CloudGenera::is_sheet(genus) ? 1.0 - (1.0 - c) * (1.0 - c)
                                                : c * clouds::CloudGenera::small_share(genus);
}

const CloudShape& shape();

/// The direction, among some spread over the planet, where the clouds' share
/// of the sky scores best, of those of genera that `wanted` takes; `inside`:
/// well inside a system of them (CloudShape::system()).
template <class Score, class Wanted>
Vec3 best_place(Score score, Wanted wanted, bool inside = false) {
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
        const clouds::CloudGenus genus = genus_of(s);
        if (genus == clouds::CloudGenus::None || !wanted(genus)) continue;
        if (inside && shape().system(dir, sea_radius(), kT, s.wind, 0, CloudShape::kOctaves) <=
                          shape().threshold(0.5 * s.cover))
            continue;
        const double value = score(cover_of(s), s.wind.length());
        if (value > best) {
            best = value;
            out = dir;
        }
    }
    return out;
}

/// The cloudiest place, one whose layers or ripples cover half of its sky
/// and one whose heaps cover a third of it, under a gentle wind (heaps
/// drift straight on, which over hours in a strong wind strays from the
/// sphere by a few per cent); the last two well inside a system of them
/// (systems are many times wider than the tests look around).
Vec3 cloudy_place() {
    static const Vec3 place = best_place([](double cover, double) { return cover; }, [](clouds::CloudGenus) { return true; });
    return place;
}
Vec3 half_cloudy_place() {
    static const Vec3 place = best_place([](double cover, double) { return -std::abs(cover - 0.5); },
                                         [](clouds::CloudGenus g) { return !is_convective(g); }, true);
    return place;
}
Vec3 heaps_place() {
    static const Vec3 place = best_place([](double cover, double wind_ms) { return -std::abs(cover - 0.35) - 0.02 * wind_ms; },
                                         [](clouds::CloudGenus g) { return g == clouds::CloudGenus::Cumulus; }, true);
    return place;
}
const WeatherMap& heaps_map() {
    static const WeatherMap map(cloud_field(), heaps_place(), sea_radius(), kT, kT);
    return map;
}

const WeatherMap& cloudy_map() {
    static const WeatherMap map(cloud_field(), cloudy_place(), sea_radius(), kT, kT);
    return map;
}

const CloudShape& shape() {
    static const CloudShape s(planet().clouds, seed());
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
    // Read a little away, where the lines between the genera are frayed.
    const Vec3 there = field_place(centre, sea_radius());
    const double away = std::acos(std::clamp(dot(there, centre), -1.0, 1.0)) * sea_radius();
    CHECK(away <= kFieldWarpM);
    const clouds::CloudField::Sample s = cloud_field().sample(cloud_field().probe(there), cloud_field().frame(kT, kT));
    const WeatherPoint p = map.at(centre);
    CHECK(p.genus != clouds::CloudGenus::None);
    CHECK(p.genus == genus_of(s));
    CHECK(std::abs(p.cover - cover_of(s)) < 1e-9);
    CHECK(p.cover > 0.3);
    std::printf("    %s: %.0f to %.0f m, ground %.0f m\n", clouds::to_string(p.genus), p.base_m, p.top_m, p.ground_m);
    CHECK(p.top_m > p.base_m && p.base_m >= p.ground_m);  // fog lies on the sea
    // Not far away for most places: the noise is rarely at its most.
    double sum = 0.0;
    for (int i = 0; i < 100; ++i) {
        const Vec3 dir = beside(centre, i * 37'000.0, i * 11'000.0);
        sum += std::acos(std::clamp(dot(field_place(dir, sea_radius()), dir), -1.0, 1.0)) * sea_radius();
    }
    std::printf("    the field read %.0f m away on average\n", sum / 100.0);
    CHECK(sum / 100.0 > 0.1 * kFieldWarpM && sum / 100.0 < 0.6 * kFieldWarpM);
    // Off the map, and on the far side of the planet, the sky is clear.
    CHECK(map.at(beside(centre, 1.2 * WeatherMap::kHalfWidthM, 0.0)).cover == 0.0);
    CHECK(map.at(-centre).cover == 0.0);
    const auto [low, high] = map.mean_cover(centre, 10'000.0);
    CHECK(low > 0.0 && low <= 1.0 && high >= 0.0 && high <= 1.0);
}

TEST_CASE(layers_cover_the_share_of_the_sky_their_systems_do) {
    const Vec3 centre = half_cloudy_place();
    const WeatherMap map(cloud_field(), centre, sea_radius(), kT, kT);
    int cloudy = 0, count = 0;
    double cover = 0.0;
    // Over some 300 km, a dozen systems across.
    for (int i = 0; i < 80; ++i) {
        for (int j = 0; j < 80; ++j) {
            const Vec3 dir = beside(centre, (i - 40) * 3750.0, (j - 40) * 3750.0);
            const WeatherPoint p = map.at(dir);
            const SkyColumn column = shape().column(map, dir, sea_radius(), kT);
            if (is_convective(p.genus)) continue;
            for (std::size_t r = 0; r < column.count; ++r) {
                if (column.runs[r].contents == cloud_contents(p.genus)) {
                    ++cloudy;
                    break;
                }
            }
            cover += p.system_cover;
            ++count;
        }
    }
    const double share = static_cast<double>(cloudy) / count;
    std::printf("    %s systems over %.2f of the sky, in %.2f of the columns\n",
                clouds::to_string(map.at(centre).genus), cover / count, share);
    CHECK(cover / count > 0.1 && cover / count < 0.9);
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

TEST_CASE(heaps_have_flat_bases_and_cover_the_share_of_the_sky_the_map_says) {
    const Vec3 centre = heaps_place();
    const WeatherMap& map = heaps_map();
    const WeatherPoint here = map.at(centre);
    CHECK(is_convective(here.genus));
    const Heaps heaps = shape().heaps_near(map, centre, 20'000.0, sea_radius(), kT);
    CHECK(heaps.list().size() > 20);
    // Each is cut flat at its base, a little higher or lower than its
    // neighbours', at the condensation level of the air around.
    int flat = 0;
    double lowest = std::numeric_limits<double>::infinity();
    for (const Heap& h : heaps.list()) lowest = std::min(lowest, h.base_m);
    for (const Heap& h : heaps.list()) {
        CHECK(std::abs(h.base_m - map.at(h.dir).base_m) < HeapParams{}.base_spread_m + 200.0);
        CHECK(h.top_m > h.base_m && h.top_m <= shape().ceiling_m());
        // (Under its lowest bubble: a leaning tower may stand off its foot.
        // The column is of all the heaps over it, and a neighbour's base may
        // be lower where the air's is: none is lower than the lowest base.)
        const Heaps::Column c = heaps.column(h.bubbles.front().dir);
        CHECK(c.to_m > c.from_m && c.from_m >= lowest - 1e-9);
        if (std::abs(c.from_m - h.base_m) < 1e-6) ++flat;
    }
    CHECK(flat > static_cast<int>(heaps.list().size()) / 2);
    // Over 28 km, many heaps across (and all of them within the 20 km the
    // heaps were found in), they cover the map's share of the sky, all of it
    // within their systems.
    int cloudy = 0, count = 0;
    double cover = 0.0, expected = 0.0;
    for (int i = 0; i < 60; ++i) {
        for (int j = 0; j < 60; ++j) {
            const Vec3 dir = beside(centre, (i - 30) * 470.0, (j - 30) * 470.0);
            const SkyColumn column = shape().column(map, dir, sea_radius(), kT, CloudShape::kOctaves, &heaps);
            for (std::size_t r = 0; r < column.count; ++r) {
                if (is_cloud(column.runs[r].contents) && column.runs[r].to_m < map.at(dir).high_base_m) {
                    ++cloudy;
                    break;
                }
            }
            const WeatherPoint p = map.at(dir);
            cover += p.cover;
            if (p.system_cover >= CloudShape::kMinCover &&
                shape().system(dir, sea_radius(), kT, p.wind, 0, CloudShape::kOctaves) > shape().threshold(p.system_cover))
                expected += std::min(p.cover / p.system_cover, HeapParams{}.most_cover);
            ++count;
        }
    }
    const double share = static_cast<double>(cloudy) / count;
    std::printf("    %s over %.2f of the sky, %.2f in its systems, %.0f to %.0f m, in %.2f of the columns; %zu heaps\n",
                clouds::to_string(here.genus), cover / count, expected / count, here.base_m, here.top_m, share,
                heaps.list().size());
    CHECK(std::abs(share - expected / count) < 0.12);
    // A column finds the same heaps by itself.
    for (int i = 0; i < 40; ++i) {
        const Vec3 dir = beside(centre, i * 311.0 - 6000.0, i * 97.0 - 2000.0);
        const SkyColumn a = shape().column(map, dir, sea_radius(), kT, CloudShape::kOctaves, &heaps);
        const SkyColumn b = shape().column(map, dir, sea_radius(), kT);
        CHECK(a.count == b.count);
        for (std::size_t r = 0; r < std::min(a.count, b.count); ++r) {
            CHECK(a.runs[r].from_m == b.runs[r].from_m && a.runs[r].to_m == b.runs[r].to_m);
        }
    }
}

TEST_CASE(heaps_drift_with_the_wind_and_live_less_than_an_hour) {
    const Vec3 centre = heaps_place();
    const WeatherMap& map = heaps_map();
    const Heaps now = shape().heaps_near(map, centre, 30'000.0, sea_radius(), kT);
    const double minute = 60.0 / 86400.0;
    const Heaps later = shape().heaps_near(map, centre, 30'000.0, sea_radius(), kT + minute);
    const Heaps hours = shape().heaps_near(map, centre, 30'000.0, sea_radius(), kT + 2.0 / 24.0);
    // A heap is known by its base, which it keeps all its life.
    const auto find = [](const Heaps& in, const Heap& h) -> const Heap* {
        for (const Heap& o : in.list()) {
            if (o.base_m == h.base_m) return &o;
        }
        return nullptr;
    };
    int kept = 0, gone = 0, inner = 0;
    for (const Heap& h : now.list()) {
        if ((h.dir - centre).length() * sea_radius() > 25'000.0) continue;  // they may drift out
        ++inner;
        if (const Heap* o = find(later, h)) {
            ++kept;
            const double moved = (o->dir - h.dir).length() * sea_radius();
            CHECK(std::abs(moved - map.at(h.dir).wind.length() * 60.0) < 5.0);
        }
        if (find(hours, h) == nullptr) ++gone;
    }
    std::printf("    of %d heaps, %d still there a minute later, %d gone two hours later\n", inner, kept, gone);
    CHECK(inner > 5);
    CHECK(kept > inner * 8 / 10);
    CHECK(gone == inner);
}

TEST_CASE(heaps_stay_within_their_reach_whatever_their_numbers) {
    // near() looks for the thermals of a grid only within
    // reach_per_spacing() of its spacing: no heap may reach further.
    WeatherPoint place;
    place.base_m = 1000.0;
    place.top_m = 9000.0;
    place.genus = clouds::CloudGenus::Cumulonimbus;
    place.cover = 0.5;
    const Vec3 up{0.0, 0.0, 1.0};
    const double inf = std::numeric_limits<double>::infinity();
    HeapParams wide;
    wide.radius_per_depth = 3.0;
    wide.lean_most = 2.0;
    wide.spacing_per_depth = 0.1;
    HeapParams tall;
    tall.most_stacked = 20;
    tall.children = 40;
    tall.grandchildren = 40;
    for (const HeapParams& p : {HeapParams{}, wide, tall}) {
        const HeapField field(seed(), p);
        double most = 0.0;
        for (int i = 0; i < 64; ++i) {
            const double wider = 1.0 + (i % 4);
            const Heap h = field.make(place, up, sea_radius(), (i % 16) / 16.0, 1000u + static_cast<unsigned>(i),
                                      wider, 0.0, inf, inf);
            const double spacing = p.spacing_per_depth * (place.top_m - place.base_m) * wider;
            most = std::max(most, h.reach_m / spacing);
        }
        std::printf("    heaps reach %.2f spacings, of %.2f\n", most, p.reach_per_spacing());
        CHECK(most > 0.0 && most <= p.reach_per_spacing());
    }
}

TEST_CASE(heaps_take_their_numbers) {
    const Vec3 centre = heaps_place();
    const WeatherMap& map = heaps_map();
    const auto bubbles = [&](const HeapParams& p) {
        const CloudShape s(planet().clouds, seed(), true, p);
        std::size_t n = 0, heaps = 0;
        const Heaps near = s.heaps_near(map, centre, 20'000.0, sea_radius(), kT);
        for (const Heap& h : near.list()) {
            n += h.bubbles.size();
            ++heaps;
        }
        return std::array<std::size_t, 2>{heaps, n};
    };
    HeapParams plain;
    plain.children = 0;
    plain.grandchildren = 0;
    const auto usual = bubbles({});
    const auto fewer = bubbles(plain);
    std::printf("    %zu heaps of %zu bubbles; without the bulges %zu of %zu\n", usual[0], usual[1], fewer[0],
                fewer[1]);
    CHECK(usual[0] > 0 && fewer[0] > 0);
    CHECK(fewer[1] / fewer[0] < usual[1] / usual[0]);
    // Numbers that make no heaps are refused.
    HeapParams backwards;
    backwards.growing = 0.8;
    backwards.dissolving = 0.5;
    bool refused = false;
    try {
        const HeapField field(seed(), backwards);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    CHECK(refused);
}

TEST_CASE(heaps_over_land_follow_the_day) {
    const Vec3 centre = heaps_place();
    // A star turning once a day around the planet's axis, over its equator.
    const auto star = [](double t) {
        const double a = 2.0 * std::numbers::pi * t;
        return Vec3{std::cos(a), std::sin(a), 0.0};
    };
    const double noon = std::atan2(centre.y, centre.x) / (2.0 * std::numbers::pi);  // of the day's first
    const auto at = [&](double hours, bool land) {
        const Daylight sun{.star = star, .day_days = 1.0, .land = [land](const Vec3&) { return land; }};
        // The same weather all day: only the star moves.
        const double t = std::floor(kT) + noon + hours / 24.0;
        return WeatherMap(cloud_field(), centre, sea_radius(), t, std::floor(kT) + noon, &sun).at(centre);
    };
    const WeatherPoint morning = at(-3.0, true), afternoon = at(3.0, true), night = at(12.0, true);
    const WeatherPoint sea_noon = at(0.0, false), sea_night = at(12.0, false);
    std::printf("    over land: %.2f of the sky to %.0f m at 9 h, %.2f to %.0f m at 15 h, %.2f at midnight; "
                "heated %.2f, %.2f, %.2f\n",
                morning.cover, morning.top_m, afternoon.cover, afternoon.top_m, night.cover, morning.heating,
                afternoon.heating, night.heating);
    CHECK(afternoon.heating > 1.5 && night.heating < 0.2 && morning.heating < afternoon.heating);
    CHECK(afternoon.cover > morning.cover && morning.cover > night.cover);
    CHECK(afternoon.top_m >= morning.top_m);
    CHECK(night.cover < 0.2 * afternoon.cover);
    // The sea warms no more by day than by night.
    CHECK(sea_noon.heating == 1.0 && sea_night.heating == 1.0);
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

/// The deep planet's ball, for the weather's to be coarser than.
const DeepBall& world_ball() {
    static const DeepBall ball({.radius = sea_radius() + 20'000.0, .depth = 45});
    return ball;
}

TEST_CASE(sky_chunks_next_to_another_level_close_the_steps_between_them) {
    const DeepBall ball({.radius = world_ball().radius(), .depth = world_ball().depth() - 2 * DeepClouds::kCloudLevel});
    const Vec3 dir = cloudy_place();
    const WeatherPoint p = cloudy_map().at(dir);
    const auto cell = ball.locate(dir * (sea_radius() + p.base_m + 100.0));
    CHECK(cell.has_value());
    // A chunk of level 1, the finer ones all around it.
    const ChunkKey key = ball.chunk_of(*cell, 1);
    const DrawnLevel finer = [&](const DeepCellId& id) {
        return std::optional<int>{ball.chunk_of(id, 1) == key ? 1 : 0};
    };
    int finest = -1;
    const ChunkMesh alone = sky_chunk_mesh(ball, key, shape(), cloudy_map(), sea_radius(), kT, {}, &finest);
    CHECK(finest == 1);
    const ChunkMesh among = sky_chunk_mesh(ball, key, shape(), cloudy_map(), sea_radius(), kT, finer, &finest);
    CHECK(finest == 0);
    CHECK(!alone.empty() && !among.empty());
    // The same faces within it; on its edge, those of the steps lit as tops.
    const auto upright = [&](const ChunkMesh& mesh) {
        std::size_t n = 0;
        for (const ChunkVertex& v : mesh.vertices) {
            const Vec3 at = mesh.origin + Vec3{v.position[0], v.position[1], v.position[2]};
            if (std::abs(dot(v.normal(), at.normalized())) > 0.99) ++n;
        }
        return n;
    };
    std::printf("    %zu triangles alone, %zu among finer ones; %zu and %zu corners lit as tops\n",
                alone.triangle_count(), among.triangle_count(), upright(alone), upright(among));
    CHECK(upright(among) > upright(alone));
    // Next to its own level, as alone.
    const DrawnLevel same = [](const DeepCellId&) { return std::optional<int>{1}; };
    const ChunkMesh beside = sky_chunk_mesh(ball, key, shape(), cloudy_map(), sea_radius(), kT, same, &finest);
    CHECK(finest == 1);
    CHECK(beside.translucent == alone.translucent);
}

TEST_CASE(sky_chunks_have_the_translucent_faces_of_the_dense_cells_made_again_the_same) {
    const DeepBall ball({.radius = world_ball().radius(), .depth = world_ball().depth() - 2 * DeepClouds::kCloudLevel});
    // The chunk of the cells a little over a cloud's base.
    const Vec3 dir = cloudy_place();
    const WeatherPoint p = cloudy_map().at(dir);
    const auto cell = ball.locate(dir * (sea_radius() + p.base_m + 100.0));
    CHECK(cell.has_value());
    const ChunkKey key = ball.chunk_of(*cell, 0);
    const ChunkMesh a = sky_chunk_mesh(ball, key, shape(), cloudy_map(), sea_radius(), kT);
    const ChunkMesh b = sky_chunk_mesh(ball, key, shape(), cloudy_map(), sea_radius(), kT);
    std::printf("    %zu triangles\n", a.triangle_count());
    CHECK(!a.empty());
    CHECK(a.opaque.empty());
    CHECK(a.vertices.size() == b.vertices.size() && a.translucent == b.translucent);
    // Only clouds: the rain is not made of cells.
    bool clouds = true;
    for (const ChunkVertex& v : a.vertices) clouds = clouds && is_cloud(v.contents());
    CHECK(clouds);
    // Each face stands between a dense cell of its genus and one that is
    // not as dense or of another: the weather at the middles of the cells
    // a short step into the cloud and out of it (short, as a triangle's
    // middle is near the corner of its columns, where a longer one would
    // reach the next). A face of a cell's shape may stand within it, or
    // within the one across, between its shape and its rest.
    const ChunkGeometry g = ball.geometry(key);
    const double cell_m = g.radii[1] - g.radii[0];
    const Cone cone = cone_of(g.tri);
    const Heaps heaps = shape().heaps_near(cloudy_map(), cone.axis, cone.angle * sea_radius() + 4.0 * cell_m,
                                           sea_radius(), kT, cell_m);
    const int detail = std::max(1, CloudShape::kOctaves - int{key.level});
    const auto weather_at = [&](const Vec3& point) {
        std::array<SkyCell, 1> out{};
        const auto id = ball.locate(point);
        if (!id) return out[0];
        const ChunkCell c = ball.cell_of(*id, key.level);
        const ChunkGeometry h = ball.geometry(c.key);
        const auto columns = static_cast<std::uint32_t>(h.columns.size());
        const std::uint32_t layer = c.local / columns;
        const Vec3 column = h.columns[c.local % columns].vertex_centroid();
        const std::array<Vec3, 1> middle{column * (0.5 * (h.radii[layer] + h.radii[layer + 1]))};
        shape().cells(cloudy_map(), column, sea_radius(), kT, detail, heaps, cell_m, middle, out);
        return out[0];
    };
    std::size_t faces = 0, edges = 0;
    for (std::size_t i = 0; i + 2 < a.translucent.size(); i += 3 * 37) {
        const ChunkVertex& v0 = a.vertices[a.translucent[i]];
        const ChunkVertex& v1 = a.vertices[a.translucent[i + 1]];
        const ChunkVertex& v2 = a.vertices[a.translucent[i + 2]];
        const auto at = [&](const ChunkVertex& v) { return g.origin + Vec3{v.position[0], v.position[1], v.position[2]}; };
        const Vec3 middle = (at(v0) + at(v1) + at(v2)) / 3.0;
        const Vec3 n = v0.normal().normalized();  // out of the cloud
        const SkyCell inside = weather_at(middle - n * (0.05 * cell_m));
        const SkyCell outside = weather_at(middle + n * (0.05 * cell_m));
        ++faces;
        const bool solid_in = inside.density >= DeepClouds::kSolid &&
                              cloud_contents(static_cast<clouds::CloudGenus>(inside.kind)) == v0.contents();
        const auto dense = [&](const SkyCell& c) { return c.density >= DeepClouds::kSolid; };
        // Or out of the shape of a dense cell under air or over it, into
        // its rest: air.
        const Vec3 out = middle + n * (0.05 * cell_m);
        const Vec3 up = out.normalized() * cell_m;
        const bool shaped_out = dense(outside) && (!dense(weather_at(out + up)) || !dense(weather_at(out - up)));
        const bool other_out = !dense(outside) || outside.kind != inside.kind || shaped_out;
        edges += solid_in && other_out ? 1u : 0u;
    }
    std::printf("    of %zu faces sampled, %zu between a dense cell and another\n", faces, edges);
    CHECK(faces > 0 && edges == faces);
    // Some slope, as the cells' shapes do: their faces lean, neither tops
    // nor walls.
    std::size_t slopes = 0;
    for (std::size_t i = 0; i < a.translucent.size(); i += 3) {
        const ChunkVertex& v = a.vertices[a.translucent[i]];
        const Vec3 at = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
        const double lean = std::abs(dot(v.normal().normalized(), at.normalized()));
        if (lean > 0.2 && lean < 0.95) ++slopes;
    }
    std::printf("    %zu faces of slopes\n", slopes);
    CHECK(slopes > 0);
    // Far under the sea level, nothing.
    const auto deep = ball.locate(dir * (sea_radius() - 3000.0));
    CHECK(deep.has_value());
    CHECK(sky_chunk_mesh(ball, ball.chunk_of(*deep, 0), shape(), cloudy_map(), sea_radius(), kT).empty());
}

TEST_CASE(deep_clouds_make_the_sky_around_the_eye_when_it_moves_or_time_goes_on) {
    DeepClouds sky(planet().clouds, seed(), world_ball(), sea_radius(), {.in_background = false});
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

TEST_CASE(far_clouds_are_one_layer_of_the_fields_clouds) {
    const DeepBall ball({.radius = world_ball().radius(), .depth = world_ball().depth() - 2 * DeepClouds::kCloudLevel});
    const double middle = sea_radius() + 0.5 * (DeepClouds::kFarBaseM + DeepClouds::kFarTopM);
    const ChunkKey key = ball.chunk_of(*ball.locate(cloudy_place() * middle), 8);
    const clouds::CloudField::Frame frame = cloud_field().frame(kT, kT);
    const ChunkMesh a = far_chunk_mesh(ball, key, shape(), frame, sea_radius(), kT);
    const ChunkMesh b = far_chunk_mesh(ball, key, shape(), frame, sea_radius(), kT);
    std::printf("    %zu triangles\n", a.triangle_count());
    CHECK(!a.empty() && a.opaque.empty());
    CHECK(a.vertices.size() == b.vertices.size() && a.translucent == b.translucent);
    // Clouds, between the layer's base and top.
    for (const ChunkVertex& v : a.vertices) {
        CHECK(is_cloud(v.contents()));
        const double r = (a.origin + Vec3{v.position[0], v.position[1], v.position[2]}).length() - sea_radius();
        CHECK(std::abs(r - DeepClouds::kFarBaseM) < 1.0 || std::abs(r - DeepClouds::kFarTopM) < 1.0);
    }
    // None where the map's are drawn (in a chunk well within it).
    const ChunkKey on_map = ball.chunk_of(*ball.locate(cloudy_place() * middle), 4);
    CHECK(far_chunk_mesh(ball, on_map, shape(), frame, sea_radius(), kT, &cloudy_map()).empty());
    CHECK(!far_chunk_mesh(ball, on_map, shape(), frame, sea_radius(), kT).empty());
}

TEST_CASE(the_maps_clouds_lie_in_the_far_clouds_systems) {
    // Where the map has clouds under the high ones, the far clouds, of the
    // same systems with fewer octaves, mostly have them too, and the
    // other way round: the same clouds, seen from near and from far.
    const Vec3 centre = half_cloudy_place();
    const WeatherMap map(cloud_field(), centre, sea_radius(), kT, kT);
    const clouds::CloudField::Frame frame = cloud_field().frame(kT, kT);
    int near = 0, far = 0, both = 0;
    for (int i = 0; i < 60; ++i) {
        for (int j = 0; j < 60; ++j) {
            const Vec3 dir = beside(centre, (i - 30) * 2000.0, (j - 30) * 2000.0);
            const WeatherPoint p = map.at(dir);
            const SkyColumn column = shape().column(map, dir, sea_radius(), kT);
            bool cloudy = false;
            for (std::size_t r = 0; r < column.count; ++r) {
                cloudy = cloudy || (is_cloud(column.runs[r].contents) && column.runs[r].to_m <= p.high_base_m);
            }
            const clouds::CloudField::Sample s = cloud_field().sample(cloud_field().probe(dir), frame);
            const bool seen = s.cell_cover > 0.0 && s.cover >= CloudShape::kMinCover &&
                              shape().system(dir, sea_radius(), kT, s.wind, 0, 2) > shape().threshold(s.cover);
            near += cloudy;
            far += seen;
            both += cloudy && seen;
        }
    }
    std::printf("    near %d, far %d, both %d of 3600\n", near, far, both);
    CHECK(near > 100 && far > 100);
    CHECK(both > 0.75 * near);
}

TEST_CASE(map_cells_shrink_to_the_far_ones_as_the_eye_rises) {
    CHECK(DeepClouds::map_pixels_share(0.0) == 1.0);
    CHECK(DeepClouds::map_pixels_share(DeepClouds::kNearPixelsM) == 1.0);
    CHECK(std::abs(DeepClouds::map_pixels_share(DeepClouds::kFarOnlyM) - DeepClouds::kFarPixelsShare) < 1e-12);
    CHECK(DeepClouds::map_pixels_share(1e7) == DeepClouds::kFarPixelsShare);
    double before = 1.0;
    for (double h = DeepClouds::kNearPixelsM; h <= DeepClouds::kFarOnlyM; h *= 1.1) {
        const double share = DeepClouds::map_pixels_share(h);
        CHECK(share <= before);
        before = share;
    }
}

TEST_CASE(deep_clouds_from_orbit_are_the_far_ones) {
    DeepClouds sky(planet().clouds, seed(), world_ball(), sea_radius(), {.in_background = false});
    const Vec3 eye = cloudy_place() * (3.0 * sea_radius());
    sky.update(eye, 700.0, kT, kT);
    const auto made = sky.take();
    CHECK(made.has_value());
    std::size_t triangles = 0;
    for (const auto& m : made->meshes) {
        triangles += m->triangle_count();
        for (const ChunkVertex& v : m->vertices) {
            const double r = (m->origin + Vec3{v.position[0], v.position[1], v.position[2]}).length() - sea_radius();
            CHECK(std::abs(r - DeepClouds::kFarBaseM) < 1.0 || std::abs(r - DeepClouds::kFarTopM) < 1.0);
        }
    }
    std::printf("    %zu chunks picked, %zu with faces, %.1f k triangles, made in %.2f s\n", made->chunks,
                made->meshes.size(), static_cast<double>(triangles) / 1000.0, made->seconds);
    CHECK(!made->meshes.empty());
}

TEST_CASE(deep_clouds_are_made_in_the_background) {
    DeepClouds sky(planet().clouds, seed(), world_ball(), sea_radius());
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
