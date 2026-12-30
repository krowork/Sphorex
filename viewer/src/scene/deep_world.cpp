#include "scene/deep_world.hpp"

#include "scene/deep_params.hpp"
#include "scene/flat_key_map.hpp"
#include "scene/latest_only.hpp"

#include <sphorex/procgen/deep_planet.hpp>
#include <sphorex/terrain/memory_limits.hpp>

#include <algorithm>
#include <chrono>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <set>
#include <utility>

namespace sphorex::viewer {

std::filesystem::path deep_cache_folder(const std::string& option) {
    if (option == "off") return {};
    if (!option.empty()) return option;
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg != nullptr && *xdg != '\0') {
        return std::filesystem::path(xdg) / "sphorex";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        return std::filesystem::path(home) / ".cache" / "sphorex";
    }
    return {};
}

namespace {

}  // namespace

CellShape slope_towards(const std::array<Vec3, 3>& corners, const Vec3& towards, bool top) {
    // Each corner's way from the middle, on the ground, against the
    // point's: those that face it collapse, or the one that faces it most.
    const Vec3 middle = (corners[0] + corners[1] + corners[2]).normalized();
    const Vec3 way = towards - middle * dot(towards, middle);
    unsigned facing = 0;
    std::size_t most = 0;
    std::array<double, 3> along{};
    for (std::size_t k = 0; k < 3; ++k) {
        along[k] = dot(corners[k] - middle, way);
        if (along[k] > 0.0) facing |= 1u << k;
        if (along[k] > along[most]) most = k;
    }
    if (facing == 0 || facing == 7) facing = 1u << most;
    return *shape_collapsing(facing, top);
}

CellShape turned_shape(const std::array<Vec3, 3>& corners, CellShape shape, const Vec3& ahead) {
    std::size_t nearest = 0;
    for (std::size_t k = 1; k < 3; ++k) {
        if (dot(corners[k] - corners[nearest], ahead) < 0.0) nearest = k;
    }
    // The corners of a cell go anticlockwise (SphericalTri::orientation()).
    const unsigned asked = collapsed_corners(shape);
    unsigned turned = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        if ((asked >> k & 1u) != 0) turned |= 1u << ((nearest + k) % 3);
    }
    return *shape_collapsing(turned, is_top_shape(shape));
}

namespace {

/// The view picked is this much wider than the window, so that turning a
/// little does not need picking again.
constexpr double kViewMargin = 1.35;
/// What hides what is behind it: under the deepest sea.
constexpr double kOpaqueDepth = 12'000.0;
/// Of the levels picked (LodSettings::hysteresis).
constexpr double kHysteresis = 0.25;
/// The eye picks again once it moves by this much of its height over the
/// ground, and at least by this much (m).
constexpr double kMoveOfHeight = 0.05;
constexpr double kLeastMoveM = 0.5;
/// The water let loose fills this many cells a second, and as many more for
/// each it is about to get to; at most this many at once, so that a frame
/// stays short.
constexpr double kFlowCells = 60.0;
constexpr double kFlowOfWaiting = 3.0;
constexpr double kMostFlowCells = 24.0;
/// What may have come loose is looked for this long a frame (s), so many
/// cells at a time.
constexpr double kSearchS = 0.004;
constexpr std::size_t kSearchCells = 8;
/// And the cells that fell are written this long a frame (s), so many at a time.
constexpr double kWriteS = 0.004;
constexpr std::size_t kWriteCells = 48;
/// And to look for water beside those left (s), so many cells at a time.
constexpr double kOpenS = 0.002;
constexpr std::size_t kOpenCells = 8;

constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(terrain::DeepMaterial::Water);

/// stand() looks for land along spirals of this many points, each this far
/// round from the one before (about the golden angle, so that they spread
/// evenly)...
constexpr int kSpiralPoints = 20'000;
constexpr double kSpiralTurn = 2.4;
/// ...out to this angle at the n-th, times the square root of n, from the
/// start (some 2.5 km apart, out to some 1300 km); then over the whole
/// planet (some 50 km apart).
constexpr double kNearSpiral = 1.4e-3;
/// Land: this high over the sea at least (m).
constexpr double kLandM = 5.0;
/// The eye starts clear of trees and stones: none this near (m) in so many
/// ways around it, at the first of so many points outwards.
constexpr double kClearM = 3.0;
constexpr int kClearWays = 6;
constexpr int kClearPoints = 200;
constexpr double kFullTurn = 2.0 * std::numbers::pi;
/// Of a camera stood on it (radians: a little down).
constexpr double kStandPitch = -0.1;
/// stand_anywhere() draws this many places at most; a place is dry if the
/// cells at these heights over its ground (m) hold no water: a river's bed
/// and a lake's are under their water.
constexpr int kAnywhereTries = 4096;
constexpr std::array<double, 4> kDryProbeM{-1.0, 0.5, 1.5, 3.0};

/// The chunks a selection selected, the nearest to its eye first (and
/// alike, by their keys), each with what it found of it: its bounds, cone
/// and distance are taken as they are, not worked out again, which was most
/// of a pick (at 150 m/s, 31 ms a pick before, 11 after).
std::vector<const SelectedChunk*> nearest_first(const ChunkSelection& selection) {
    std::vector<const SelectedChunk*> out;
    out.reserve(selection.selected().size());
    for (const SelectedChunk& chunk : selection.selected()) out.push_back(&chunk);
    std::sort(out.begin(), out.end(), [](const SelectedChunk* x, const SelectedChunk* y) {
        return x->distance != y->distance ? x->distance < y->distance : x->bounds.key < y->bounds.key;
    });
    return out;
}

/// A chunk's column: the first of its band over its triangle, which stands
/// for all those there of its level.
ChunkKey column_of(ChunkKey key) {
    key.group = 0;
    return key;
}

std::vector<ChunkKey> keys_of(const std::vector<const SelectedChunk*>& chunks) {
    std::vector<ChunkKey> out;
    out.reserve(chunks.size());
    for (const SelectedChunk* chunk : chunks) out.push_back(chunk->bounds.key);
    return out;
}

}  // namespace

View view_of(const DeepCamera& camera, double aspect, double margin, double opaque_radius) {
    const std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    View view(camera.eye, identity, opaque_radius);
    const DeepCamera::Frame f = camera.frame();
    const double tan_y = std::tan(0.5 * camera.fovy) * margin;
    const double tan_x = tan_y * aspect;
    // The planes through the eye and each edge of the window, facing in.
    const std::array<std::pair<Vec3, Vec3>, 4> edges{{{f.up, f.ahead - f.right * tan_x},
                                                      {f.up, f.ahead + f.right * tan_x},
                                                      {f.right, f.ahead - f.up * tan_y},
                                                      {f.right, f.ahead + f.up * tan_y}}};
    for (std::size_t i = 0; i < edges.size(); ++i) {
        Vec3 n = cross(edges[i].first, edges[i].second).normalized();
        if (dot(n, f.ahead) < 0.0) n = -n;
        view.sides[i] = {n.x, n.y, n.z, -dot(n, camera.eye)};
    }
    return view;
}

DeepWorld::DeepWorld(const terrain::DeepTerrainParams& params, const DeepWorldOptions& options,
                     std::shared_ptr<const terrain::DeepWaters> waters)
    : DeepWorld(std::make_shared<const terrain::DeepTerrain>(
                    DeepBall({.radius = params.tectonics.planet_radius_km * 1000.0 + procgen::DeepPlanetConfig{}.sky_m,
                              .depth = procgen::DeepPlanetConfig{}.depth}),
                    params, nullptr, std::move(waters)),
                options) {}

DeepWorld::DeepWorld(std::shared_ptr<const terrain::DeepTerrain> terrain, const DeepWorldOptions& options)
    : options_(options), terrain_(std::move(terrain)) {
    edits_ = std::make_unique<terrain::DeepEdits>(*terrain_, options.edits);
    // The sea's top where the finest cells keep it, in chunks of all levels,
    // so that those of different levels meet: the boundary of the shells
    // over the highest whose middle is under the sea's level.
    const DeepBall& ball = terrain_->ball();
    const double sea_radius = terrain_->sea_radius();
    const std::uint32_t shell = *ball.shell_of(sea_radius);
    const double sea_top =
        0.5 * (ball.boundary(shell) + ball.boundary(shell + 1)) < sea_radius ? ball.boundary(shell + 1) : ball.boundary(shell);
    store_ = std::make_unique<terrain::ChunkStore>(
        *terrain_, edits_.get(),
        terrain::ChunkStoreConfig{.priority = kChunksPriority,
                                  .threads = options.threads,
                                  .capacity_bytes = terrain::chunk_capacity_bytes(ball.shell_thickness()),
                                  .meshes = true,
                                  .kinds = terrain::deep_material_kinds(true),
                                  .mesh_options = {.sea_radius = sea_radius,
                                                   .sea_top = sea_top,
                                                   .sea_ice = static_cast<std::uint8_t>(terrain::DeepMaterial::SeaIce),
                                                   .cutout_cell_m = kLeafCellM},
                                  .background = true});
    flow_ = std::make_unique<terrain::WaterFlow>(
        ball,
        [this](const DeepCellId& id) {
            const ChunkCell cell = terrain_->ball().cell_of(id);
            const CellFill fill = fill_of(cell);
            return terrain::WaterFlow::Cell{fill.contents, fill.shape, !edits_->edit(id), fill.rest};
        },
        [this](const DeepCellId& id, std::uint8_t contents, CellShape shape) { store_->set(id, contents, shape); });
    fall_ = std::make_unique<terrain::CellFall>(
        ball,
        [this](const DeepCellId& id) { return fill_of(terrain_->ball().cell_of(id)); },
        [this](std::span<const terrain::CellEdit> edits) {
            writing_.insert(writing_.end(), edits.begin(), edits.end());
        });
    selection_ = std::make_unique<ChunkSelection>(terrain_->ball(), edits_->classifier());
    backdrop_selection_ = std::make_unique<ChunkSelection>(terrain_->ball(), edits_->classifier());
    casters_selection_ = std::make_unique<ChunkSelection>(terrain_->ball(), edits_->classifier());
    if (options.pick_in_background) {
        picker_ = std::make_unique<LatestOnly<Ask, Picks>>([this](const Ask& ask) { return pick_chunks(ask); });
    }
}

Vec3 DeepWorld::clear_near(const Vec3& start, double height_m) const {
    if (!terrain_->cover()) return start;
    const DeepCamera::Frame l = DeepCamera{start}.local();
    const double sea = terrain_->sea_radius();
    const auto beside = [&](const Vec3& dir, double angle, double m) {
        return (dir + (l.ahead * std::cos(angle) + l.right * std::sin(angle)) * (m / sea)).normalized();
    };
    const auto clear = [&](const Vec3& dir) {
        const double eye = sea + surface_elevation(dir) + height_m;
        if (solid(dir * eye) || solid(dir * (eye - 0.5 * std::min(height_m, kLandM)))) return false;
        for (int i = 0; i < kClearWays; ++i) {
            if (solid(beside(dir, kFullTurn * i / kClearWays, kClearM) * eye)) return false;
        }
        return true;
    };
    for (int i = 0; i < kClearPoints; ++i) {
        const Vec3 dir = beside(start, kSpiralTurn * i, kClearM * std::sqrt(static_cast<double>(i)));
        if (terrain_->elevation(dir, 0) > kLandM && clear(dir)) return dir;
    }
    return start;
}

DeepCamera DeepWorld::stand(double latitude_deg, double longitude_deg, double height_m) const {
    const double lat = latitude_deg * std::numbers::pi / 180.0;
    const double lon = longitude_deg * std::numbers::pi / 180.0;
    const Vec3 start{std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
    // Outwards in a spiral to the nearest land, near and then far.
    const DeepCamera::Frame l = DeepCamera{start}.local();
    const auto land_along = [&](const auto& distance_of) -> std::optional<Vec3> {
        for (int i = 0; i < kSpiralPoints; ++i) {
            const double angle = kSpiralTurn * i;
            const double distance = distance_of(i);
            const Vec3 tangent = l.ahead * std::cos(angle) + l.right * std::sin(angle);
            const Vec3 dir = start * std::cos(distance) + tangent * std::sin(distance);
            if (terrain_->elevation(dir, 0) > kLandM) return dir;
        }
        return std::nullopt;
    };
    std::optional<Vec3> land = land_along([](int i) { return kNearSpiral * std::sqrt(static_cast<double>(i)); });
    if (!land) land = land_along([](int i) { return std::acos(1.0 - 2.0 * i / static_cast<double>(kSpiralPoints)); });
    const Vec3 dir = clear_near(land.value_or(start), height_m);
    DeepCamera camera;
    camera.eye = dir * (terrain_->sea_radius() + surface_elevation(dir) + height_m);
    camera.pitch = kStandPitch;
    return camera;
}

DeepCamera DeepWorld::stand_anywhere(std::uint64_t seed, double height_m) const {
    Random random(seed);
    for (int i = 0; i < kAnywhereTries; ++i) {
        // Evenly over the sphere: z evenly in [-1, 1), the longitude round.
        const double z = random.uniform(-1.0, 1.0);
        const double lon = random.uniform(0.0, 2.0 * std::numbers::pi);
        const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
        const Vec3 dir{r * std::cos(lon), r * std::sin(lon), z};
        const double ground = terrain_->elevation(dir, 0);
        if (ground <= kLandM) continue;
        const double ground_radius = terrain_->sea_radius() + ground;
        const bool wet = std::any_of(kDryProbeM.begin(), kDryProbeM.end(),
                                     [&](double h) { return in_water(dir * (ground_radius + h)); });
        if (wet) continue;
        const Vec3 clear = clear_near(dir, height_m);
        DeepCamera camera;
        camera.eye = clear * (terrain_->sea_radius() + terrain_->elevation(clear, 0) + height_m);
        camera.heading = random.uniform(0.0, 2.0 * std::numbers::pi);
        camera.pitch = kStandPitch;
        return camera;
    }
    return stand(20.0, 10.0, height_m);
}

double DeepWorld::surface_elevation(const Vec3& dir) const {
    return std::max({0.0, terrain_->elevation(dir, 0), terrain_->water_level(dir, 0)});
}

bool DeepWorld::covered_by_water(const Vec3& dir) const {
    return terrain_->elevation(dir, 0) < std::max(0.0, terrain_->water_level(dir, 0));
}

bool DeepWorld::frozen_sea(const Vec3& dir) const {
    // The sea's topmost cell: the highest whose middle is under its level.
    const double middle = terrain_->sea_radius() - 0.5 * ball().shell_thickness();
    const std::uint8_t holds = contents(dir * middle);
    return holds == static_cast<std::uint8_t>(terrain::DeepMaterial::SeaIce);
}

double DeepWorld::height_over_ground(const Vec3& point) const {
    return point.length() - (terrain_->sea_radius() + terrain_->elevation(point.normalized(), 0));
}

CellFill DeepWorld::fill_of(const ChunkCell& cell) const {
    const std::optional<CellFill> held = store_->find_cell(cell);
    return held ? *held : edits_->fill(cell);
}

std::optional<DeepCellId> DeepWorld::beside_rest(const DeepCellId& id, CellShape shape) const {
    DeepCellId next = id;
    if (is_top_shape(shape)) {
        if (++next.shell >= ball().num_shells()) return std::nullopt;
    } else if (next.shell-- == 0) {
        return std::nullopt;
    }
    return ball().shell_depth(next.shell) == next.depth ? std::optional(next) : std::nullopt;
}

std::uint8_t DeepWorld::in_rest(const DeepCellId& id, const CellFill& fill) const {
    if (fill.own_rest()) return fill.rest;
    // What the cell over it holds, or under it.
    const std::optional<DeepCellId> next = beside_rest(id, fill.shape);
    if (!next) return is_top_shape(fill.shape) ? kAir : fill.contents;
    const CellFill other = fill_of(ball().cell_of(*next));
    const std::uint8_t filler = is_top_shape(fill.shape) ? other.at_bottom() : other.at_top();
    return filler == kAir && is_wet_shape(fill.shape) ? kWater : filler;
}

std::uint8_t DeepWorld::contents(const Vec3& point) const {
    const std::optional<DeepCellId> id = ball().locate(point);
    if (!id) return kAir;
    const CellFill fill = fill_of(ball().cell_of(*id));
    if (fill.shape == CellShape::Normal || terrain::within_shape(ball(), *id, fill.shape, point)) return fill.contents;
    return in_rest(*id, fill);
}

bool DeepWorld::in_water(const Vec3& point) const {
    return contents(point) == kWater;
}

bool DeepWorld::solid(const Vec3& point) const {
    const std::uint8_t c = contents(point);
    return c != kAir && c != kWater;
}

bool DeepWorld::needs_picks(const DeepCamera& camera) const {
    if (!last_) return true;
    // Moved by a part of its height, or turned out of the margin.
    const double height = std::max(1.0, std::abs(height_over_ground(camera.eye)));
    const double moved = (camera.eye - last_->eye).length();
    const double turned = angle_between(camera.frame().ahead, last_->frame().ahead);
    return moved > std::max(kLeastMoveM, kMoveOfHeight * height) || turned > 0.5 * (kViewMargin - 1.0) * camera.fovy ||
           camera.fovy != last_->fovy || camera.detail_fovy() != last_->detail_fovy();
}

void DeepWorld::ask_picks(const Ask& ask, std::uint64_t number, bool wait) {
    last_ = ask.camera;
    if (!picker_) {
        apply(pick_chunks(ask), number);
        return;
    }
    picker_->ask(number, ask);
    if (wait) picker_->wait_for(number);
}

void DeepWorld::take_picks() {
    if (!picker_) return;
    if (auto done = picker_->take(applied_)) apply(std::move(done->result), done->number);
}

void DeepWorld::update(const DeepCamera& camera, double aspect, double pixels_high, const Ready& ready_given,
                       bool force) {
    if (force || repick_ || needs_picks(camera)) {
        // The first picks, or asked to, waited for before going on.
        ask_picks({camera, aspect, pixels_high, options_.pixels}, ++asked_, force || picked_.empty());
        repick_ = false;
    }
    take_picks();
    const Ready ready = ready_given ? ready_given : [this](const ChunkKey& key) {
        return store_->find_mesh(key) != nullptr;
    };
    drawn_ = chunks_to_draw(terrain_->ball(), picked_, drawn_, backdrop_set_, ready);
    parts_ = cut_stand_ins(terrain_->ball(), picked_, seen_, drawn_);
    find_casting(ready);
}

void DeepWorld::find_casting(const Ready& ready) {
    if (!casting_stale_ && casting_of_ == drawn_ && casting_parts_ == parts_) return;
    casting_of_ = drawn_;
    casting_parts_ = parts_;
    casting_ = drawn_;
    casting_stale_ = false;
    int top = 0;  // the coarsest level of the casters
    for (const ChunkKey& key : casters_) top = std::max(top, static_cast<int>(key.level));
    // The chunks drawn, and those over them up to that level.
    FlatKeyMap<bool> drawn;  // true: itself, whole
    FlatKeyMap<char> cut;    // the columns where a part of one is drawn
    for (const ChunkPart& part : parts_) cut.insert(column_of(part.within));
    drawn.reserve(2 * drawn_.size());
    if (!casters_.empty()) {
        for (ChunkKey key : drawn_) {
            if (parts_of(parts_, key).empty()) {
                drawn[key] = true;
            } else {
                drawn.try_emplace(key, false);
            }
            while (key.level < top) {
                key = terrain_->ball().parent_chunk(key);
                if (!drawn.try_emplace(key, false).second) break;
            }
        }
    }
    for (const ChunkKey& key : casters_) {
        if (drawn.contains(key)) continue;
        if (!ready(key)) {
            casting_stale_ = true;
            continue;
        }
        bool under = cut.contains(column_of(key));
        for (ChunkKey over = key; !under && over.level < kMaxChunkLevel;) {
            over = terrain_->ball().parent_chunk(over);
            const auto found = drawn.find(over);
            under = (found != drawn.end() && found->second) || cut.contains(column_of(over));
        }
        if (!under) casting_.push_back(key);
    }
}

std::vector<ChunkKey> chunks_to_draw(const DeepBall& ball, std::span<const ChunkKey> picked,
                                     std::span<const ChunkKey> before, const std::unordered_set<ChunkKey>& backdrop,
                                     const DeepWorld::Ready& ready) {
    std::vector<ChunkKey> drawn;
    drawn.reserve(picked.size());
    FlatKeyMap<char> missing;
    int top = 0;  // the coarsest level missing
    for (const ChunkKey& key : picked) {
        if (ready(key)) {
            drawn.push_back(key);
        } else {
            missing.insert(key);
            top = std::max(top, static_cast<int>(key.level));
        }
    }
    if (missing.empty()) return drawn;
    FlatKeyMap<char> drawn_before;
    drawn_before.reserve(before.size());
    for (const ChunkKey& key : before) drawn_before.insert(key);
    std::vector<ChunkKey> keep;  // sorted and made unique at the end
    // Up from a chunk, to `last` at most, until visit() takes one.
    const auto ancestors = [&](ChunkKey key, int last, auto&& visit) {
        while (key.level < last) {
            key = ball.parent_chunk(key);
            if (visit(key)) return;
        }
    };
    // A coarser chunk drawn over a finer one not ready, drawn before or of
    // the backdrop...
    for (const auto& [m, unused] : missing) {
        ancestors(m, kMaxChunkLevel, [&](const ChunkKey& a) {
            if (!drawn_before.contains(a) && !(backdrop.contains(a) && ready(a))) return false;
            keep.push_back(a);
            return true;
        });
    }
    // ...or finer ones under a coarser one: none is missing over the
    // coarsest level missing.
    for (const ChunkKey& old : before) {
        if (missing.contains(old)) continue;
        ancestors(old, top, [&](const ChunkKey& a) {
            if (!missing.contains(a)) return false;
            keep.push_back(old);
            return true;
        });
    }
    std::ranges::sort(keep);
    keep.erase(std::unique(keep.begin(), keep.end()), keep.end());
    for (const ChunkKey& key : keep) {
        if (ready(key)) drawn.push_back(key);
    }
    return drawn;
}

std::span<const ChunkPart> parts_of(std::span<const ChunkPart> parts, const ChunkKey& key) {
    const auto of_key = std::ranges::equal_range(parts, key, {}, &ChunkPart::key);
    return {of_key.begin(), of_key.end()};
}

std::vector<ChunkPart> cut_stand_ins(const DeepBall& ball, std::span<const ChunkKey> picked, std::size_t seen,
                                     std::vector<ChunkKey>& drawn) {
    std::vector<ChunkPart> parts;
    FlatKeyMap<char> is_drawn;
    is_drawn.reserve(drawn.size());
    for (const ChunkKey& key : drawn) is_drawn.insert(key);
    // The coarser chunk drawn over each one missing, if any.
    struct Missing {
        ChunkKey key, over;
        bool seen = false;
    };
    std::vector<Missing> missing;
    FlatKeyMap<bool> stand_ins;  // true: needed whole
    int top = 0;                 // the coarsest level of them
    for (std::size_t i = 0; i < picked.size(); ++i) {
        if (is_drawn.contains(picked[i])) continue;
        for (ChunkKey over = picked[i]; over.level < kMaxChunkLevel;) {
            over = ball.parent_chunk(over);
            if (!is_drawn.contains(over)) continue;
            missing.push_back({picked[i], over, i < seen});
            stand_ins.try_emplace(over, false);
            top = std::max(top, static_cast<int>(over.level));
            break;
        }
    }
    if (missing.empty()) return parts;
    // The columns with something drawn in them, at any height: of each chunk
    // that stands in for none (true: its own) and those that hold them, up
    // to the coarsest stand-in; and those that hold a finer stand-in.
    FlatKeyMap<bool> columns;
    columns.reserve(2 * drawn.size());
    for (const ChunkKey& key : drawn) {
        ChunkKey column = column_of(key);
        if (!stand_ins.contains(key)) columns[column] = true;
        while (column.level < top) {
            column = ball.parent_chunk(column);
            if (!columns.try_emplace(column, false).second) break;
        }
    }
    // The parts of the triangle of a chunk missing where the finer chunks
    // under it leave a gap.
    const auto gaps = [&](const auto& self, const ChunkKey& column, const ChunkKey& over) -> void {
        const auto found = columns.find(column);
        if (found == columns.end()) {
            parts.push_back({over, column, false});
        } else if (!found->second && column.level > 0) {
            ChunkKey last;
            for (const ChunkKey& child : ball.child_chunks(column)) {
                const ChunkKey next = column_of(child);
                if (next != last) self(self, next, over);
                last = next;
            }
        }
    };
    FlatKeyMap<char> finer;  // the chunks missing with finer ones drawn under them
    {
        FlatKeyMap<char> is_missing;
        int coarsest = 0;
        for (const Missing& m : missing) {
            is_missing.insert(m.key);
            coarsest = std::max(coarsest, static_cast<int>(m.key.level));
        }
        for (ChunkKey key : drawn) {
            while (key.level < coarsest) {
                key = ball.parent_chunk(key);
                if (!is_missing.contains(key)) continue;
                finer.insert(key);
                break;
            }
        }
    }
    for (const Missing& m : missing) {
        if (!m.seen) continue;
        ChunkKey column = column_of(m.key);
        if (finer.contains(m.key)) {
            gaps(gaps, column, m.over);
            continue;
        }
        if (columns.contains(column)) {
            parts.push_back({m.over, m.key, true});
            continue;
        }
        // As large as it can be: up to the whole of the stand-in.
        bool beside = false;  // a coarser chunk drawn over or under it
        while (column.level < m.over.level) {
            const ChunkKey larger = ball.parent_chunk(column);
            if (const auto found = columns.find(larger); found != columns.end()) {
                beside = found->second;
                break;
            }
            column = larger;
        }
        if (beside) {
            parts.push_back({m.over, m.key, true});
        } else if (column.level == m.over.level) {
            stand_ins[m.over] = true;
        } else {
            parts.push_back({m.over, column, false});
        }
    }
    std::erase_if(parts, [&](const ChunkPart& part) { return stand_ins.find(part.key)->second; });
    std::ranges::sort(parts);
    parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
    std::erase_if(drawn, [&](const ChunkKey& key) {
        const auto found = stand_ins.find(key);
        return found != stand_ins.end() && !found->second && parts_of(parts, key).empty();
    });
    return parts;
}

DeepWorld::Picks DeepWorld::pick_chunks(const Ask& ask) {
    const auto started = std::chrono::steady_clock::now();
    const DeepCamera& camera = ask.camera;
    const View view = view_of(camera, ask.aspect, kViewMargin, terrain_->sea_radius() - kOpaqueDepth);
    const LodSettings settings{pixels_per_radian(camera.detail_fovy(), ask.pixels_high), ask.pixels, kHysteresis};
    selection_->update(camera.eye, settings, &view);
    Picks picks;
    std::vector<const SelectedChunk*> picked = nearest_first(*selection_);
    // From over the ground, the chunks wholly under it (caves) are seen only
    // through the entrances: after the rest.
    auto seen_end = picked.end();
    const auto buried = [&](const SelectedChunk* chunk) {
        if (chunk->bounds.key.level > terrain_->cave_level()) return false;
        // The ground's lowest over a chunk is the same each time: worked
        // out once (it is most of what picking took).
        if (buried_.size() > kMostBuriedKept) buried_.clear();
        const auto [at, fresh] = buried_.try_emplace(chunk->bounds.key, false);
        if (fresh) {
            const ChunkBounds& b = chunk->bounds;
            at->second = b.r_outer <= terrain_->sea_radius() + terrain_->elevation_range(b).first;
        }
        return at->second;
    };
    if (height_over_ground(camera.eye) > 0.0) {
        seen_end = std::stable_partition(picked.begin(), picked.end(),
                                         [&](const SelectedChunk* chunk) { return !buried(chunk); });
    }
    picks.seen = static_cast<std::size_t>(seen_end - picked.begin());
    // Of those under it, still nearest first, those near enough to be asked for.
    picks.asked = picks.seen;
    while (picks.asked < picked.size() && picked[picks.asked]->distance <= kBuriedReachM) ++picks.asked;
    // Of those seen, those in the window before those in its margin, which
    // are only there for turning.
    const View window = view_of(camera, ask.aspect, 1.0, terrain_->sea_radius() - kOpaqueDepth);
    const auto in_window = [&](const SelectedChunk* chunk) {
        const ChunkBounds& b = chunk->bounds;
        return window.sees(cone_patch(chunk->cone.axis, chunk->cone.angle, b.r_inner, b.r_outer));
    };
    picks.in_window =
        static_cast<std::size_t>(std::stable_partition(picked.begin(), seen_end, in_window) - picked.begin());
    picks.picked = keys_of(picked);
    // The backdrop all around, its cells larger; the horizon still hides what
    // is behind it.
    View all = view;
    all.sides = {};  // every point inside each
    // Its detail is that of the view without a zoom: zoomed in, the window
    // alone, picked above, is finer.
    const double around = pixels_per_radian(camera.wide_fovy(), ask.pixels_high);
    backdrop_selection_->update(camera.eye, {around, settings.pixels * kBackdropCoarser, kHysteresis}, &all);
    picks.backdrop = keys_of(nearest_first(*backdrop_selection_));
    // Those that cast shadows into the view from out of it: as fine as if
    // they were in it, so that a tree's shadow does not change as it turns
    // into the view.
    if (std::abs(height_over_ground(camera.eye)) < kCastersM) {
        View beside = view;
        const DeepCamera::Frame l = camera.local();
        const std::array<Vec3, 4> facing_in{l.ahead, l.ahead * -1.0, l.right, l.right * -1.0};
        for (std::size_t i = 0; i < facing_in.size(); ++i) {
            const Vec3& n = facing_in[i];
            beside.sides[i] = {n.x, n.y, n.z, kCastersM - dot(n, camera.eye)};
        }
        casters_selection_->update(camera.eye, {around, settings.pixels, kHysteresis}, &beside);
        std::vector<const SelectedChunk*> casters = nearest_first(*casters_selection_);
        if (height_over_ground(camera.eye) > 0.0) std::erase_if(casters, buried);
        picks.casters = keys_of(casters);
    }
    const auto took = std::chrono::steady_clock::now() - started;
    pick_ns_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(took).count());
    ++picks_made_;
    return picks;
}

void DeepWorld::apply(Picks picks, std::uint64_t number) {
    applied_ = number;
    picked_ = std::move(picks.picked);
    seen_ = picks.seen;
    in_window_ = picks.in_window;
    backdrop_ = std::move(picks.backdrop);
    backdrop_set_ = std::unordered_set<ChunkKey>(backdrop_.begin(), backdrop_.end());
    casters_ = std::move(picks.casters);
    casting_stale_ = true;
    // Those seen, the backdrop, those that only cast shadows, then those
    // under the ground near the eye.
    const auto seen = picked_.begin() + static_cast<std::ptrdiff_t>(seen_);
    std::vector<ChunkKey> wanted(picked_.begin(), seen);
    wanted.insert(wanted.end(), backdrop_.begin(), backdrop_.end());
    const FlatKeyMap<char> asked = [&] {
        FlatKeyMap<char> set;
        set.reserve(wanted.size());
        for (const ChunkKey& key : wanted) set.insert(key);
        return set;
    }();
    std::ranges::copy_if(casters_, std::back_inserter(wanted), [&](const ChunkKey& key) { return !asked.contains(key); });
    wanted.insert(wanted.end(), seen, picked_.begin() + static_cast<std::ptrdiff_t>(picks.asked));
    store_->request(wanted);
}

DeepWorld::~DeepWorld() = default;

std::optional<DeepWorld::Hit> DeepWorld::cast(const Vec3& from, const Vec3& direction, double distance) const {
    return cast(from, direction, distance, false);
}

std::optional<DeepWorld::Hit> DeepWorld::cast_to_dig(const Vec3& from, const Vec3& direction, double distance) const {
    std::optional<Hit> hit = cast(from, direction, distance, false);
    if (hit && contents(hit->point) == kWater && flow_->fed(hit->cell)) {
        if (std::optional<Hit> behind = cast(from, direction, distance, true)) return behind;
    }
    return hit;
}

std::optional<DeepWorld::Hit> DeepWorld::cast(const Vec3& from, const Vec3& direction, double distance,
                                              bool solid_only) const {
    const DeepBall& ball = terrain_->ball();
    const Vec3 d = direction.normalized();
    const double step = 0.2 * ball.shell_thickness();
    std::optional<DeepCellId> last;
    for (double s = 0.0; s <= distance; s += step) {
        const Vec3 p = from + d * s;
        const std::optional<DeepCellId> id = ball.locate(p);
        if (!id || id == last) continue;
        // A shaped cell is looked at again at each step, until its slope.
        const ChunkCell cell = ball.cell_of(*id);
        const auto [holds, shape, rest] = fill_of(cell);
        if (shape == CellShape::Normal) last = id;
        const std::uint8_t met = shape == CellShape::Normal ? holds : contents(p);
        if (met != kAir && !(solid_only && met == kWater)) {
            return Hit{*id, p, from + d * std::max(0.0, s - step)};
        }
    }
    return std::nullopt;
}

std::size_t DeepWorld::explode(const Vec3& place, double tnt_kg) {
    write_fallen(std::nullopt);
    const std::vector<DeepCellId> cells = fall_->crater(place, tnt_kg);
    const std::vector<terrain::FallingPiece::Part> held = fall_->held_in(cells);
    std::vector<terrain::CellEdit> edits;
    for (const DeepCellId& id : cells) edits.push_back({.id = id, .contents = kAir});
    store_->set(edits);
    flow_->opened(cells);
    fall_->exploded(place, tnt_kg, held);
    return cells.size();
}

std::size_t DeepWorld::fill(const Vec3& centre, double radius, std::uint8_t contents) {
    write_fallen(std::nullopt);  // or it would undo this
    const DeepBall& ball = terrain_->ball();
    const double step = 0.3 * ball.shell_thickness();
    const DeepCamera::Frame l = DeepCamera{centre}.local();
    std::set<DeepCellId> cells;
    for (double x = -radius; x <= radius; x += step) {
        for (double y = -radius; y <= radius; y += step) {
            for (double z = -radius; z <= radius; z += step) {
                if (x * x + y * y + z * z > radius * radius) continue;
                if (const auto id = ball.locate(centre + l.ahead * x + l.right * y + l.up * z)) cells.insert(*id);
            }
        }
    }
    std::vector<DeepCellId> changed;
    std::vector<terrain::CellEdit> edits;
    for (const DeepCellId& id : cells) edits.push_back({.id = id, .contents = contents});
    for (const terrain::CellChange& change : store_->set(edits)) {
        if (change.cell.key.level == 0) changed.push_back(ball.first_cell(change.cell));
    }
    if (contents == kAir) flow_->opened(changed);
    if (contents == kWater) flow_->poured(changed);
    fall_->edited(changed);
    return changed.size();
}

CellShape DeepWorld::shape(const DeepCellId& id) const { return edits_->shape(terrain_->ball().cell_of(id)); }

DeepWorld::Part DeepWorld::part_at(const Hit& hit) const {
    const CellFill fill = edits_->fill(ball().cell_of(hit.cell));
    if (fill.shape == CellShape::Normal || terrain::within_shape(ball(), hit.cell, fill.shape, hit.point)) {
        return {hit.cell, fill.shape};
    }
    if (fill.own_rest()) return {hit.cell, *rest(fill.shape), true};
    // In its rest, filled by the cell over it, or under it (in_rest()).
    const std::optional<DeepCellId> next = beside_rest(hit.cell, fill.shape);
    if (!next) return {hit.cell, fill.shape};
    const CellFill other = edits_->fill(ball().cell_of(*next));
    const bool top = is_top_shape(fill.shape);
    // Its own water, under air.
    if (is_wet_shape(fill.shape) && other.at_bottom() == kAir) return {hit.cell, fill.shape};
    if (other.own_rest() && (top ? is_bottom_shape(other.shape) : is_top_shape(other.shape))) {
        return {*next, *rest(other.shape), true};
    }
    return {*next, other.shape};
}

std::optional<DeepCellId> DeepWorld::slope_at(const Hit& hit) const {
    const auto open = [](std::uint8_t holds) { return holds == kAir || holds == kWater; };
    const std::optional<DeepCellId> from = ball().locate(hit.before);
    if (!from) return std::nullopt;
    const CellFill fill = fill_of(ball().cell_of(hit.cell));
    if (fill.shape != CellShape::Normal) {
        const bool over = from == beside_rest(hit.cell, fill.shape);
        // With something solid of its own in its rest, that is what is hit.
        const bool both = fill.own_rest() && !open(fill.rest);
        if (both && over) return hit.cell;
        // Through its rest, not a side of it.
        if (!both && (over || from == hit.cell) && open(in_rest(hit.cell, fill)) &&
            terrain::within_shape(ball(), hit.cell, fill.shape, hit.point)) {
            return hit.cell;
        }
    }
    // The one the ray came through, over its slope, to hit another.
    if (from == hit.cell) return std::nullopt;
    const CellFill beside = fill_of(ball().cell_of(*from));
    return beside.shape != CellShape::Normal && open(in_rest(*from, beside)) ? from : std::nullopt;
}

bool DeepWorld::dig(const Part& part) {
    write_fallen(std::nullopt);
    const DeepCellId& id = part.cell;
    CellFill fill = edits_->fill(ball().cell_of(id));
    if (!part.rest) {
        if (!fill.own_rest() || fill.rest == kAir || fill.rest == kWater) return put(id, kAir, CellShape::Normal, {});
        fill = {fill.rest, *rest(fill.shape), kAir};
    }
    // What it leaves is open to what is beside it, for water to run in there,
    // unless something solid is, which would take its place.
    fill.rest = kRestAsBeside;
    const std::uint8_t beside = in_rest(id, fill);
    if (beside != kAir && beside != kWater) fill.rest = kAir;
    return write(id, fill);
}

bool DeepWorld::put_on_slope(const DeepCellId& id, std::uint8_t contents, CellShape shape) {
    write_fallen(std::nullopt);
    CellFill fill = edits_->fill(ball().cell_of(id));
    if (fill.shape == CellShape::Normal) return false;
    if (shape == CellShape::Normal) {
        fill = {contents};
    } else if (is_top_shape(shape) == is_top_shape(fill.shape)) {
        // In the slope's place: the rest holds what it did, its water too.
        fill.contents = contents;
        fill.shape = is_wet_shape(fill.shape) ? wet_shape(shape) : dry_shape(shape);
    } else {
        // Against the slope, which keeps what the new shape leaves.
        fill.shape = *rest(shape);
        fill.rest = contents;
    }
    return write(id, fill);
}

bool DeepWorld::write(const DeepCellId& id, const CellFill& fill) {
    if (store_->set(id, fill.contents, fill.shape, fill.rest).empty()) return false;
    flow_->opened({&id, 1});
    fall_->edited({&id, 1});
    return true;
}

std::optional<DeepCellId> DeepWorld::room_at(const Hit& hit) const {
    const DeepBall& ball = terrain_->ball();
    const auto open = [&](const DeepCellId& id) {
        const std::uint8_t holds = edits_->contents(ball.cell_of(id));
        return holds == kAir || holds == kWater;
    };
    std::optional<DeepCellId> id = ball.locate(hit.before);
    if (!id || open(*id)) return id;
    const CellShape shape = edits_->shape(ball.cell_of(*id));
    if (shape == CellShape::Normal) return std::nullopt;
    // Found by its place: another band of shells has other triangles.
    const double half = 0.5 * ball.shell_thickness();
    const double radius = is_top_shape(shape) ? ball.boundary(id->shell + 1) + half : ball.boundary(id->shell) - half;
    id = ball.locate(hit.before.normalized() * radius);
    return id && open(*id) ? id : std::nullopt;
}

bool DeepWorld::put(const DeepCellId& id, std::uint8_t contents, CellShape shape, const Vec3& ahead) {
    write_fallen(std::nullopt);
    const SphericalTri t = terrain_->ball().triangle(id);
    CellFill fill{contents, turned_shape({t.a, t.b, t.c}, shape, ahead)};
    const std::uint8_t was = edits_->contents(terrain_->ball().cell_of(id));
    if (fill.shape != CellShape::Normal && contents != kAir && contents != kWater && (was == kAir || was == kWater)) {
        // Its rest stays of the air or the water there was, whatever is beside it.
        const std::uint8_t beside = in_rest(id, fill);
        if (beside != kAir && beside != kWater) {
            fill.rest = was;
        } else if (was == kWater && beside == kAir) {
            if (is_top_shape(fill.shape)) {
                fill.shape = wet_shape(fill.shape);
            } else {
                fill.rest = kWater;
            }
        }
    }
    if (store_->set(id, fill.contents, fill.shape, fill.rest).empty()) return false;
    if (contents == kWater) {
        flow_->poured({&id, 1});
    } else {
        flow_->opened({&id, 1});
    }
    fall_->edited({&id, 1});
    return true;
}

bool DeepWorld::slope(const DeepCellId& id, const Vec3& towards, bool top) {
    const DeepBall& ball = terrain_->ball();
    const ChunkCell cell = ball.cell_of(id);
    const CellFill fill = edits_->fill(cell);
    const std::uint8_t holds = fill.contents;
    if (holds == kAir || holds == kWater) return false;
    const SphericalTri t = ball.triangle(id);
    const CellShape shape = slope_towards({t.a, t.b, t.c}, towards, top);
    const CellShape now = dry_shape(fill.shape);
    if (store_->set(id, holds, now == shape ? CellShape::Normal : shape, fill.rest).empty()) return false;
    flow_->opened({&id, 1});
    return true;
}

bool DeepWorld::flow(double seconds) {
    if (flow_->still()) {
        flow_due_ = 0.0;
        return false;
    }
    flow_due_ = std::min(flow_due_ + seconds * (kFlowCells + kFlowOfWaiting * static_cast<double>(flow_->waiting())),
                         kMostFlowCells);
    const auto most = static_cast<std::size_t>(flow_due_);
    flow_due_ -= static_cast<double>(most);
    return most > 0 && flow_->step(most) > 0;
}

void DeepWorld::write_fallen(std::optional<double> seconds) {
    const auto began = std::chrono::steady_clock::now();
    while (written_ < writing_.size()) {
        const std::size_t count = std::min(kWriteCells, writing_.size() - written_);
        store_->set(std::span(writing_).subspan(written_, count));
        written_ += count;
        if (seconds && std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() >= *seconds) {
            break;
        }
    }
    if (written_ < writing_.size()) return;
    writing_.clear();
    written_ = 0;
    opened_.insert(opened_.end(), left_.begin(), left_.end());
    left_.clear();
}

void DeepWorld::open_left() {
    const auto began = std::chrono::steady_clock::now();
    while (!opened_.empty()) {
        const std::size_t count = std::min(kOpenCells, opened_.size());
        flow_->opened(std::span(opened_).last(count));
        opened_.resize(opened_.size() - count);
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() >= kOpenS) return;
    }
}

DeepWorld::Fallen DeepWorld::fall(double seconds, const std::optional<Vec3>& watcher) {
    if (watcher) fall_->keep_from(watcher);
    open_left();
    if (!writing_.empty()) {
        write_fallen(kWriteS);
        // What flies waits for none of it.
        fall_->fly(seconds);
        falling_.fly(terrain_->ball(), fall_->falling(), seconds);
        falling_.fade_stopped(terrain_->ball(), seconds);
        if (!writing_.empty()) return {};
        return {.changed = true, .stopped = std::exchange(stopped_, 0)};
    }
    // Those written at once meanwhile, for an edit (write_fallen()).
    const Fallen written{.changed = stopped_ > 0, .stopped = std::exchange(stopped_, 0)};
    const auto began = std::chrono::steady_clock::now();
    while (writing_.empty() && !fall_->searched() &&
           std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() < kSearchS) {
        left_ = fall_->search(kSearchCells);
    }
    // Let loose just now, it is drawn where it was until its cells are written.
    if (!writing_.empty()) {
        fall_->fly(seconds);
        seconds = 0.0;
    }
    const std::vector<terrain::FallingPiece> stopped =
        seconds > 0.0 ? fall_->step(seconds) : std::vector<terrain::FallingPiece>{};
    for (const terrain::FallingPiece& piece : stopped) stopped_ += piece.parts.size();
    falling_.advance(terrain_->ball(), fall_->falling(), stopped, seconds);
    return written;
}

void DeepWorld::settle() {
    while (!settled()) (void)fall(1.0);
    falling_.clear();
}

void DeepWorld::save() {
    settle();
    edits_->save();
}

double DeepWorld::cell_per_metre(const DeepCamera& camera, double pixels_high) const {
    return options_.pixels * (1.0 + kHysteresis) / pixels_per_radian(camera.detail_fovy(), pixels_high);
}

void DeepWorld::set_pixels(double pixels) {
    if (pixels == options_.pixels) return;
    options_.pixels = pixels;
    repick_ = true;
}

}  // namespace sphorex::viewer
