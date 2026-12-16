#include "deep_world.hpp"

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

constexpr double kMaxPitch = 89.0 * std::numbers::pi / 180.0;
/// The view picked is this much wider than the window, so that turning a
/// little does not need picking again.
constexpr double kViewMargin = 1.35;
/// What hides what is behind it: under the deepest sea.
constexpr double kOpaqueDepth = 12'000.0;
/// Of the levels picked (LodSettings::hysteresis).
constexpr double kHysteresis = 0.25;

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

DeepCamera::Frame DeepCamera::local() const {
    const Vec3 up = eye.normalized();
    Vec3 east = cross(Vec3{0.0, 0.0, 1.0}, up);
    east = east.length() > 1e-9 ? east.normalized() : Vec3{0.0, 1.0, 0.0};
    const Vec3 north = cross(up, east);
    return {north, east, up};
}

DeepCamera::Frame DeepCamera::frame() const {
    const Frame l = local();  // ahead = north, right = east
    const Vec3 level = l.ahead * std::cos(heading) + l.right * std::sin(heading);
    const Vec3 ahead = (level * std::cos(pitch) + l.up * std::sin(pitch)).normalized();
    const Vec3 right = cross(ahead, l.up).normalized();
    return {ahead, right, cross(right, ahead)};
}

void DeepCamera::move(double forward, double right, double up) {
    const Frame l = local();
    const Vec3 level = l.ahead * std::cos(heading) + l.right * std::sin(heading);
    const Vec3 side = cross(level, l.up).normalized();
    eye += level * forward + side * right + l.up * up;
}

void DeepCamera::turn(double heading_change, double pitch_change) {
    heading = std::remainder(heading + heading_change, 2.0 * std::numbers::pi);
    pitch = std::clamp(pitch + pitch_change, -kMaxPitch, kMaxPitch);
}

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
    store_ = std::make_unique<terrain::ChunkStore>(*terrain_, edits_.get(),
                                                  terrain::ChunkStoreConfig{.threads = options.threads, .meshes = true});
    selection_ = std::make_unique<ChunkSelection>(terrain_->ball(), edits_->classifier());
    backdrop_selection_ = std::make_unique<ChunkSelection>(terrain_->ball(), edits_->classifier());
    if (options.pick_in_background) {
        picker_ = std::make_unique<Picker>([this](const Ask& ask) { return pick_chunks(ask); });
    }
}

DeepCamera DeepWorld::stand(double latitude_deg, double longitude_deg, double height_m) const {
    const double lat = latitude_deg * std::numbers::pi / 180.0;
    const double lon = longitude_deg * std::numbers::pi / 180.0;
    const Vec3 start{std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
    // Outwards in a spiral to the nearest land: some 2.5 km apart out to
    // some 1300 km, then some 50 km apart over the whole planet.
    const DeepCamera::Frame l = DeepCamera{start}.local();
    const auto at = [&](double angle, double distance) {
        const Vec3 tangent = l.ahead * std::cos(angle) + l.right * std::sin(angle);
        return start * std::cos(distance) + tangent * std::sin(distance);
    };
    Vec3 dir = start;
    bool found = false;
    for (int i = 0; i < 20'000 && !found; ++i) {
        dir = at(2.4 * i, 1.4e-3 * std::sqrt(static_cast<double>(i)));
        found = terrain_->elevation(dir, 0) > 5.0;
    }
    for (int i = 0; i < 20'000 && !found; ++i) {
        dir = at(2.4 * i, std::acos(1.0 - 2.0 * i / 20'000.0));
        found = terrain_->elevation(dir, 0) > 5.0;
    }
    if (!found) dir = start;
    DeepCamera camera;
    camera.eye = dir * (terrain_->sea_radius() + std::max(0.0, terrain_->elevation(dir, 0)) + height_m);
    camera.pitch = -0.1;
    return camera;
}

double DeepWorld::height_over_ground(const Vec3& point) const {
    return point.length() - (terrain_->sea_radius() + terrain_->elevation(point.normalized(), 0));
}

std::uint8_t DeepWorld::contents(const Vec3& point) const {
    const std::optional<DeepCellId> id = ball().locate(point);
    return id ? edits_->contents(ball().cell_of(*id)) : static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
}

bool DeepWorld::in_water(const Vec3& point) const {
    return contents(point) == static_cast<std::uint8_t>(terrain::DeepMaterial::Water);
}

bool DeepWorld::solid(const Vec3& point) const {
    const std::uint8_t c = contents(point);
    return c != static_cast<std::uint8_t>(terrain::DeepMaterial::Air) &&
           c != static_cast<std::uint8_t>(terrain::DeepMaterial::Water);
}

bool DeepWorld::needs_picks(const DeepCamera& camera) const {
    if (!last_) return true;
    // Moved by a part of its height, or turned out of the margin.
    const double height = std::max(1.0, std::abs(height_over_ground(camera.eye)));
    const double moved = (camera.eye - last_->eye).length();
    const double turned = angle_between(camera.frame().ahead, last_->frame().ahead);
    return moved > std::max(0.5, 0.05 * height) || turned > 0.5 * (kViewMargin - 1.0) * camera.fovy ||
           camera.fovy != last_->fovy;
}

void DeepWorld::ask_picks(const Ask& ask, bool wait) {
    last_ = ask.camera;
    if (!picker_) {
        apply(pick_chunks(ask));
        return;
    }
    picker_->ask(ask);
    if (wait) picker_->wait_for(ask.number);
}

void DeepWorld::take_picks() {
    if (!picker_) return;
    if (std::optional<Picks> done = picker_->take(applied_)) apply(std::move(*done));
}

void DeepWorld::update(const DeepCamera& camera, double aspect, double pixels_high, const Ready& ready_given,
                       bool force) {
    if (force || needs_picks(camera)) {
        // The first picks, or asked to, waited for before going on.
        ask_picks({camera, aspect, pixels_high, ++asked_}, force || picked_.empty());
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
    std::unordered_set<ChunkKey> missing;
    for (const ChunkKey& key : picked) {
        if (ready(key)) {
            drawn.push_back(key);
        } else {
            missing.insert(key);
        }
    }
    if (missing.empty()) return drawn;
    const std::unordered_set<ChunkKey> drawn_before(before.begin(), before.end());
    std::set<ChunkKey> keep;
    // Up from a chunk, until visit() takes one.
    const auto ancestors = [&](ChunkKey key, auto&& visit) {
        while (key.level < kMaxChunkLevel) {
            key = ball.parent_chunk(key);
            if (visit(key)) return;
        }
    };
    // A coarser chunk drawn over a finer one not ready, drawn before or of
    // the backdrop...
    for (const ChunkKey& m : missing) {
        ancestors(m, [&](const ChunkKey& a) {
            if (!drawn_before.contains(a) && !(backdrop.contains(a) && ready(a))) return false;
            keep.insert(a);
            return true;
        });
    }
    // ...or finer ones under a coarser one.
    for (const ChunkKey& old : before) {
        if (missing.contains(old)) continue;
        ancestors(old, [&](const ChunkKey& a) {
            if (!missing.contains(a)) return false;
            keep.insert(old);
            return true;
        });
    }
    for (const ChunkKey& key : keep) {
        if (ready(key)) drawn.push_back(key);
    }
    return drawn;
}

DeepWorld::Picks DeepWorld::pick_chunks(const Ask& ask) {
    const DeepBall& ball = terrain_->ball();
    const DeepCamera& camera = ask.camera;
    const View view = view_of(camera, ask.aspect, kViewMargin, terrain_->sea_radius() - kOpaqueDepth);
    const LodSettings settings{pixels_per_radian(camera.fovy, ask.pixels_high), options_.pixels, kHysteresis};
    selection_->update(camera.eye, settings, &view);
    Picks picks;
    picks.number = ask.number;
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
    backdrop_selection_->update(camera.eye,
                                {settings.pixels_per_radian, settings.pixels * kBackdropCoarser, kHysteresis}, &all);
    picks.backdrop = nearest_first(ball, camera.eye, backdrop_selection_->chunks());
    return picks;
}

void DeepWorld::apply(Picks picks) {
    applied_ = picks.number;
    picked_ = std::move(picks.picked);
    seen_ = picks.seen;
    in_window_ = picks.in_window;
    backdrop_ = std::move(picks.backdrop);
    backdrop_set_ = std::unordered_set<ChunkKey>(backdrop_.begin(), backdrop_.end());
    std::vector<ChunkKey> wanted = picked_;
    wanted.insert(wanted.end(), backdrop_.begin(), backdrop_.end());
    store_->request(wanted);
}

DeepWorld::Picker::Picker(Work work) : work_(std::move(work)), thread_([this] { run(); }) {}

DeepWorld::Picker::~Picker() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void DeepWorld::Picker::ask(const Ask& ask) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        asked_ = ask;
    }
    wake_.notify_all();
}

void DeepWorld::Picker::wait_for(std::uint64_t number) {
    std::unique_lock<std::mutex> lock(mutex_);
    done_wake_.wait(lock, [&] { return done_ && done_->number == number; });
}

std::optional<DeepWorld::Picks> DeepWorld::Picker::take(std::uint64_t applied) {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::optional<Picks> out;
    if (done_ && done_->number > applied) out = std::move(done_);
    done_.reset();
    return out;
}

void DeepWorld::Picker::run() {
    for (;;) {
        Ask ask;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [&] { return stop_ || asked_; });
            if (stop_) return;
            ask = *asked_;
            asked_.reset();
        }
        Picks picks = work_(ask);
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            done_ = std::move(picks);
        }
        done_wake_.notify_all();
    }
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
        if (edits_->contents(ball.cell_of(*id)) != static_cast<std::uint8_t>(terrain::DeepMaterial::Air)) {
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

}  // namespace sphorex::viewer
