// The clouds of a deep planet as blocks: see deep_clouds.hpp.
#include "deep_clouds.hpp"

#include "latest_only.hpp"

#include <sphorex/math_geo.hpp>
#include <sphorex/view.hpp>

#include <algorithm>
#include <array>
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

/// Octaves of the far clouds' pattern: they are seen from far.
constexpr int kFarOctaves = 2;
/// The map's clouds in a far cell are sampled this far apart (m), at most
/// this many a side.
constexpr double kFarMapSampleM = 2000.0;
constexpr int kFarMapSamplesMost = 8;
/// The far clouds behind the ball this far under the sea level are hidden
/// (m): under the deepest sea.
constexpr double kHidingDepthM = 12'000.0;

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

/// The chunks of a selection, to say which next to one of them lie at
/// another level (OtherLevel).
class Levels {
public:
    Levels(const DeepBall& ball, const std::vector<ChunkKey>& keys)
        : ball_(ball), picked_(keys.begin(), keys.end()) {
        // Those with finer ones picked under them.
        for (const ChunkKey& key : keys) {
            for (ChunkKey k = key; k.level < kMaxChunkLevel;) {
                k = ball_.parent_chunk(k);
                if (!split_.insert(k).second) break;
            }
        }
    }
    [[nodiscard]] bool other(const ChunkKey& key) const {
        if (picked_.contains(key)) return false;
        if (split_.contains(key)) return true;
        for (ChunkKey k = key; k.level < kMaxChunkLevel;) {
            k = ball_.parent_chunk(k);
            if (picked_.contains(k)) return true;
        }
        return false;
    }

private:
    const DeepBall& ball_;
    std::unordered_set<ChunkKey> picked_;
    std::unordered_set<ChunkKey> split_;
};

/// What a far cloud's column holds (see deep_clouds.hpp), its cells
/// `cell_m` across.
std::uint8_t far_block(const CloudShape& shape, const clouds::CloudField::Frame& frame, const Vec3& dir,
                       double sea_radius_m, double weather_days, double cell_m) {
    const clouds::CloudField& field = shape.clouds();
    const clouds::CloudField::Sample s = field.sample(field.probe(dir), frame);
    // Of the single clouds' pattern, at least a few cells across.
    const double scale = std::max(CloudShape::kWidestCloudM, DeepClouds::kFarCellsPerCloud * cell_m);
    // The genera of the air there, as the map has them.
    clouds::CloudSample air = s;
    air.cover = 1.0;
    air.puff = 1.0;
    air.base_shift = 0.0;
    air.high_cover = s.high_cell_cover > 0.0 ? 1.0 : 0.0;
    air.high_puff = 1.0;
    if (s.cell_cover > 0.0 && s.cover >= CloudShape::kMinCover &&
        shape.pattern(dir, sea_radius_m, weather_days, s.wind, 0, kFarOctaves, scale) > shape.threshold(s.cover)) {
        const clouds::CloudGenus genus = field.genera().genus(air);
        if (genus != clouds::CloudGenus::None) return cloud_contents(genus);
    }
    if (s.high_cell_cover > 0.0 && s.high_cover >= CloudShape::kMinCover &&
        shape.pattern(dir, sea_radius_m, weather_days, s.wind, 1, kFarOctaves, scale) > shape.threshold(s.high_cover)) {
        const clouds::CloudGenus genus = field.genera().high_genus(air);
        if (genus != clouds::CloudGenus::None) return cloud_contents(genus);
    }
    return 0;
}

/// The map's clouds in a far cell over a direction, `cell_m` across: those
/// most of its samples, a few kilometres apart, find, if they are cloud in
/// half of them at least. A single sample at its middle would take a heap
/// far smaller than the cell, or miss it, as it falls: a speckle of blocks.
std::uint8_t flat_map_block(const CloudShape& shape, const WeatherMap& map, const Vec3& dir, double sea_radius_m,
                            double weather_days, int detail, const Heaps* heaps, double cell_m) {
    const int side = std::clamp(static_cast<int>(std::ceil(cell_m / kFarMapSampleM)), 1, kFarMapSamplesMost);
    const Vec3 up = dir.normalized();
    const Vec3 any = std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 east = cross(any, up).normalized();
    const Vec3 north = cross(up, east);
    const double step = cell_m / (side * sea_radius_m);  // radians between samples
    std::array<int, 256> count{};
    int cloudy = 0;
    for (int i = 0; i < side; ++i) {
        for (int j = 0; j < side; ++j) {
            const double a = (i + 0.5 - 0.5 * side) * step, b = (j + 0.5 - 0.5 * side) * step;
            const Vec3 at = (up + east * a + north * b).normalized();
            const SkyColumn column = shape.column(map, at, sea_radius_m, weather_days, detail, heaps);
            for (std::size_t r = 0; r < column.count; ++r) {
                if (!is_cloud(column.runs[r].contents)) continue;
                ++count[column.runs[r].contents];
                ++cloudy;
                break;
            }
        }
    }
    if (2 * cloudy < side * side) return 0;
    return static_cast<std::uint8_t>(std::max_element(count.begin(), count.end()) - count.begin());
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

ChunkMesh far_chunk_mesh(const DeepBall& ball, const ChunkKey& key, const CloudShape& shape,
                         const clouds::CloudField::Frame& frame, double sea_radius_m, double weather_days,
                         const FarMap& on_map, const OtherLevel& other_level) {
    ChunkGeometry g = ball.geometry(key);
    const double cell_m = g.radii[1] - g.radii[0];
    // On the map, while its cells are not drawn, its own clouds: the heaps
    // around, seen in these cells, as sky_chunk_mesh() has them.
    const WeatherMap* map = on_map.map;
    const Cone cone = cone_of(g.tri);
    const double flat_reach = map != nullptr ? on_map.share * map->reach() : 0.0;
    const bool flat_map = map != nullptr && !on_map.drawn &&
                          std::acos(std::clamp(dot(cone.axis, map->centre()), -1.0, 1.0)) - cone.angle <= flat_reach;
    const int detail = detail_of(key);
    const Heaps heaps = flat_map ? shape.heaps_near(*map, cone.axis, cone.angle * sea_radius_m + 4.0 * cell_m,
                                                    sea_radius_m, weather_days, cell_m)
                                 : Heaps{};
    // One layer, of the far clouds' heights.
    g.radii = {sea_radius_m + DeepClouds::kFarBaseM, sea_radius_m + DeepClouds::kFarTopM};
    g.end_shell = g.first_shell + g.cell_shells;
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const auto block_at = [&](const Vec3& dir) -> std::uint8_t {
        if (map != nullptr && map->covers(dir)) {
            if (on_map.drawn) return 0;
            const double off = std::acos(std::clamp(dot(dir.normalized(), map->centre()), -1.0, 1.0));
            if (off < flat_reach)
                return flat_map_block(shape, *map, dir, sea_radius_m, weather_days, detail, flat_map ? &heaps : nullptr,
                                  cell_m);
        }
        return far_block(shape, frame, dir, sea_radius_m, weather_days, cell_m);
    };

    ChunkCells cells;
    cells.key = key;
    cells.cells.resize(columns);
    bool any = false;
    for (std::uint32_t j = 0; j < columns; ++j) {
        cells.cells[j] = block_at(g.columns[j].vertex_centroid());
        any = any || cells.cells[j] != 0;
    }
    if (!any) {
        ChunkMesh empty;
        empty.key = key;
        empty.origin = g.origin;
        return empty;
    }
    ChunkHalo halo;
    halo.above.assign(columns, 0);
    halo.below.assign(columns, 0);
    const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.triangle_depth());
    halo.sides.resize(topology.borders.size());
    halo.across.reserve(topology.borders.size());
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        const auto [j, e] = topology.borders[i];
        const ChunkCell across = cell_across(ball, g, j, e);
        halo.across.push_back(across);
        // As its own next to another level: no face.
        halo.sides[i] = other_level && other_level(across.key) ? cells.cells[j]
                                                               : block_at(cell_direction(ball, across));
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
        if (far_only_ || b.r_outer <= sea_radius_m_ || b.r_inner >= sea_radius_m_ + ceiling) return ChunkFill::Uniform;
        if (building_map_) {
            const Cone cone = cone_of(b.tri);
            const double off = std::acos(std::clamp(dot(cone.axis, building_map_->centre()), -1.0, 1.0));
            if (off - cone.angle > building_map_->reach()) return ChunkFill::Uniform;
        }
        return ChunkFill::Mixed;
    });
    // The far clouds: the chunks around their middle, but those wholly on
    // the map while its cells are drawn.
    const double far_middle = sea_radius_m_ + 0.5 * (kFarBaseM + kFarTopM);
    far_selection_ = std::make_unique<ChunkSelection>(ball_, [this, far_middle](const ChunkBounds& b) {
        if (b.r_inner > far_middle || b.r_outer <= far_middle) return ChunkFill::Uniform;
        if (!far_only_ && building_map_) {
            const Cone cone = cone_of(b.tri);
            const double off = std::acos(std::clamp(dot(cone.axis, building_map_->centre()), -1.0, 1.0));
            if (off + cone.angle < building_map_->reach()) return ChunkFill::Uniform;
        }
        return ChunkFill::Mixed;
    });
    if (options_.in_background) {
        builder_ = std::make_unique<LatestOnly<Ask, Sky>>([this](const Ask& ask) { return make(ask); });
    }
}

DeepClouds::~DeepClouds() = default;

double DeepClouds::flat_map_share(double height_m) {
    const double t = std::clamp(std::log(std::max(height_m, kFarOnlyM) / kFarOnlyM) /
                                    std::log(kFarMapGoneM / kFarOnlyM),
                                0.0, 1.0);
    return std::round((1.0 - t) * kFarMapShareSteps) / kFarMapShareSteps;
}

double DeepClouds::map_pixels_share(double height_m) {
    const double t = std::clamp(std::log(std::max(height_m, kNearPixelsM) / kNearPixelsM) /
                                    std::log(kFarOnlyM / kNearPixelsM),
                                0.0, 1.0);
    return 1.0 + t * (kFarPixelsShare - 1.0);
}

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
        far_frame_ = std::make_shared<const clouds::CloudField::Frame>(clouds_->frame(ask.t_days, ask.weather_days));
    }
    // Which chunks lie next to others of another level changes with them;
    // and all change as the map's cells come and go.
    const bool far_only = ask.eye.length() - sea_radius_m_ > kFarOnlyM;
    if (far_only != far_only_) {
        far_only_ = far_only;
        made_.clear();
        far_made_.clear();
    }
    // And the far ones as the share of the map they leave to its clouds does.
    const double flat_share = flat_map_share(ask.eye.length() - sea_radius_m_);
    if (flat_share != flat_share_) {
        flat_share_ = flat_share;
        far_made_.clear();
    }
    const ChunkChanges changes =
        selection_->update(ask.eye, LodSettings{.pixels_per_radian = ask.pixels_per_radian,
                                                .pixels = ask.pixels * map_pixels_share(ask.eye.length() - sea_radius_m_)});
    const std::vector<ChunkKey>& keys = selection_->chunks();
    if (!changes.added.empty() || !changes.removed.empty()) made_.clear();
    const Levels levels(ball_, keys);
    const OtherLevel other_level = [&](const ChunkKey& key) { return levels.other(key); };
    // The far ones all around, the horizon hiding what is behind it.
    const std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    View around(ask.eye, identity, sea_radius_m_ - kHidingDepthM);
    around.sides = {};  // every point inside each
    const ChunkChanges far_changes = far_selection_->update(
        ask.eye,
        LodSettings{.pixels_per_radian = ask.pixels_per_radian, .pixels = ask.pixels * kFarPixelsShare},
        &around);
    const std::vector<ChunkKey>& far_keys = far_selection_->chunks();
    if (!far_changes.added.empty() || !far_changes.removed.empty()) far_made_.clear();
    const Levels far_levels(ball_, far_keys);
    const OtherLevel far_other_level = [&](const ChunkKey& key) { return far_levels.other(key); };
    const WeatherMap& map = *building_map_;
    const FarMap on_map{.map = &map, .drawn = !far_only_, .share = flat_share_};

    Sky sky;
    sky.map = building_map_;
    sky.weather_days = ask.weather_days;
    sky.eye = ask.eye;
    sky.chunks = keys.size() + far_keys.size();
    sky.heaps = std::make_shared<const Heaps>(
        shape_->heaps_near(*building_map_, dir, kSunReachM, sea_radius_m_, weather_time(ask.weather_days, 0)));
    // Those whose cells would not change are kept: the far ones until the
    // map, and the field's time with it, changes.
    struct Job {
        const ChunkKey* key;
        bool far;
    };
    std::vector<Job> to_make;
    const auto keep_or_make = [&](const std::vector<ChunkKey>& picked, bool far,
                                  const std::unordered_map<ChunkKey, Made>& before,
                                  std::unordered_map<ChunkKey, Made>& now) {
        now.reserve(picked.size());
        for (const ChunkKey& key : picked) {
            const double time = far ? map.weather_days() : weather_time(ask.weather_days, key.level);
            const auto found = before.find(key);
            if (found != before.end() && found->second.map == &map && found->second.weather_days == time) {
                now.emplace(key, found->second);
            } else {
                now.emplace(key, Made{time, &map, nullptr});
                to_make.push_back({&key, far});
            }
        }
    };
    std::unordered_map<ChunkKey, Made> made;
    std::unordered_map<ChunkKey, Made> far_made;
    keep_or_make(keys, false, made_, made);
    keep_or_make(far_keys, true, far_made_, far_made);
    std::vector<ChunkMesh> meshes(to_make.size());
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i = next++; i < to_make.size(); i = next++) {
            const ChunkKey& key = *to_make[i].key;
            meshes[i] = to_make[i].far ? far_chunk_mesh(ball_, key, *shape_, *far_frame_, sea_radius_m_,
                                                        map.weather_days(), on_map, far_other_level)
                                       : sky_chunk_mesh(ball_, key, *shape_, map, sea_radius_m_,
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
        if (meshes[i].empty()) continue;
        (to_make[i].far ? far_made : made)[*to_make[i].key].mesh =
            std::make_shared<const ChunkMesh>(std::move(meshes[i]));
    }
    sky.made = to_make.size();
    for (const ChunkKey& key : keys) {
        if (const auto& mesh = made[key].mesh) sky.meshes.push_back(mesh);
    }
    for (const ChunkKey& key : far_keys) {
        if (const auto& mesh = far_made[key].mesh) sky.meshes.push_back(mesh);
    }
    far_made_ = std::move(far_made);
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
        const bool resized = std::abs(pixels_per_radian / last_->pixels_per_radian - 1.0) > 0.1 ||
                             options_.pixels != last_->pixels;
        if (!moved && !later && !resized) return;
    }
    const Ask ask{eye, pixels_per_radian, t_days, weather_days, options_.pixels};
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
