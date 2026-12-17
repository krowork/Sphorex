// The clouds of a deep planet as cells of a volume: see deep_clouds.hpp.
#include "deep_clouds.hpp"

#include "latest_only.hpp"

#include <sphorex/math_geo.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <thread>
#include <utility>

namespace sphorex::viewer {

std::optional<std::array<int, 3>> CloudGrid::cell_at(const Vec3& point) const noexcept {
    const Vec3 d = point - corner;
    const std::array<double, 3> at{dot(d, east) / cell_m, dot(d, north) / cell_m, dot(d, up) / cell_m};
    std::array<int, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!(at[i] >= 0.0 && at[i] < kSide)) return std::nullopt;
        out[i] = static_cast<int>(at[i]);
    }
    return out;
}

CloudGrid make_cloud_grid(const CloudShape& shape, const WeatherMap& map, double sea_radius_m, const Vec3& eye,
                          int level, double weather_days, const Vec3& sun, std::size_t threads) {
    constexpr int side = CloudGrid::kSide;
    CloudGrid g;
    g.level = level;
    g.cell_m = std::ldexp(DeepClouds::kFinestCellM, level);
    g.weather_days = weather_days;
    g.map = &map;
    const TangentFrame frame = tangent_frame(map.centre());
    g.east = frame.east;
    g.north = frame.north;
    g.up = map.centre();
    // Whole cells of its size, from the map's centre on its sea level, the
    // eye in the middle.
    const Vec3 anchor = map.centre() * sea_radius_m;
    const Vec3 from = eye - anchor;
    const auto snap = [&](const Vec3& axis) { return (std::floor(dot(from, axis) / g.cell_m) - side / 2) * g.cell_m; };
    g.corner = anchor + g.east * snap(g.east) + g.north * snap(g.north) + g.up * snap(g.up);
    g.sun = sun;
    g.cells.assign(static_cast<std::size_t>(side) * side * side, CloudGrid::Cell{});
    g.columns.assign(static_cast<std::size_t>(side) * side, {0, 0});

    // The heaps over it, seen in its cells.
    const double radius = std::sqrt(2.0) * 0.5 * side * g.cell_m;
    const Heaps heaps = shape.heaps_near(map, eye.normalized(), radius, sea_radius_m, weather_days, g.cell_m);
    const int detail = std::max(1, CloudShape::kOctaves - level);
    const double ceiling = shape.ceiling_m() + CloudShape::kCondensingM;
    std::atomic<int> next{0};
    std::atomic<std::size_t> held{0};
    const auto work = [&] {
        std::vector<Vec3> points;
        std::vector<SkyCell> column;
        std::size_t mine = 0;
        for (int y = next++; y < side; y = next++) {
            for (int x = 0; x < side; ++x) {
                // Its cells from the sea level to the highest clouds: where
                // |q + up·t| is the sea's radius and the ceiling's.
                const Vec3 q = g.corner + g.east * ((x + 0.5) * g.cell_m) + g.north * ((y + 0.5) * g.cell_m);
                const double b = dot(q, g.up);
                const double rest = b * b - q.length_squared();
                const double low2 = rest + sea_radius_m * sea_radius_m;
                if (low2 < 0.0) continue;
                const double high2 = rest + (sea_radius_m + ceiling) * (sea_radius_m + ceiling);
                const double t_low = -b + std::sqrt(low2);
                const double t_high = -b + std::sqrt(high2);
                const int first = std::max(0, static_cast<int>(std::floor(t_low / g.cell_m)));
                const int last = std::min(side - 1, static_cast<int>(std::floor(t_high / g.cell_m)));
                if (last < first) continue;
                points.clear();
                for (int z = first; z <= last; ++z) points.push_back(q + g.up * ((z + 0.5) * g.cell_m));
                column.resize(points.size());
                const Vec3 dir = (q + g.up * (0.5 * (t_low + t_high))).normalized();
                shape.cells(map, dir, sea_radius_m, weather_days, detail, heaps, g.cell_m, points, column);
                int lowest = side, highest = -1;
                for (int z = first; z <= last; ++z) {
                    const SkyCell& cell = column[static_cast<std::size_t>(z - first)];
                    if (cell.density == 0) continue;
                    g.cells[CloudGrid::index(x, y, z)] = {cell.density, cell.kind, 0, 0};
                    lowest = std::min(lowest, z);
                    highest = z;
                    ++mine;
                }
                if (highest >= 0) {
                    g.columns[static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x)] = {
                        static_cast<std::uint8_t>(lowest), static_cast<std::uint8_t>(highest + 1)};
                }
            }
        }
        held += mine;
    };
    // Then the light that reaches each: what the cells towards the sun and
    // the sky let through, in its cells.
    const auto in_cells = [&](const Vec3& v) { return Vec3{dot(v, g.east), dot(v, g.north), dot(v, g.up)}; };
    const bool sunny = sun.length_squared() > 0.0;
    const Vec3 to_sun = in_cells(sun);
    const auto sigma_at = [&](const Vec3& p) {
        if (!(p.x >= 0.0 && p.y >= 0.0 && p.z >= 0.0 && p.x < side && p.y < side && p.z < side)) return 0.0;
        const CloudGrid::Cell& c = g.cells[CloudGrid::index(static_cast<int>(p.x), static_cast<int>(p.y),
                                                            static_cast<int>(p.z))];
        return static_cast<double>(kSkySigma[c.kind]) * (c.density / 255.0);
    };
    // Light through a cloud of optical depth τ: what goes on scattered
    // forwards, as the clouds' droplets scatter it, gets through too, so
    // that a cloud lets through 1 / (1 + ¾(1 − g)τ) of it (as two streams,
    // g the mean cosine of the scattering), not exp(−τ).
    const auto share = [](double tau) {
        return static_cast<std::uint8_t>(std::lround(255.0 / (1.0 + CloudGrid::kDiffusing * tau)));
    };
    const auto through = [&](const Vec3& start, const Vec3& towards, int steps) {
        double tau = 0.0, way = 0.0, stride = 1.0;
        for (int i = 0; i < steps; ++i) {
            way += stride;
            tau += sigma_at(start + towards * (way - 0.5 * stride)) * stride * g.cell_m;
            stride *= 2.0;
        }
        return share(tau);
    };
    std::atomic<int> next_lit{0};
    const auto light = [&] {
        for (int y = next_lit++; y < side; y = next_lit++) {
            for (int x = 0; x < side; ++x) {
                const auto& [lowest, highest] = g.columns[static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x)];
                // The sky's light comes down through the whole column over it.
                double over = 0.0;
                for (int z = highest - 1; z >= lowest; --z) {
                    CloudGrid::Cell& c = g.cells[CloudGrid::index(x, y, z)];
                    if (c.density == 0) continue;
                    const double tau = static_cast<double>(kSkySigma[c.kind]) * (c.density / 255.0) * g.cell_m;
                    c.sky = share(over + 0.5 * tau);
                    over += tau;
                    const Vec3 middle{x + 0.5, y + 0.5, z + 0.5};
                    c.sun = sunny ? through(middle, to_sun, CloudGrid::kSunSteps) : 255;
                }
            }
        }
    };
    for (const auto& job : {std::function<void()>(work), std::function<void()>(light)}) {
        std::vector<std::jthread> pool;
        for (std::size_t t = 1; t < std::max<std::size_t>(1, threads); ++t) pool.emplace_back(job);
        job();
    }
    g.held = held;
    return g;
}

// ---------------------------------------------------------------- DeepClouds

DeepClouds::DeepClouds(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed, double sea_radius_m,
                       const DeepCloudsOptions& options)
    : clouds_(std::move(clouds)),
      shape_(std::make_shared<const CloudShape>(clouds_, seed, options.falling)),
      sea_radius_m_(sea_radius_m),
      options_(options) {
    if (options_.in_background) {
        builder_ = std::make_unique<LatestOnly<Ask, Sky>>([this](const Ask& ask) { return make(ask); });
    }
}

DeepClouds::~DeepClouds() = default;

double DeepClouds::weather_time(double weather_days, int level) {
    const double step = std::ldexp(kStepDays, std::max(0, level));
    return std::floor(weather_days / step) * step;
}

DeepClouds::Sky DeepClouds::make(const Ask& ask) {
    const auto started = std::chrono::steady_clock::now();
    const Vec3 dir = ask.eye.normalized();
    if (!building_map_ ||
        std::acos(std::clamp(dot(dir, building_map_->centre()), -1.0, 1.0)) * sea_radius_m_ > kMapMoveM ||
        std::abs(ask.t_days - building_map_->t_days()) > kMapAgeDays ||
        std::abs(ask.weather_days - building_map_->weather_days()) > kMapAgeDays) {
        building_map_ = std::make_shared<const WeatherMap>(*clouds_, dir, sea_radius_m_, ask.t_days, ask.weather_days,
                                                           options_.daylight ? &*options_.daylight : nullptr);
    }
    const std::size_t threads =
        options_.threads > 0 ? options_.threads : std::max<std::size_t>(1, std::thread::hardware_concurrency() - 1);
    Sky sky;
    sky.map = building_map_;
    sky.weather_days = ask.weather_days;
    sky.eye = ask.eye;
    const Vec3 sun = options_.daylight ? options_.daylight->star(ask.t_days) : Vec3{};
    sky.heaps = std::make_shared<const Heaps>(
        shape_->heaps_near(*building_map_, dir, kSunReachM, sea_radius_m_, weather_time(ask.weather_days, 0)));
    for (int level = 0; level < kLevels; ++level) {
        const double time = weather_time(ask.weather_days, level);
        const auto& last = built_[static_cast<std::size_t>(level)];
        bool keep = last && last->map == building_map_.get() && last->weather_days == time;
        if (keep) {
            // Is the eye still about its middle?
            const double half = 0.5 * CloudGrid::kSide * last->cell_m;
            const Vec3 off = ask.eye - (last->corner + (last->east + last->north + last->up) * half);
            for (const Vec3& axis : {last->east, last->north, last->up}) {
                if (std::abs(dot(off, axis)) > kRecentreCells * last->cell_m) keep = false;
            }
        }
        if (!keep) {
            built_[static_cast<std::size_t>(level)] = std::make_shared<const CloudGrid>(
                make_cloud_grid(*shape_, *building_map_, sea_radius_m_, ask.eye, level, time, sun, threads));
            ++sky.made;
        }
        sky.grids[static_cast<std::size_t>(level)] = built_[static_cast<std::size_t>(level)];
    }
    sky.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return sky;
}

void DeepClouds::update(const Vec3& eye, double t_days, double weather_days, bool force) {
    if (making() && !force) return;
    if (!force && last_) {
        const bool moved = (eye - last_->eye).length() > kMoveM;
        const bool later = std::abs(weather_days - last_->weather_days) >= kStepDays ||
                           std::abs(t_days - last_->t_days) >= kMapAgeDays;
        if (!moved && !later) return;
    }
    const Ask ask{eye, t_days, weather_days};
    last_ = ask;
    ++asked_;
    if (builder_) {
        builder_->ask(asked_, ask);
    } else {
        ready_ = make(ask);
        ready_->number = asked_;
    }
}

std::optional<DeepClouds::Sky> DeepClouds::take() {
    std::optional<Sky> out;
    if (builder_) {
        if (auto done = builder_->take(taken_)) {
            out = std::move(done->result);
            out->number = done->number;
        }
    } else if (ready_) {
        out = std::move(ready_);
        ready_.reset();
    }
    if (!out) return out;
    taken_ = out->number;
    map_ = out->map;
    heaps_ = out->heaps;
    weather_days_ = out->weather_days;
    return out;
}

WeatherPoint DeepClouds::weather_at(const Vec3& point) const { return map_ ? map_->at(point) : WeatherPoint{}; }

SkyColumn DeepClouds::column_at(const Vec3& point) const {
    if (!map_) return {};
    return shape_->column(*map_, point.normalized(), sea_radius_m_, weather_time(weather_days_, 0), CloudShape::kOctaves,
                          heaps_.get());
}

std::uint8_t DeepClouds::contents_at(const Vec3& point) const {
    return column_at(point).at(point.length() - sea_radius_m_);
}

double DeepClouds::sunlight(const Vec3& point, const Vec3& sun) const {
    if (!map_) return 1.0;
    const double ceiling = sea_radius_m_ + shape_->ceiling_m();
    const double time = weather_time(weather_days_, 0);
    double through = 1.0;
    for (double way = 0.5 * kSunStepM; way < kSunReachM; way += kSunStepM) {
        const Vec3 at = point + sun * way;
        const double r = at.length();
        if (r > ceiling) break;
        const Vec3 dir = at / r;
        if (heaps_ && !heaps_->holds(dir)) break;  // as far as the heaps around are known
        const std::uint8_t contents =
            shape_->column(*map_, dir, sea_radius_m_, time, CloudShape::kOctaves, heaps_.get()).at(r - sea_radius_m_);
        if (!is_cloud(contents)) continue;
        // Thin ice lets most of the light through; the others little.
        const auto genus = static_cast<clouds::CloudGenus>(contents - static_cast<std::uint8_t>(SkyContents::Cloud));
        const bool ice = genus == clouds::CloudGenus::Cirrus || genus == clouds::CloudGenus::Cirrocumulus ||
                         genus == clouds::CloudGenus::Cirrostratus;
        through *= std::exp(-kSunStepM / (ice ? 3000.0 : 150.0));
        if (through < 1e-3) break;
    }
    return kLeastSunlight + (1.0 - kLeastSunlight) * through;
}

}  // namespace sphorex::viewer
