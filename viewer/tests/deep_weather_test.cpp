// Tests of the weather of a deep planet as cells: its map, its single
// clouds and the cells of its chunks.
#include "deep_clouds.hpp"
#include "planet_scene_fixtures.hpp"
#include "test_framework.hpp"

#include <sphorex/math_geo.hpp>

#include <algorithm>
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

/// The direction, among some spread over the planet, where the clouds' share
/// of the sky scores best, of those of genera that `wanted` takes.
template <class Score, class Wanted>
Vec3 best_place(Score score, Wanted wanted) {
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
        const double value = score(cover_of(s));
        if (value > best) {
            best = value;
            out = dir;
        }
    }
    return out;
}

/// The cloudiest place, one whose layers or ripples cover half of its sky
/// and one whose heaps cover a third of it.
Vec3 cloudy_place() {
    static const Vec3 place = best_place([](double cover) { return cover; }, [](clouds::CloudGenus) { return true; });
    return place;
}
Vec3 half_cloudy_place() {
    static const Vec3 place = best_place([](double cover) { return -std::abs(cover - 0.5); },
                                         [](clouds::CloudGenus g) { return !is_convective(g); });
    return place;
}
Vec3 heaps_place() {
    static const Vec3 place = best_place([](double cover) { return -std::abs(cover - 0.35); },
                                         [](clouds::CloudGenus g) { return is_convective(g); });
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
    CHECK(p.genus == genus_of(s));
    CHECK(std::abs(p.cover - cover_of(s)) < 1e-9);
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
    for (const Heap& h : heaps.list()) {
        CHECK(std::abs(h.base_m - map.at(h.dir).base_m) < HeapField::kBaseSpreadM + 200.0);
        CHECK(h.top_m > h.base_m && h.top_m <= shape().ceiling_m());
        const Heaps::Column c = heaps.column(h.dir);
        CHECK(c.to_m > c.from_m && c.from_m >= h.base_m - 1e-9 - HeapField::kBaseSpreadM * 2.0);
        if (std::abs(c.from_m - h.base_m) < 1e-6) ++flat;
    }
    CHECK(flat > static_cast<int>(heaps.list().size()) / 2);
    // Over 30 km, many heaps across, they cover the map's share of the sky.
    int cloudy = 0, count = 0;
    double cover = 0.0;
    for (int i = 0; i < 60; ++i) {
        for (int j = 0; j < 60; ++j) {
            const Vec3 dir = beside(centre, (i - 30) * 250.0, (j - 30) * 250.0);
            const SkyColumn column = shape().column(map, dir, sea_radius(), kT, CloudShape::kOctaves, &heaps);
            for (std::size_t r = 0; r < column.count; ++r) {
                if (is_cloud(column.runs[r].contents) && column.runs[r].to_m < map.at(dir).high_base_m) {
                    ++cloudy;
                    break;
                }
            }
            cover += map.at(dir).cover;
            ++count;
        }
    }
    const double share = static_cast<double>(cloudy) / count;
    std::printf("    %s over %.2f of the sky, %.0f to %.0f m, in %.2f of the columns; %zu heaps\n",
                clouds::to_string(here.genus), cover / count, here.base_m, here.top_m, share, heaps.list().size());
    CHECK(std::abs(share - cover / count) < 0.12);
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
        const double t = std::floor(kT) + noon + hours / 24.0;
        return WeatherMap(cloud_field(), centre, sea_radius(), t, t, &sun).at(centre);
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

TEST_CASE(cloud_grids_hold_the_sky_of_the_columns_and_are_made_again_the_same) {
    const Vec3 dir = cloudy_place();
    const Vec3 eye = dir * (sea_radius() + 300.0);
    constexpr int kLevel = 2;  // cells of 240 m, 31 km across
    const CloudGrid a = make_cloud_grid(shape(), cloudy_map(), sea_radius(), eye, kLevel, kT, dir, 4);
    const CloudGrid b = make_cloud_grid(shape(), cloudy_map(), sea_radius(), eye, kLevel, kT, dir, 1);
    std::printf("    %zu cells of %d³ hold weather\n", a.held, CloudGrid::kSide);
    CHECK(a.held > 0 && a.held == b.held);
    bool same = true;
    for (std::size_t i = 0; i < a.cells.size(); ++i) {
        same = same && a.cells[i].density == b.cells[i].density && a.cells[i].kind == b.cells[i].kind &&
               a.cells[i].sun == b.cells[i].sun && a.cells[i].sky == b.cells[i].sky;
    }
    CHECK(same);
    // The eye in its middle.
    const auto at = a.cell_at(eye);
    CHECK(at.has_value());
    if (at) CHECK(std::abs((*at)[0] - CloudGrid::kSide / 2) <= 1 && std::abs((*at)[1] - CloudGrid::kSide / 2) <= 1);
    // Each held cell is of a kind, within its column's bounds, over the sea
    // and where the column has that weather (or a cell from it); the sky's
    // light less the lower in a column.
    std::size_t held = 0, kinds = 0, bounded = 0, over_sea = 0, in_runs = 0, darker = 0, pairs = 0;
    for (int y = 0; y < CloudGrid::kSide; ++y) {
        for (int x = 0; x < CloudGrid::kSide; ++x) {
            const auto [lowest, highest] = a.columns[static_cast<std::size_t>(y) * CloudGrid::kSide + static_cast<std::size_t>(x)];
            int last_sky = 256;
            for (int z = CloudGrid::kSide - 1; z >= 0; --z) {
                const CloudGrid::Cell& c = a.cells[CloudGrid::index(x, y, z)];
                if (c.density == 0) continue;
                ++held;
                kinds += (c.kind >= 1 && c.kind <= 10) || c.kind == kRainKind || c.kind == kSnowKind ? 1u : 0u;
                bounded += z >= lowest && z < highest ? 1u : 0u;
                const Vec3 middle = a.middle(x, y, z);
                const double h = middle.length() - sea_radius();
                over_sea += h > -a.cell_m ? 1u : 0u;
                if ((x + 3 * y) % 7 == 0) {
                    const SkyColumn column = shape().column(cloudy_map(), middle.normalized(), sea_radius(), kT);
                    bool in = false;
                    for (std::size_t r = 0; r < column.count; ++r) {
                        in = in || (h > column.runs[r].from_m - 2.0 * a.cell_m && h < column.runs[r].to_m + 2.0 * a.cell_m);
                    }
                    in_runs += in ? 1u : 0u;
                }
                if (last_sky < 256) {
                    ++pairs;
                    darker += c.sky <= last_sky ? 1u : 0u;
                }
                last_sky = c.sky;
            }
        }
    }
    std::size_t sampled = 0;
    for (int y = 0; y < CloudGrid::kSide; ++y) {
        for (int x = 0; x < CloudGrid::kSide; ++x) {
            if ((x + 3 * y) % 7 != 0) continue;
            for (int z = 0; z < CloudGrid::kSide; ++z) sampled += a.cells[CloudGrid::index(x, y, z)].density > 0 ? 1u : 0u;
        }
    }
    std::printf("    of the cells sampled, %.3f in their columns' runs\n", static_cast<double>(in_runs) / static_cast<double>(std::max<std::size_t>(1, sampled)));
    CHECK(held == a.held && kinds == held && bounded == held && over_sea == held);
    CHECK(in_runs > sampled * 9 / 10);
    CHECK(pairs > 0 && darker == pairs);
}

TEST_CASE(deep_clouds_make_the_sky_around_the_eye_when_it_moves_or_time_goes_on) {
    DeepClouds sky(test::base_scene().models.clouds, seed(), sea_radius(), {.in_background = false});
    const Vec3 eye = cloudy_place() * (sea_radius() + 300.0);
    CHECK(!sky.take());
    sky.update(eye, kT, kT);
    const auto first = sky.take();
    CHECK(first.has_value());
    std::size_t held = 0;
    for (const auto& grid : first->grids) held += grid ? grid->held : 0u;
    std::printf("    %zu grids made, %.2f M cells of weather, in %.2f s\n", first->made, static_cast<double>(held) / 1e6,
                first->seconds);
    CHECK(first->made == DeepClouds::kLevels && held > 0);
    for (int k = 0; k < DeepClouds::kLevels; ++k) {
        const auto& grid = first->grids[static_cast<std::size_t>(k)];
        CHECK(grid && grid->level == k && grid->cell_m == std::ldexp(DeepClouds::kFinestCellM, k));
    }
    CHECK(sky.map() != nullptr);
    CHECK(sky.weather_at(eye).cover > 0.0);
    // Not again for a small move or a moment.
    sky.update(eye + Vec3{1.0, 0.0, 0.0}, kT, kT + 1.0 / 86400.0);
    CHECK(!sky.take());
    sky.update(eye, kT, kT + 2.0 * DeepClouds::kStepDays);
    const auto second = sky.take();
    CHECK(second.has_value());
    // Only the finest grids are made again; the others are kept, as they were.
    std::printf("    a moment later, %zu grids of %d made again\n", second->made, DeepClouds::kLevels);
    CHECK(second->made >= 1 && second->made < static_cast<std::size_t>(DeepClouds::kLevels));
    CHECK(second->grids[0] != first->grids[0]);
    CHECK(second->grids.back() == first->grids.back());
    // A cell of cloud in the sky over the eye is cloud at its middle.
    const SkyColumn column = sky.column_at(eye);
    for (std::size_t r = 0; r < column.count; ++r) {
        const double middle = 0.5 * (column.runs[r].from_m + column.runs[r].to_m);
        CHECK(sky.contents_at(eye.normalized() * (sea_radius() + middle)) == column.runs[r].contents);
    }
}

TEST_CASE(deep_clouds_are_made_in_the_background) {
    DeepClouds sky(test::base_scene().models.clouds, seed(), sea_radius());
    const Vec3 eye = cloudy_place() * (sea_radius() + 300.0);
    sky.update(eye, kT, kT);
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
