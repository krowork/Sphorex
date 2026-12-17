// The clouds of a deep planet as blocks: see deep_clouds.hpp.
#include "deep_clouds.hpp"

#include "latest_only.hpp"

#include <sphorex/math_geo.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <span>
#include <thread>
#include <unordered_set>
#include <utility>

namespace sphorex::viewer {

namespace {

ContentKinds make_sky_kinds() {
    ContentKinds kinds{};
    kinds.fill(ContentKind::Empty);
    for (int g = 1; g < clouds::kCloudGenusCount; ++g) {
        kinds[cloud_contents(static_cast<clouds::CloudGenus>(g))] = ContentKind::Translucent;
    }
    return kinds;
}

/// The octaves of the clouds' noise for the cells of a level: the finest
/// ones are lost in cells as large as they are.
int detail_of(const ChunkKey& key) { return std::max(1, CloudShape::kOctaves - int{key.level}); }

/// The direction of the middle of a cell of a level, as its own chunk has
/// it (the centroid of its column's triangle).
Vec3 cell_direction(const DeepBall& ball, const ChunkCell& cell) {
    const DeepCellId first = ball.first_cell(cell);
    const int depth = cell.key.cell_depth();
    const std::uint64_t path = first.path >> (int{first.depth} - depth);
    return path_triangle(first.base, depth, path).vertex_centroid();
}

/// The radii of the middles of the cells over and under a chunk, in its
/// band, as thick as its own (as the terrain's halo has them); NaN for none.
std::pair<double, double> over_and_under(const DeepBall& ball, const ChunkGeometry& g) {
    const std::uint64_t thick = std::uint64_t{1} << g.key.level;
    double over = std::numeric_limits<double>::quiet_NaN();
    if (g.end_shell < ball.num_shells()) {
        const std::uint32_t band_end = ball.band(g.key.depth).second;
        const auto over_end = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            g.end_shell + thick, g.end_shell < band_end ? std::uint64_t{band_end} : std::uint64_t{ball.num_shells()}));
        over = 0.5 * (ball.boundary(g.end_shell) + ball.boundary(over_end));
    }
    double under = std::numeric_limits<double>::quiet_NaN();
    if (g.first_shell > 0) {
        const std::uint32_t under_first = g.first_shell > thick ? g.first_shell - static_cast<std::uint32_t>(thick) : 0;
        under = 0.5 * (ball.boundary(under_first) + ball.boundary(g.first_shell));
    }
    return {over, under};
}

/// What a cell of the weather is as a block: cloud of its genus if it is
/// dense enough, else air.
std::uint8_t block_of(const SkyCell& cell) {
    if (cell.density < DeepClouds::kSolid || cell.kind < 1 || cell.kind >= clouds::kCloudGenusCount) return 0;
    return cloud_contents(static_cast<clouds::CloudGenus>(cell.kind));
}

}  // namespace

const ContentKinds& sky_kinds() {
    static const ContentKinds kinds = make_sky_kinds();
    return kinds;
}

ChunkMesh sky_chunk_mesh(const DeepBall& ball, const ChunkKey& key, const CloudShape& shape, const WeatherMap& map,
                         double sea_radius_m, double weather_days, const OtherLevel& other_level) {
    const ChunkGeometry g = ball.geometry(key);
    const int detail = detail_of(key);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::uint32_t layers = g.layers();
    const double cell_m = g.radii[1] - g.radii[0];
    const auto [over, under] = over_and_under(ball, g);
    // The heaps around it, seen in its cells, as far as the columns across
    // its edges.
    const Cone cone = cone_of(g.tri);
    const Heaps heaps = shape.heaps_near(map, cone.axis, cone.angle * sea_radius_m + 4.0 * cell_m, sea_radius_m,
                                         weather_days, cell_m);

    // The blocks of a column at the middles of its layers, the one under
    // them and the one over them (none: under the sea, so air).
    std::vector<Vec3> points(layers + 2);
    std::vector<SkyCell> weather(layers + 2);
    std::vector<std::uint8_t> blocks(layers + 2);
    const auto column_of = [&](const Vec3& dir) {
        points[0] = std::isnan(under) ? Vec3{} : dir * under;
        for (std::uint32_t l = 0; l < layers; ++l) points[l + 1] = dir * (0.5 * (g.radii[l] + g.radii[l + 1]));
        points[layers + 1] = std::isnan(over) ? Vec3{} : dir * over;
        shape.cells(map, dir, sea_radius_m, weather_days, detail, heaps, cell_m, points, weather);
        bool any = false;
        for (std::size_t i = 0; i < blocks.size(); ++i) {
            blocks[i] = block_of(weather[i]);
            any = any || (blocks[i] != 0 && i >= 1 && i <= layers);
        }
        return any;
    };

    ChunkCells cells;
    cells.key = key;
    cells.cells.assign(static_cast<std::size_t>(layers) * columns, 0);
    ChunkHalo halo;
    if (!std::isnan(over)) halo.above.resize(columns);
    if (!std::isnan(under)) halo.below.resize(columns);
    // Each column's own blocks, kept for the sides of those of another level.
    std::vector<std::uint8_t> own(static_cast<std::size_t>(columns) * layers);
    bool any = false;
    for (std::uint32_t j = 0; j < columns; ++j) {
        any = column_of(g.columns[j].vertex_centroid()) || any;
        for (std::uint32_t l = 0; l < layers; ++l) {
            cells.cells[static_cast<std::size_t>(l) * columns + j] = blocks[l + 1];
            own[static_cast<std::size_t>(j) * layers + l] = blocks[l + 1];
        }
        if (!halo.below.empty()) halo.below[j] = blocks[0];
        if (!halo.above.empty()) halo.above[j] = blocks[layers + 1];
    }
    if (!any) {
        ChunkMesh empty;
        empty.key = key;
        empty.origin = g.origin;
        return empty;
    }

    const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.triangle_depth());
    halo.sides.resize(topology.borders.size() * layers);
    halo.across.reserve(topology.borders.size());
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        const auto [j, e] = topology.borders[i];
        const ChunkCell across = cell_across(ball, g, j, e);
        halo.across.push_back(across);
        std::uint8_t* side = &halo.sides[i * layers];
        if (other_level && other_level(across.key)) {
            // As its own: no face.
            std::copy_n(&own[static_cast<std::size_t>(j) * layers], layers, side);
            continue;
        }
        column_of(cell_direction(ball, across));
        std::copy_n(&blocks[1], layers, side);
    }
    return build_chunk_mesh(g, cells, halo, sky_kinds(), ChunkMeshOptions{.skirt_cells = 0});
}

// ---------------------------------------------------------------- DeepClouds

DeepClouds::DeepClouds(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed,
                       const DeepBall& world_ball, double sea_radius_m, const DeepCloudsOptions& options)
    : clouds_(std::move(clouds)),
      shape_(std::make_shared<const CloudShape>(clouds_, seed, options.falling, options.heaps)),
      ball_(DeepBallConfig{.radius = world_ball.radius(),
                           .depth = std::max(0, world_ball.depth() - 2 * kCloudLevel)}),
      sea_radius_m_(sea_radius_m),
      options_(options) {
    // Chunks that hold no weather: under the sea level, over the highest
    // clouds, or off the map being made.
    const double ceiling = shape_->ceiling_m() + CloudShape::kCondensingM;
    selection_ = std::make_unique<ChunkSelection>(ball_, [this, ceiling](const ChunkBounds& b) {
        if (b.r_outer <= sea_radius_m_ || b.r_inner >= sea_radius_m_ + ceiling) return ChunkFill::Uniform;
        if (building_map_) {
            const Cone cone = cone_of(b.tri);
            const double off = std::acos(std::clamp(dot(cone.axis, building_map_->centre()), -1.0, 1.0));
            if (off - cone.angle > building_map_->reach()) return ChunkFill::Uniform;
        }
        return ChunkFill::Mixed;
    });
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
    const ChunkChanges changes =
        selection_->update(ask.eye, LodSettings{.pixels_per_radian = ask.pixels_per_radian, .pixels = options_.pixels});
    const std::vector<ChunkKey>& keys = selection_->chunks();
    // Which chunks lie next to others of another level changes with them.
    if (!changes.added.empty() || !changes.removed.empty()) made_.clear();
    const std::unordered_set<ChunkKey> picked(keys.begin(), keys.end());
    std::unordered_set<ChunkKey> split;  // those with finer ones picked under them
    for (const ChunkKey& key : keys) {
        for (ChunkKey k = key; k.level < kMaxChunkLevel;) {
            k = ball_.parent_chunk(k);
            if (!split.insert(k).second) break;
        }
    }
    const OtherLevel other_level = [&](const ChunkKey& key) {
        if (picked.contains(key)) return false;
        if (split.contains(key)) return true;
        for (ChunkKey k = key; k.level < kMaxChunkLevel;) {
            k = ball_.parent_chunk(k);
            if (picked.contains(k)) return true;
        }
        return false;
    };

    Sky sky;
    sky.map = building_map_;
    sky.weather_days = ask.weather_days;
    sky.eye = ask.eye;
    sky.chunks = keys.size();
    sky.heaps = std::make_shared<const Heaps>(
        shape_->heaps_near(*building_map_, dir, kSunReachM, sea_radius_m_, weather_time(ask.weather_days, 0)));
    // Those whose cells would not change are kept.
    std::unordered_map<ChunkKey, Made> made;
    made.reserve(keys.size());
    std::vector<std::size_t> to_make;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const double time = weather_time(ask.weather_days, keys[i].level);
        const auto found = made_.find(keys[i]);
        if (found != made_.end() && found->second.map == building_map_.get() && found->second.weather_days == time) {
            made.emplace(keys[i], found->second);
        } else {
            made.emplace(keys[i], Made{time, building_map_.get(), nullptr});
            to_make.push_back(i);
        }
    }
    std::vector<ChunkMesh> meshes(to_make.size());
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i = next++; i < to_make.size(); i = next++) {
            const ChunkKey& key = keys[to_make[i]];
            meshes[i] = sky_chunk_mesh(ball_, key, *shape_, *building_map_, sea_radius_m_,
                                       weather_time(ask.weather_days, key.level), other_level);
        }
    };
    const std::size_t threads =
        options_.threads > 0 ? options_.threads : std::max<std::size_t>(1, std::thread::hardware_concurrency() - 1);
    {
        std::vector<std::jthread> pool;
        for (std::size_t t = 1; t < std::min(threads, to_make.size()); ++t) pool.emplace_back(work);
        work();
    }
    for (std::size_t i = 0; i < to_make.size(); ++i) {
        if (!meshes[i].empty()) made[keys[to_make[i]]].mesh = std::make_shared<const ChunkMesh>(std::move(meshes[i]));
    }
    sky.made = to_make.size();
    for (const ChunkKey& key : keys) {
        if (const auto& mesh = made[key].mesh) sky.meshes.push_back(mesh);
    }
    made_ = std::move(made);
    sky.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return sky;
}

void DeepClouds::update(const Vec3& eye, double pixels_per_radian, double t_days, double weather_days, bool force) {
    if (making() && !force) return;
    if (!force && last_) {
        const bool moved = (eye - last_->eye).length() > kMoveM;
        const bool later = std::abs(weather_days - last_->weather_days) >= kStepDays ||
                           std::abs(t_days - last_->t_days) >= kMapAgeDays;
        const bool resized = std::abs(pixels_per_radian / last_->pixels_per_radian - 1.0) > 0.1;
        if (!moved && !later && !resized) return;
    }
    const Ask ask{eye, pixels_per_radian, t_days, weather_days};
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
