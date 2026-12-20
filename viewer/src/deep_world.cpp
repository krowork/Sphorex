#include "deep_world.hpp"

#include "flat_key_map.hpp"
#include "latest_only.hpp"

#include <algorithm>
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
/// Of a camera stood on it (radians: a little down).
constexpr double kStandPitch = -0.1;
/// stand_anywhere() draws this many places at most; a place is dry if the
/// cells at these heights over its ground (m) hold no water: a river's bed
/// and a lake's are under their water.
constexpr int kAnywhereTries = 4096;
constexpr std::array<double, 4> kDryProbeM{-1.0, 0.5, 1.5, 3.0};

/// Chunks, the nearest to an eye first (and alike, by their keys).
std::vector<ChunkKey> nearest_first(const DeepBall& ball, const Vec3& eye, const std::vector<ChunkKey>& keys) {
    std::vector<std::pair<double, ChunkKey>> near;
    near.reserve(keys.size());
    for (const ChunkKey& key : keys) near.emplace_back(chunk_distance(eye, ball.bounds(key)), key);
    std::sort(near.begin(), near.end());
    std::vector<ChunkKey> out;
    out.reserve(near.size());
    for (const auto& [distance, key] : near) out.push_back(key);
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
                     std::shared_ptr<const terrain::DeepSurface> surface,
                     std::shared_ptr<const terrain::DeepWaters> waters)
    : options_(options) {
    const double sea = params.tectonics.planet_radius_km * 1000.0;
    terrain_ = std::make_unique<terrain::DeepTerrain>(DeepBall({.radius = sea + options.sky_m, .depth = options.depth}),
                                                      params, std::move(surface), std::move(waters));
    edits_ = std::make_unique<terrain::DeepEdits>(*terrain_, options.edits);
    // The sea's top at its level in the coarse chunks, so that those of
    // different levels meet.
    store_ = std::make_unique<terrain::ChunkStore>(
        *terrain_, edits_.get(),
        terrain::ChunkStoreConfig{.priority = kChunksPriority,
                                  .threads = options.threads,
                                  .meshes = true,
                                  .mesh_options = {.sea_radius = terrain_->sea_radius(),
                                                   .sea_cell_m = terrain::DeepTerrain::kSeaCellM},
                                  .background = true});
    selection_ = std::make_unique<ChunkSelection>(terrain_->ball(), edits_->classifier());
    backdrop_selection_ = std::make_unique<ChunkSelection>(terrain_->ball(), edits_->classifier());
    if (options.pick_in_background) {
        picker_ = std::make_unique<LatestOnly<Ask, Picks>>([this](const Ask& ask) { return pick_chunks(ask); });
    }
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
    const Vec3 dir = land.value_or(start);
    DeepCamera camera;
    camera.eye = dir * (terrain_->sea_radius() + std::max(0.0, terrain_->elevation(dir, 0)) + height_m);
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
        DeepCamera camera;
        camera.eye = dir * (ground_radius + height_m);
        camera.heading = random.uniform(0.0, 2.0 * std::numbers::pi);
        camera.pitch = kStandPitch;
        return camera;
    }
    return stand(20.0, 10.0, height_m);
}

double DeepWorld::height_over_ground(const Vec3& point) const {
    return point.length() - (terrain_->sea_radius() + terrain_->elevation(point.normalized(), 0));
}

std::uint8_t DeepWorld::contents(const Vec3& point) const {
    const std::optional<DeepCellId> id = ball().locate(point);
    return id ? edits_->contents(ball().cell_of(*id)) : kAir;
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
           camera.fovy != last_->fovy;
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

DeepWorld::Picks DeepWorld::pick_chunks(const Ask& ask) {
    const DeepBall& ball = terrain_->ball();
    const DeepCamera& camera = ask.camera;
    const View view = view_of(camera, ask.aspect, kViewMargin, terrain_->sea_radius() - kOpaqueDepth);
    const LodSettings settings{pixels_per_radian(camera.detail_fovy(), ask.pixels_high), ask.pixels, kHysteresis};
    selection_->update(camera.eye, settings, &view);
    Picks picks;
    picks.picked = nearest_first(ball, camera.eye, selection_->chunks());
    // From over the ground, the chunks wholly under it (caves) are seen only
    // through the entrances: after the rest.
    auto seen_end = picks.picked.end();
    if (height_over_ground(camera.eye) > 0.0) {
        const auto buried = [&](const ChunkKey& key) {
            if (key.level > terrain_->cave_level()) return false;
            const ChunkBounds bounds = ball.bounds(key);
            return bounds.r_outer <= terrain_->sea_radius() + terrain_->elevation_range(bounds).first;
        };
        seen_end = std::stable_partition(picks.picked.begin(), picks.picked.end(),
                                         [&](const ChunkKey& key) { return !buried(key); });
    }
    picks.seen = static_cast<std::size_t>(seen_end - picks.picked.begin());
    // Of those under it, still nearest first, those near enough to be asked for.
    picks.asked = picks.seen;
    while (picks.asked < picks.picked.size() &&
           chunk_distance(camera.eye, ball.bounds(picks.picked[picks.asked])) <= kBuriedReachM) {
        ++picks.asked;
    }
    // Of those seen, those in the window before those in its margin, which
    // are only there for turning.
    const View window = view_of(camera, ask.aspect, 1.0, terrain_->sea_radius() - kOpaqueDepth);
    const auto in_window = [&](const ChunkKey& key) { return window.sees(chunk_patch(ball.bounds(key))); };
    picks.in_window = static_cast<std::size_t>(
        std::stable_partition(picks.picked.begin(), seen_end, in_window) - picks.picked.begin());
    // The backdrop all around, its cells larger; the horizon still hides what
    // is behind it.
    View all = view;
    all.sides = {};  // every point inside each
    // Its detail is that of the view without a zoom: zoomed in, the window
    // alone, picked above, is finer.
    const double around = pixels_per_radian(camera.wide_fovy(), ask.pixels_high);
    backdrop_selection_->update(camera.eye, {around, settings.pixels * kBackdropCoarser, kHysteresis}, &all);
    picks.backdrop = nearest_first(ball, camera.eye, backdrop_selection_->chunks());
    return picks;
}

void DeepWorld::apply(Picks picks, std::uint64_t number) {
    applied_ = number;
    picked_ = std::move(picks.picked);
    seen_ = picks.seen;
    in_window_ = picks.in_window;
    backdrop_ = std::move(picks.backdrop);
    backdrop_set_ = std::unordered_set<ChunkKey>(backdrop_.begin(), backdrop_.end());
    // Those seen, the backdrop, then those under the ground near the eye.
    const auto seen = picked_.begin() + static_cast<std::ptrdiff_t>(seen_);
    std::vector<ChunkKey> wanted(picked_.begin(), seen);
    wanted.insert(wanted.end(), backdrop_.begin(), backdrop_.end());
    wanted.insert(wanted.end(), seen, picked_.begin() + static_cast<std::ptrdiff_t>(picks.asked));
    store_->request(wanted);
}

DeepWorld::~DeepWorld() = default;

std::optional<DeepWorld::Hit> DeepWorld::cast(const Vec3& from, const Vec3& direction, double distance) const {
    const DeepBall& ball = terrain_->ball();
    const Vec3 d = direction.normalized();
    const double step = 0.2 * ball.shell_thickness();
    std::optional<DeepCellId> last;
    for (double s = 0.0; s <= distance; s += step) {
        const Vec3 p = from + d * s;
        const std::optional<DeepCellId> id = ball.locate(p);
        if (!id || id == last) continue;
        last = id;
        if (edits_->contents(ball.cell_of(*id)) != kAir) {
            return Hit{*id, p, from + d * std::max(0.0, s - step)};
        }
    }
    return std::nullopt;
}

std::size_t DeepWorld::fill(const Vec3& centre, double radius, std::uint8_t contents) {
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
    std::size_t changed = 0;
    for (const DeepCellId& id : cells) {
        if (!store_->set(id, contents).empty()) ++changed;
    }
    return changed;
}

void DeepWorld::save() { edits_->save(); }

double DeepWorld::cell_per_metre(const DeepCamera& camera, double pixels_high) const {
    return options_.pixels * (1.0 + kHysteresis) / pixels_per_radian(camera.detail_fovy(), pixels_high);
}

void DeepWorld::set_pixels(double pixels) {
    if (pixels == options_.pixels) return;
    options_.pixels = pixels;
    repick_ = true;
}

}  // namespace sphorex::viewer
