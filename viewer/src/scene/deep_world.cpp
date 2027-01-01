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
#include <future>
#include <numbers>
#include <thread>
#include <tuple>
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

/// The view picked is this much wider than the window, so that turning a
/// little does not need picking again.
constexpr double kViewMargin = 1.35;
/// How far out of it a chunk still counts as in it (m): what the angles of
/// small chunks lose in doubles, and more.
constexpr double kViewSlackM = 0.5;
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
/// Once it has gone on for so long (s), as of a large tree in fine cells, this
/// long: some frames take longer, for it to fall sooner.
constexpr double kLongSearchS = 0.25;
constexpr double kMoreSearchS = 0.010;
constexpr std::size_t kSearchCells = 8;
/// And the cells that fell are written this long a frame (s), so many at a time;
/// twice as many each time, while they take less than kWriteStepS: those
/// beside each other take far less together.
constexpr double kWriteS = 0.004;
constexpr double kWriteStepS = 0.004;
/// Longer, if they are more than so many.
constexpr double kMoreWriteS = 0.008;
constexpr std::size_t kManyWritten = 20'000;
/// And to look for water beside those left (s), so many cells at a time.
constexpr double kOpenS = 0.002;
constexpr std::size_t kOpenCells = 8;
/// fall_meanwhile() has what falls go on by this much a step at most (s): if they
/// take longer than that, it falls slower.
constexpr double kMostDueS = 0.1;

/// fill() looks at places on so many threads at most, if it goes so many steps
/// across.
constexpr std::size_t kMostFillThreads = 8;
constexpr std::size_t kManySteps = 48;

/// Of a chunk that the store does not hold, so many cells are worked out alone,
/// and from there on it is made whole: it takes as long as some hundreds.
constexpr std::size_t kReadAlone = 512;
/// And so many of those are kept at most.
constexpr std::size_t kMostReadChunks = 1024;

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

/// The contents that are leaves (ChunkMeshOptions::leaves).
std::array<bool, 256> leaf_contents() {
    std::array<bool, 256> out{};
    for (std::size_t m = 0; m < terrain::kDeepMaterialCount; ++m) {
        out[m] = terrain::is_foliage(static_cast<terrain::DeepMaterial>(m));
    }
    return out;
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
    view.slack_m = kViewSlackM;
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
                                  .kinds = terrain::deep_material_kinds(),
                                  .mesh_options = {.sea_radius = sea_radius,
                                                   .sea_top = sea_top,
                                                   .sea_ice = static_cast<std::uint8_t>(terrain::DeepMaterial::SeaIce),
                                                   .leaves = leaf_contents()},
                                  .background = true});
    flow_ = std::make_unique<terrain::WaterFlow>(
        ball,
        [this](const DeepCellId& id) {
            const ChunkCell cell = terrain_->ball().cell_of(id);
            return terrain::WaterFlow::Cell{contents_of(cell), !edits_->edit(id)};
        },
        [this](const DeepCellId& id, std::uint8_t contents) { store_->set(id, contents); });
    fall_ = std::make_unique<terrain::CellFall>(
        ball,
        [this](const DeepCellId& id) { return read_for_fall(id); },
        [this](std::span<const terrain::CellEdit> edits) {
            write_later(edits);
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

std::uint8_t DeepWorld::contents_of(const ChunkCell& cell) const {
    const std::optional<std::uint8_t> held = store_->find_cell(cell);
    return held ? *held : edits_->contents(cell);
}

std::uint8_t DeepWorld::read_for_fall(const DeepCellId& id) {
    const ChunkCell cell = ball().cell_of(id);
    if (const std::optional<std::uint8_t> held = store_->find_cell(cell)) return *held;
    ReadChunk& chunk = read_chunks_[cell.key];
    if (!chunk.cells) {
        if (++chunk.read < kReadAlone) return edits_->contents(cell);
        chunk.cells = terrain_->generate(ball().geometry(cell.key));
    }
    return edits_->edit(id).value_or(chunk.cells->at(cell.local));
}

std::uint8_t DeepWorld::contents(const Vec3& point) const {
    const std::optional<DeepCellId> id = ball().locate(point);
    return id ? contents_of(ball().cell_of(*id)) : kAir;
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

void DeepWorld::update(const DeepCamera& camera, double aspect, double pixels_high, const ChunkTest& ready_given,
                       bool force) {
    if (force || repick_ || needs_picks(camera)) {
        // The first picks, or asked to, waited for before going on.
        ask_picks({camera, aspect, pixels_high, options_.pixels, options_.far_coarser}, ++asked_, force || picked_.empty());
        repick_ = false;
    }
    take_picks();
    const ChunkTest ready = ready_given ? ready_given : [this](const ChunkKey& key) {
        return store_->find_mesh(key) != nullptr;
    };
    drawing_ = next_drawing(ball(), {picked_, seen_, backdrop_set_}, drawing_, ready);
    find_casting(ready);
}

void DeepWorld::find_casting(const ChunkTest& ready) {
    if (!casting_stale_ && casting_of_ == drawing_) return;
    casting_of_ = drawing_;
    casting_ = drawn();
    casting_stale_ = false;
    int top = 0;  // the coarsest level of the casters
    for (const ChunkKey& key : casters_) top = std::max(top, static_cast<int>(key.level));
    // The chunks drawn, and those over them up to that level.
    FlatKeyMap<bool> covered;  // true: itself, whole
    FlatKeyMap<char> cut;      // the columns where a part of one is drawn
    for (const ChunkPart& part : parts()) cut.insert(column_of(part.within));
    covered.reserve(2 * drawn().size());
    if (!casters_.empty()) {
        for (ChunkKey key : drawn()) {
            if (parts_of(parts(), key).empty()) {
                covered[key] = true;
            } else {
                covered.try_emplace(key, false);
            }
            while (key.level < top) {
                key = terrain_->ball().parent_chunk(key);
                if (!covered.try_emplace(key, false).second) break;
            }
        }
    }
    for (const ChunkKey& key : casters_) {
        if (covered.contains(key)) continue;
        if (!ready(key)) {
            casting_stale_ = true;
            continue;
        }
        bool under = cut.contains(column_of(key));
        for (ChunkKey over = key; !under && over.level < kMaxChunkLevel;) {
            over = terrain_->ball().parent_chunk(over);
            const auto found = covered.find(over);
            under = (found != covered.end() && found->second) || cut.contains(column_of(over));
        }
        if (!under) casting_.push_back(key);
    }
}

DeepWorld::Picks DeepWorld::pick_chunks(const Ask& ask) {
    const auto started = std::chrono::steady_clock::now();
    const DeepCamera& camera = ask.camera;
    const View view = view_of(camera, ask.aspect, kViewMargin, terrain_->sea_radius() - kOpaqueDepth);
    const double full_m = std::max(kFullDetailM, height_over_ground(camera.eye));
    // Binoculars are for what is far: the finer they ask for, the less it coarsens.
    const double detail = pixels_per_radian(camera.detail_fovy(), ask.pixels_high);
    const double zoomed = detail / pixels_per_radian(camera.wide_fovy(), ask.pixels_high);
    LodSettings settings{detail, ask.pixels * crowded_, kHysteresis, std::max(1.0, ask.far_coarser / zoomed), full_m};
    selection_->update(camera.eye, settings, &view);
    // More than would be made in a while, or fit: coarser, all of them.
    while (selection_->selected().size() > kMostPicked && crowded_ < kMostCrowded) {
        crowded_ *= std::numbers::sqrt2;
        settings.pixels = ask.pixels * crowded_;
        selection_->update(camera.eye, settings, &view);
    }
    // And finer again, from the next on, once twice as many would be few.
    if (crowded_ > 1.0 && 3 * selection_->selected().size() < kMostPicked) crowded_ = std::max(1.0, crowded_ / std::numbers::sqrt2);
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
    backdrop_selection_->update(camera.eye, {around, ask.pixels * kBackdropCoarser, kHysteresis}, &all);
    picks.backdrop = keys_of(nearest_first(*backdrop_selection_));
    // Those that cast shadows into the view from out of it: near the eye as
    // fine as if they were in it, so that nothing beside it changes as it turns
    // into the view; farther, coarser, as only their shadows are seen.
    if (std::abs(height_over_ground(camera.eye)) < kCastersM) {
        View beside = view;
        const DeepCamera::Frame l = camera.local();
        const std::array<Vec3, 4> facing_in{l.ahead, l.ahead * -1.0, l.right, l.right * -1.0};
        for (std::size_t i = 0; i < facing_in.size(); ++i) {
            const Vec3& n = facing_in[i];
            beside.sides[i] = {n.x, n.y, n.z, kCastersM - dot(n, camera.eye)};
        }
        casters_selection_->update(camera.eye, {around, settings.pixels, kHysteresis, std::max(ask.far_coarser, kCastersCoarser), std::max(kCastersFineM, height_over_ground(camera.eye))}, &beside);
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
        last = id;
        const std::uint8_t met = contents_of(ball.cell_of(*id));
        if (met != kAir && !(solid_only && met == kWater)) {
            return Hit{*id, p, from + d * std::max(0.0, s - step)};
        }
    }
    return std::nullopt;
}

std::size_t DeepWorld::explode(const Vec3& place, double tnt_kg) {
    finish_work();
    return blow_up(place, tnt_kg);
}

void DeepWorld::explode_meanwhile(const Vec3& place, double tnt_kg) {
    ask({.run = [this, place, tnt_kg] { return blow_up(place, tnt_kg) > 0; }, .blast = true});
}

void DeepWorld::ask(Job job) {
    jobs_.push_back(std::move(job));
    (void)go_on_working();
}

bool DeepWorld::go_on_working() {
    if (work_.valid()) {
        if (work_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return true;
        blasting_ = on_job_ = false;
        working_s_ = 0.0;
        Done done = work_.get();
        untold_.changed = untold_.changed || done.fallen.changed;
        untold_.stopped += done.fallen.stopped;
        untold_.put = untold_.put || done.fallen.put;
        if (done.looks) falling_seen_.add(std::move(*done.looks), done.seconds);
    }
    if (jobs_.empty()) return false;
    const Job next = std::move(jobs_.front());
    jobs_.pop_front();
    work_ = std::async(std::launch::async, [next] {
        Done done;
        done.fallen.changed = next.run();
        done.fallen.put = done.fallen.changed && next.puts;
        return done;
    });
    blasting_ = next.blast;
    on_job_ = true;
    return true;
}

void DeepWorld::finish_work() {
    while (go_on_working()) work_.wait();
}

std::size_t DeepWorld::blow_up(const Vec3& place, double tnt_kg) {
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
    finish_work();
    return fill_now(centre, radius, contents);
}

bool DeepWorld::fill_meanwhile(const Vec3& centre, double radius, std::uint8_t contents) {
    // Of fine cells it is long to find them, whatever goes on.
    ask({.run = [=, this] { return fill_now(centre, radius, contents) > 0; }, .puts = contents != kAir});
    return true;
}

std::size_t DeepWorld::fill_now(const Vec3& centre, double radius, std::uint8_t contents) {
    write_fallen(std::nullopt);  // or it would undo this
    const DeepBall& ball = terrain_->ball();
    const double step = 0.3 * ball.shell_thickness();
    const DeepCamera::Frame l = DeepCamera{centre}.local();
    const auto steps = static_cast<std::size_t>(2.0 * radius / step) + 1;
    // In fine cells there are millions of places to look at: on several threads.
    const std::size_t threads =
        steps < kManySteps ? 1 : std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, kMostFillThreads);
    const auto find = [&](std::size_t first) {
        std::vector<DeepCellId> in;
        for (std::size_t i = first; i < steps; i += threads) {
            const double x = -radius + static_cast<double>(i) * step;
            for (double y = -radius; y <= radius; y += step) {
                for (double z = -radius; z <= radius; z += step) {
                    if (x * x + y * y + z * z > radius * radius) continue;
                    const auto id = ball.locate(centre + l.ahead * x + l.right * y + l.up * z);
                    if (id && (in.empty() || in.back() != *id)) in.push_back(*id);
                }
            }
        }
        std::ranges::sort(in);
        in.erase(std::ranges::unique(in).begin(), in.end());
        return in;
    };
    std::vector<std::future<std::vector<DeepCellId>>> others;
    for (std::size_t t = 1; t < threads; ++t) others.push_back(std::async(std::launch::async, find, t));
    std::vector<DeepCellId> cells = find(0);
    for (auto& other : others) {
        const std::vector<DeepCellId> its = other.get();
        cells.insert(cells.end(), its.begin(), its.end());
    }
    std::ranges::sort(cells);
    cells.erase(std::ranges::unique(cells).begin(), cells.end());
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

std::optional<DeepCellId> DeepWorld::room_at(const Hit& hit) const {
    const DeepBall& ball = terrain_->ball();
    const std::optional<DeepCellId> id = ball.locate(hit.before);
    if (!id) return std::nullopt;
    const std::uint8_t holds = edits_->contents(ball.cell_of(*id));
    return holds == kAir || holds == kWater ? id : std::nullopt;
}

bool DeepWorld::put(const DeepCellId& id, std::uint8_t contents) {
    finish_work();
    return put_now(id, contents);
}

bool DeepWorld::put_meanwhile(const DeepCellId& id, std::uint8_t contents) {
    if (!go_on_working() && writing_.empty()) return put_now(id, contents);
    // But by what was asked for before it, which may be of the same cell.
    if (jobs_.empty() && !on_job_ && contents_of(ball().cell_of(id)) == contents) return false;
    ask({.run = [=, this] { return put_now(id, contents); }, .puts = contents != kAir});
    return true;
}

bool DeepWorld::put_now(const DeepCellId& id, std::uint8_t contents) {
    write_fallen(std::nullopt);
    if (store_->set(id, contents).empty()) return false;
    if (contents == kWater) {
        flow_->poured({&id, 1});
    } else {
        flow_->opened({&id, 1});
    }
    fall_->edited({&id, 1});
    return true;
}

bool DeepWorld::flow(double seconds) {
    finish_work();
    return go_on_flowing(seconds);
}

bool DeepWorld::go_on_flowing(double seconds) {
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

void DeepWorld::write_later(std::span<const terrain::CellEdit> edits) {
    if (edits.size() <= kWriteCells) {
        writing_.insert(writing_.end(), edits.begin(), edits.end());
        return;
    }
    // Those of a chunk together, and in it those over each other: a chunk is
    // packed again each time that any of it is written.
    std::unordered_map<ChunkKey, std::vector<terrain::CellEdit>> chunks;
    std::vector<terrain::CellEdit>* in = nullptr;
    // Those of a chunk, by its quad and its layers.
    auto of = [&, band = std::pair{-1, 0u}](const DeepCellId& id) mutable {
        if (band.first != id.depth) band = {id.depth, ball().band(id.depth).first};
        return std::tuple{id.depth, id.base, id.path >> kChunkColumnDepth, (id.shell - band.second) / kChunkLayers};
    };
    std::optional<decltype(of(edits.front().id))> last;
    for (const terrain::CellEdit& edit : edits) {
        const auto its = of(edit.id);
        if (last != its) in = &chunks[ball().chunk_of(edit.id, 0)];
        last = its;
        in->push_back(edit);
    }
    // The highest first: a tree goes on falling meanwhile, and its top is the
    // first to leave where it stood.
    std::vector<ChunkKey> order;
    for (const auto& [key, its] : chunks) order.push_back(key);
    std::ranges::sort(order, [](const ChunkKey& m, const ChunkKey& n) {
        if (m.depth != n.depth) return m.depth > n.depth;
        if (m.group != n.group) return m.group > n.group;
        return m < n;
    });
    writing_.reserve(writing_.size() + edits.size());
    for (const ChunkKey& key : order) {
        const std::vector<terrain::CellEdit>& its = chunks.at(key);
        writing_.insert(writing_.end(), its.begin(), its.end());
    }
}

void DeepWorld::write_fallen(std::optional<double> seconds) {
    const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double began = now();
    for (double at = began; written_ < writing_.size();) {
        const std::size_t count = std::min(write_cells_, writing_.size() - written_);
        store_->set(std::span(writing_).subspan(written_, count));
        written_ += count;
        const double took = now() - std::exchange(at, now());
        if (took < kWriteStepS) {
            write_cells_ *= 2;
        } else if (took > 2.0 * kWriteStepS) {
            write_cells_ = std::max(kWriteCells, write_cells_ / 2);
        }
        if (seconds && now() - began >= *seconds) break;
    }
    if (written_ < writing_.size()) return;
    writing_.clear();
    written_ = 0;
    goes_on_ = false;
    write_cells_ = kWriteCells;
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

void DeepWorld::search_for(double seconds) {
    const auto began = std::chrono::steady_clock::now();
    // Until there is anything more to write.
    const std::size_t writing = writing_.size();
    while (writing_.size() == writing && !fall_->searched() &&
           std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() < seconds) {
        const std::vector<DeepCellId> left = fall_->search(kSearchCells);
        left_.insert(left_.end(), left.begin(), left.end());
    }
}

DeepWorld::Fallen DeepWorld::fall(double seconds, const std::optional<Vec3>& watcher) {
    finish_work();
    falling_.show_on_grid(on_grid_);
    const Fallen now = go_on_falling(seconds, watcher);
    falling_seen_.show(falling_.looks());
    const Fallen before = std::exchange(untold_, {});
    return {.changed = before.changed || now.changed, .stopped = before.stopped + now.stopped, .put = before.put};
}

DeepWorld::Fallen DeepWorld::fall_meanwhile(double seconds, const std::optional<Vec3>& watcher) {
    due_s_ = std::min(due_s_ + seconds, kMostDueS);
    bool goes_on = go_on_working();
    if (!goes_on) {
        const bool calm = rests() && flow_->still();
        goes_on = !calm || !calm_ || !falling_.empty();
        if (goes_on) {
            calm_ = calm;
            working_s_ = std::exchange(due_s_, 0.0);
            work_ = std::async(std::launch::async, [this, watcher, step = working_s_, on_grid = on_grid_] {
                falling_.show_on_grid(on_grid);
                Done done;
                done.seconds = step;
                const bool ran = go_on_flowing(step);
                done.fallen = go_on_falling(step, watcher);
                done.fallen.changed = done.fallen.changed || ran;
                done.looks = falling_.looks();
                return done;
            });
        }
    }
    // What falls waits for an explosion, and nothing for what rests.
    if (!goes_on || blasting_) due_s_ = 0.0;
    falling_seen_.advance(seconds, goes_on ? std::optional(working_s_ + due_s_) : std::nullopt);
    return std::exchange(untold_, {});
}

DeepWorld::Fallen DeepWorld::go_on_falling(double seconds, const std::optional<Vec3>& watcher) {
    if (watcher) fall_->keep_from(watcher);
    open_left();
    if (!writing_.empty()) {
        write_fallen(writing_.size() > kManyWritten ? kMoreWriteS : kWriteS);
        if (goes_on_ && !falling_.making() && seconds > 0.0) {
            // What it hits as it comes down is told by the search.
            search_for(kSearchS);
            const std::vector<terrain::FallingPiece> stopped = fall_->step(seconds, false);
            for (const terrain::FallingPiece& piece : stopped) stopped_ += piece.parts.size();
            falling_.advance(terrain_->ball(), fall_->falling(), stopped, seconds);
            // What came to lie is to be in the world before any more is.
            if (!stopped.empty()) goes_on_ = false;
            return {};
        }
        if (goes_on_) {
            fall_->fly(seconds);
            falling_.advance(terrain_->ball(), fall_->falling(), {}, 0.0);
            return {};
        }
        // What flies waits for none of it.
        fall_->fly(seconds);
        falling_.fly(terrain_->ball(), fall_->falling(), seconds);
        falling_.fade_stopped(terrain_->ball(), seconds);
        if (!writing_.empty()) return {};
        return {.changed = true, .stopped = std::exchange(stopped_, 0)};
    }
    // Those written at once meanwhile, for an edit (write_fallen()).
    const Fallen written{.changed = stopped_ > 0, .stopped = std::exchange(stopped_, 0)};
    if (rests() || read_chunks_.size() > kMostReadChunks) read_chunks_.clear();
    searching_s_ = fall_->searched() ? 0.0 : searching_s_ + seconds;
    const double most = searching_s_ > kLongSearchS ? kMoreSearchS : kSearchS;
    search_for(most);
    goes_on_ = writing_.size() > kManyWritten;
    // Let loose just now, it is drawn where it was until its cells are written;
    // one of very many only until its meshes are made (goes_on_).
    if (!writing_.empty() || falling_.making()) {
        fall_->fly(seconds);
        seconds = 0.0;
    }
    const std::vector<terrain::FallingPiece> stopped =
        seconds > 0.0 ? fall_->step(seconds) : std::vector<terrain::FallingPiece>{};
    for (const terrain::FallingPiece& piece : stopped) stopped_ += piece.parts.size();
    falling_.advance(terrain_->ball(), fall_->falling(), stopped, seconds);
    // A large one comes to lie over many steps, which wait for none to be written.
    goes_on_ = goes_on_ || (!writing_.empty() && stopped.empty() && std::ranges::any_of(fall_->falling(), [](const terrain::FallingPiece& p) {
        return p.motion == terrain::FallingPiece::Motion::Lies && p.parts.size() > kManyWritten;
    }));
    return written;
}

void DeepWorld::settle() {
    finish_work();
    while (!settled()) (void)fall(1.0);
    falling_.clear();
    falling_seen_.show({});
}

void DeepWorld::save() {
    // Kept nowhere, what falls need not be known to its end.
    if (options_.edits.empty()) return;
    settle();
    edits_->save();
}

double DeepWorld::cell_per_metre(const DeepCamera& camera, double pixels_high) const {
    return options_.pixels * options_.far_coarser * (1.0 + kHysteresis) / pixels_per_radian(camera.detail_fovy(), pixels_high);
}

void DeepWorld::set_pixels(double pixels) {
    if (pixels == options_.pixels) return;
    options_.pixels = pixels;
    repick_ = true;
}

void DeepWorld::set_far_coarser(double times) {
    if (times == options_.far_coarser) return;
    options_.far_coarser = times;
    repick_ = true;
}

}  // namespace sphorex::viewer
