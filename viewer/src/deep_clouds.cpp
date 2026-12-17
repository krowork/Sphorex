// The clouds of a deep planet as cells: see deep_clouds.hpp.
#include "deep_clouds.hpp"

#include "latest_only.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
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
    kinds[static_cast<std::uint8_t>(SkyContents::Rain)] = ContentKind::Translucent;
    kinds[static_cast<std::uint8_t>(SkyContents::Snow)] = ContentKind::Translucent;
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

/// The middles of the cells over and under a chunk, in its band, as thick
/// as its own (as the terrain's halo has them); NaN for none.
std::pair<double, double> over_and_under(const DeepBall& ball, const ChunkGeometry& g) {
    const std::uint64_t thick = std::uint64_t{1} << g.key.level;
    double over = std::nan("");
    if (g.end_shell < ball.num_shells()) {
        const std::uint32_t band_end = ball.band(g.key.depth).second;
        const auto over_end = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            g.end_shell + thick, g.end_shell < band_end ? std::uint64_t{band_end} : std::uint64_t{ball.num_shells()}));
        over = 0.5 * (ball.boundary(g.end_shell) + ball.boundary(over_end));
    }
    double under = std::nan("");
    if (g.first_shell > 0) {
        const std::uint32_t under_first = g.first_shell > thick ? g.first_shell - static_cast<std::uint32_t>(thick) : 0;
        under = 0.5 * (ball.boundary(under_first) + ball.boundary(g.first_shell));
    }
    return {over, under};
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
    const double bottom_m = g.r_inner() - sea_radius_m;
    const double top_m = g.r_outer() - sea_radius_m;
    const auto fill = [&](const SkyColumn& column, std::uint8_t* out, std::size_t stride) {
        for (std::uint32_t l = 0; l < layers; ++l) {
            out[l * stride] = column.at(0.5 * (g.radii[l] + g.radii[l + 1]) - sea_radius_m);
        }
    };

    ChunkCells cells;
    cells.key = key;
    cells.cells.assign(static_cast<std::size_t>(layers) * columns, 0);
    std::vector<SkyColumn> sky(columns);
    bool any = false;
    for (std::uint32_t j = 0; j < columns; ++j) {
        sky[j] = shape.column(map, g.columns[j].vertex_centroid(), sea_radius_m, weather_days, detail);
        if (sky[j].count == 0 || sky[j].highest_m() <= bottom_m || sky[j].lowest_m() >= top_m) continue;
        any = true;
        fill(sky[j], &cells.cells[j], columns);
    }
    if (!any) {
        ChunkMesh empty;
        empty.key = key;
        empty.origin = g.origin;
        return empty;
    }

    ChunkHalo halo;
    const auto [over, under] = over_and_under(ball, g);
    if (!std::isnan(over)) {
        halo.above.resize(columns);
        for (std::uint32_t j = 0; j < columns; ++j) halo.above[j] = sky[j].at(over - sea_radius_m);
    }
    if (!std::isnan(under)) {
        halo.below.resize(columns);
        for (std::uint32_t j = 0; j < columns; ++j) halo.below[j] = sky[j].at(under - sea_radius_m);
    }
    const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.triangle_depth());
    halo.sides.resize(topology.borders.size() * layers);
    halo.across.reserve(topology.borders.size());
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        const auto [j, e] = topology.borders[i];
        const ChunkCell across = cell_across(ball, g, j, e);
        halo.across.push_back(across);
        if (other_level && other_level(across.key)) {
            fill(sky[j], &halo.sides[i * layers], 1);  // as its own: no face
            continue;
        }
        const SkyColumn column =
            shape.column(map, cell_direction(ball, across), sea_radius_m, weather_days, detail_of(across.key));
        fill(column, &halo.sides[i * layers], 1);
    }
    return build_chunk_mesh(g, cells, halo, sky_kinds(), ChunkMeshOptions{.skirt_cells = 0});
}

// ---------------------------------------------------------------- DeepClouds

DeepClouds::DeepClouds(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed,
                       const DeepBall& world_ball, double sea_radius_m, const DeepCloudsOptions& options)
    : clouds_(std::move(clouds)),
      shape_(std::make_shared<const CloudShape>(clouds_, seed, options.falling)),
      ball_(DeepBallConfig{.radius = world_ball.radius(),
                           .depth = std::max(0, world_ball.depth() - 2 * kCloudLevel)}),
      sea_radius_m_(sea_radius_m),
      options_(options) {
    // Chunks that hold no weather: under the sea level, over the highest
    // clouds, or off the map being made.
    selection_ = std::make_unique<ChunkSelection>(ball_, [this](const ChunkBounds& b) {
        if (b.r_outer <= sea_radius_m_ || b.r_inner >= sea_radius_m_ + shape_->ceiling_m()) return ChunkFill::Uniform;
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
        building_map_ = std::make_shared<const WeatherMap>(*clouds_, dir, sea_radius_m_, ask.t_days, ask.weather_days);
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
    weather_days_ = out->weather_days;
    return out;
}

WeatherPoint DeepClouds::weather_at(const Vec3& point) const { return map_ ? map_->at(point) : WeatherPoint{}; }

SkyColumn DeepClouds::column_at(const Vec3& point) const {
    if (!map_) return {};
    return shape_->column(*map_, point.normalized(), sea_radius_m_, weather_time(weather_days_, 0));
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
        const std::uint8_t contents = shape_->column(*map_, at / r, sea_radius_m_, time).at(r - sea_radius_m_);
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
