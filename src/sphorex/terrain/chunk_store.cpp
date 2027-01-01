#include "sphorex/terrain/chunk_store.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace sphorex::terrain {

namespace {

std::size_t bytes_of(const ChunkHalo& halo) noexcept {
    std::size_t beyond = halo.beyond.capacity() * sizeof(ChunkHalo::Beyond);
    for (const ChunkHalo::Beyond& b : halo.beyond) beyond += b.contents.capacity();
    return sizeof(ChunkHalo) + halo.above.capacity() + halo.below.capacity() + halo.sides.capacity() +
           halo.sides_above.capacity() + halo.sides_below.capacity() + beyond + halo.steps.capacity() +
           halo.across.capacity() * sizeof(ChunkCell);
}

/// A chunk's packed cells with some of them changed; nothing if they are so
/// already.
std::optional<PackedCells> with_cells(const PackedCells& packed, std::span<const CellChange> changes) {
    if (std::ranges::all_of(changes, [&](const CellChange& c) {
            return packed.at(c.cell.local) == c.contents;
        })) {
        return std::nullopt;
    }
    ChunkCells cells = packed.unpack();
    for (const CellChange& c : changes) cells.set(c.cell.local, c.contents, packed.count);
    return PackedCells::pack(cells, packed.count);
}

/// Columns of a chunk whose ground ChunkMesh::ground_over_m is taken from,
/// at most.
constexpr std::uint32_t kGroundSamples = 16;

/// How far into the queue a chunk is looked for over ground no other worker
/// is at.
constexpr std::size_t kLookAhead = 64;

/// ChunkMesh::ground_over_m: over some of the chunk's columns whose ground
/// has its top within the chunk, under air (not the floor of a water, nor
/// the ice on the sea), how
/// far that top stands over the terrain's elevation there; 0 without any.
double ground_over(const DeepTerrain& terrain, const ChunkGeometry& g, const ChunkCells& cells,
                   const ChunkHalo& halo, const ContentKinds& kinds) {
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::uint32_t layers = g.layers();
    const auto at = [&](std::uint32_t l, std::uint32_t j) { return kinds[cells.at(l * columns + j)]; };
    const std::uint32_t step = std::max(1u, columns / kGroundSamples);
    double over = 0.0;
    int samples = 0;
    for (std::uint32_t j = step / 2; j < columns; j += step) {
        for (std::uint32_t l = layers; l-- > 0;) {
            if (!is_solid(at(l, j))) continue;
            if (cells.at(l * columns + j) == static_cast<std::uint8_t>(DeepMaterial::SeaIce)) break;
            const ContentKind above =
                l + 1 < layers ? at(l + 1, j) : (halo.above.empty() ? ContentKind::Opaque : kinds[halo.above[j]]);
            if (above == ContentKind::Empty) {
                const Vec3 dir = g.columns[j].middle();
                over += g.radii[l + 1] - terrain.sea_radius() - terrain.elevation(dir, g.key.level);
                ++samples;
            }
            break;
        }
    }
    return samples > 0 ? over / samples : 0.0;
}

/// Does it keep the snow off what is under it? The plants let it through.
bool shelters(std::uint8_t contents) noexcept {
    if (contents >= kFirstOwnMaterial) return true;
    const auto m = static_cast<DeepMaterial>(contents);
    return m != DeepMaterial::Air && (m < DeepMaterial::Bark || m == DeepMaterial::Moss ||
                                      is_rock(m) || m == DeepMaterial::Clay || m == DeepMaterial::SeaIce);
}

/// In cells this thick at most (m), the ground under the terrain's own is
/// looked for: the caves, and what is dug into a hill.
constexpr double kShelterCellM = DeepCaves::kCellM;
/// So far under it (m) it is sheltered.
constexpr double kShelterM = 4.0;
/// Columns next to each other (some 3 m across in all, by the order of their
/// paths) that take the terrain's elevation from the middle of one of
/// them: it is most of the cost over bare rock.
constexpr std::uint32_t kShelterBlock = 16;

}  // namespace

std::vector<std::int32_t> sheltered_layers(const DeepTerrain& terrain, const ChunkGeometry& g, const ChunkCells& cells,
                                           const ChunkHalo& halo) {
    constexpr std::int32_t kAll = std::numeric_limits<std::int32_t>::max();
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const auto layers = static_cast<std::int32_t>(g.layers());
    const bool fine = g.radii[1] - g.radii[0] <= kShelterCellM;
    std::vector<std::int32_t> out(columns, kAll);
    std::uint32_t block = std::numeric_limits<std::uint32_t>::max();  // whose elevation is `elevation`
    double elevation = 0.0;
    for (std::uint32_t j = 0; j < columns; ++j) {
        if (!halo.above.empty() && shelters(halo.above[j])) continue;
        std::int32_t top = layers - 1;
        while (top >= 0 && !shelters(cells.at(static_cast<std::uint32_t>(top) * columns + j))) --top;
        const std::uint8_t ground = top >= 0             ? cells.at(static_cast<std::uint32_t>(top) * columns + j)
                                    : halo.below.empty() ? std::uint8_t{0}
                                                         : halo.below[j];
        const auto material = static_cast<DeepMaterial>(ground);
        if (fine && (is_rock(material) || material == DeepMaterial::Soil)) {
            if (j / kShelterBlock != block) {
                block = j / kShelterBlock;
                const SphericalQuad& column = g.columns[std::min(block * kShelterBlock + kShelterBlock / 2, columns - 1)];
                elevation = terrain.elevation(column.middle(), g.key.level);
            }
            const double height = g.radii[static_cast<std::size_t>(top + 1)] - terrain.sea_radius();
            if (height < elevation - kShelterM) continue;
        }
        out[j] = top;
    }
    return out;
}

std::size_t ChunkStore::Entry::bytes() const noexcept {
    return (cells ? cells->bytes() : 0) + (mesh ? mesh->bytes() : 0) + (halo ? bytes_of(*halo) : 0);
}

ChunkStore::ChunkStore(const DeepTerrain& terrain, DeepEdits* edits, const ChunkStoreConfig& config)
    : terrain_(terrain), edits_(edits), config_(config) {
    if (edits_ != nullptr && &edits_->terrain() != &terrain_) {
        throw std::invalid_argument("ChunkStore: the edits are of another terrain");
    }
    pool_ = config_.pool;
    if (pool_ == nullptr) {
        own_pool_ = std::make_unique<WorkPool>(
            WorkPoolConfig{.threads = config_.threads, .background = config_.background});
        pool_ = own_pool_.get();
    }
    source_ = pool_->add(config_.priority, [this] { return work(); });
}

ChunkStore::~ChunkStore() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    pool_->remove(source_);  // once the jobs under way are done
}

void ChunkStore::request(std::span<const ChunkKey> keys) {
    const DeepBall& ball = terrain_.ball();
    for (const ChunkKey& key : keys) {
        if (!ball.is_chunk(key)) throw std::invalid_argument("ChunkStore::request: not a chunk of the ball");
    }
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        wanted_.assign(keys.begin(), keys.end());
        // The first wanted ends up the most recently used.
        for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
            const auto found = held_.find(*it);
            if (found != held_.end()) uses_.splice(uses_.begin(), uses_, found->second.use);
        }
        queue_wanted();
    }
    pool_->wake();
    idle_.notify_all();
}

void ChunkStore::make_again(std::span<const ChunkKey> keys) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        const std::unordered_set<ChunkKey> wanted(wanted_.begin(), wanted_.end());
        const std::unordered_set<ChunkKey> queued(queue_.begin() + static_cast<std::ptrdiff_t>(next_), queue_.end());
        for (const ChunkKey& key : keys) {
            if (wanted.contains(key) && !queued.contains(key) && !up_to_date(key) && !working_.contains(key)) {
                queue_.push_back(key);
            }
        }
    }
    pool_->wake();
    idle_.notify_all();
}

bool ChunkStore::up_to_date(const ChunkKey& key) const {
    const auto found = held_.find(key);
    return found != held_.end() && found->second.ice == ice_ && (found->second.cover == cover_ || int{key.level} > terrain_.coarsest_piece_level());
}

void ChunkStore::queue_wanted() {
    queue_.clear();
    next_ = 0;
    for (const ChunkKey& key : wanted_) {
        if (!up_to_date(key) && !working_.contains(key)) queue_.push_back(key);
    }
}

void ChunkStore::renew() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        ++cover_;
        renew_held();
    }
    pool_->wake();
    idle_.notify_all();
}

void ChunkStore::renew_ice() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        ++ice_;
        for (auto& [key, entry] : held_) {
            if (entry.ice + 1 == ice_ && !entry.freezes && !terrain_.may_freeze(key)) entry.ice = ice_;
        }
        renew_held();
    }
    pool_->wake();
    idle_.notify_all();
}

void ChunkStore::renew_held() {
    const std::unordered_set<ChunkKey> wanted(wanted_.begin(), wanted_.end());
    for (auto it = held_.begin(); it != held_.end();) {
        if (up_to_date(it->first) || wanted.contains(it->first)) {
            ++it;
            continue;
        }
        bytes_ -= it->second.bytes();
        uses_.erase(it->second.use);
        it = held_.erase(it);
    }
    queue_wanted();
}

ChunkStore::Cells ChunkStore::find(const ChunkKey& key) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto found = held_.find(key);
    if (found == held_.end()) return nullptr;
    return std::make_shared<const ChunkCells>(found->second.cells->unpack());
}

std::optional<std::uint8_t> ChunkStore::find_cell(const ChunkCell& cell) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto found = held_.find(cell.key);
    if (found == held_.end() || cell.local >= found->second.cells->count) return std::nullopt;
    return found->second.cells->at(cell.local);
}

std::shared_ptr<const ChunkMesh> ChunkStore::find_mesh(const ChunkKey& key) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto found = held_.find(key);
    return found == held_.end() ? nullptr : found->second.mesh;
}

std::vector<std::shared_ptr<const ChunkMesh>> ChunkStore::find_meshes(std::span<const ChunkKey> keys) const {
    std::vector<std::shared_ptr<const ChunkMesh>> out;
    out.reserve(keys.size());
    const std::lock_guard<std::mutex> lock(mutex_);
    for (const ChunkKey& key : keys) {
        const auto found = held_.find(key);
        out.push_back(found == held_.end() ? nullptr : found->second.mesh);
    }
    return out;
}

std::vector<ChunkKey> ChunkStore::take_ready() {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ChunkKey> out = std::move(ready_);
    ready_.clear();
    in_ready_.clear();
    return out;
}

void ChunkStore::mark_ready(const ChunkKey& key) {
    if (in_ready_.insert(key).second) ready_.push_back(key);
}

void ChunkStore::keep(const ChunkKey& key, Packed cells, std::shared_ptr<const ChunkMesh> mesh,
                      std::shared_ptr<const ChunkHalo> halo) {
    auto found = held_.find(key);
    if (found == held_.end()) {
        if (!cells) return;  // meshed again, but dropped meanwhile
        uses_.push_front(key);
        found = held_.emplace(key, Entry{nullptr, nullptr, nullptr, uses_.begin(), cover_, ice_, false}).first;
    } else if (halo) {
        // Made again: as recent as a new one, or it would be dropped before
        // who draws it takes it.
        uses_.splice(uses_.begin(), uses_, found->second.use);
    }
    Entry& entry = found->second;
    bytes_ -= entry.bytes();
    if (cells) entry.cells = std::move(cells);
    if (mesh) entry.mesh = std::move(mesh);
    if (halo) entry.halo = std::move(halo);
    bytes_ += entry.bytes();
    drop_excess();
}

void ChunkStore::schedule_remesh(const ChunkKey& key) {
    if (stale_.insert(key).second) remesh_.push_back(key);
}

void ChunkStore::queue_changed(const ChunkKey& key) {
    const auto next = queue_.begin() + static_cast<std::ptrdiff_t>(next_);
    if (held_.contains(key) || working_.contains(key) || std::ranges::find(wanted_, key) == wanted_.end() ||
        std::find(next, queue_.end(), key) != queue_.end()) {
        return;
    }
    queue_.insert(next, key);
}

void ChunkStore::drop_excess() {
    // The most recently wanted stays, even if it is too large alone.
    while (bytes_ > config_.capacity_bytes && uses_.size() > 1) {
        const ChunkKey key = uses_.back();
        uses_.pop_back();
        const auto found = held_.find(key);
        bytes_ -= found->second.bytes();
        held_.erase(found);
    }
}

bool ChunkStore::work() {
    const DeepBall& ball = terrain_.ball();
    std::optional<Job> job = next_job();
    if (!job) return false;
    const auto started = std::chrono::steady_clock::now();
    const ChunkGeometry geometry = ball.geometry(job->key);
    std::shared_ptr<ChunkCells> fresh = generate(geometry, *job);
    const Edited edited = apply_edits(*job, geometry, fresh.get());
    std::shared_ptr<const ChunkMesh> mesh;
    if (config_.meshes && (fresh || edited.cells)) {
        ChunkCells unpacked;
        if (!fresh) unpacked = edited.cells->unpack();
        const ChunkCells& cells = fresh ? *fresh : unpacked;
        const std::vector<std::int32_t> under = sheltered_layers(terrain_, geometry, cells, edited.halo);
        ChunkMeshOptions options = config_.mesh_options;
        options.sheltered = under;
        ChunkMesh made = build_chunk_mesh(geometry, cells, edited.halo, config_.kinds, options);
        if (!made.opaque.empty()) {
            made.ground_over_m = ground_over(terrain_, geometry, cells, edited.halo, config_.kinds);
        }
        mesh = std::make_shared<const ChunkMesh>(std::move(made));
    }
    // Packed before the store is locked: the other workers and the
    // frames wait less for it.
    Packed packed;
    if (fresh) packed = std::make_shared<const PackedCells>(PackedCells::pack(*fresh, ball.cell_count(job->key)));
    finish(*job, std::move(fresh), std::move(packed), std::move(mesh), edited.version);
    const auto took = std::chrono::steady_clock::now() - started;
    work_ns_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(took).count());
    ++jobs_done_;
    // A mesh to make again may have waited for this chunk.
    pool_->wake();
    idle_.notify_all();
    return true;
}

ChunkStore::Work ChunkStore::work_done() const {
    return {jobs_done_.load(), 1e-9 * static_cast<double>(work_ns_.load())};
}

std::optional<ChunkStore::Job> ChunkStore::next_job() {
    const std::lock_guard<std::mutex> lock(mutex_);
    Job job;
    for (;;) {
        if (stop_) return std::nullopt;
        // A mesh made again first, unless it is being made already.
        const auto stale =
            std::find_if(remesh_.begin(), remesh_.end(), [&](const ChunkKey& k) { return !working_.contains(k); });
        if (stale != remesh_.end()) {
            job.key = *stale;
            remesh_.erase(stale);
            stale_.erase(job.key);
            const auto found = held_.find(job.key);
            if (found == held_.end() || !found->second.halo) {
                queue_changed(job.key);
                idle_.notify_all();
                continue;
            }
            job.terrain_halo = found->second.halo;
            job.again = true;
            break;
        }
        const std::optional<ChunkKey> queued = next_queued();
        if (!queued) return std::nullopt;
        job.key = *queued;
        break;
    }
    job.cover = cover_;
    job.ice = ice_;
    working_.insert(job.key);
    return job;
}

std::optional<ChunkKey> ChunkStore::next_queued() {
    const auto done = [&](const ChunkKey& key) { return up_to_date(key) || working_.contains(key); };
    while (next_ < queue_.size() && done(queue_[next_])) ++next_;
    if (next_ == queue_.size()) return std::nullopt;
    // The chunks of a stack share the ground under them and what stands on
    // it, most of the work, which the first makes: the next ones would only
    // wait for it.
    const auto over_same_ground = [](const ChunkKey& a, ChunkKey b) {
        b.group = a.group;
        return a == b;
    };
    const std::size_t end = std::min(queue_.size(), next_ + kLookAhead);
    std::size_t at = next_;
    for (std::size_t i = next_; i < end; ++i) {
        if (std::ranges::any_of(working_, [&](const ChunkKey& key) { return over_same_ground(queue_[i], key); })) continue;
        at = i;  // not being worked on; held, seldom
        if (!up_to_date(queue_[i])) break;
        at = next_;
    }
    const ChunkKey key = queue_[at];
    // Out of its place, those passed over in their order.
    const auto first = queue_.begin() + static_cast<std::ptrdiff_t>(next_);
    std::rotate(first, queue_.begin() + static_cast<std::ptrdiff_t>(at), queue_.begin() + static_cast<std::ptrdiff_t>(at) + 1);
    ++next_;
    return key;
}

std::shared_ptr<ChunkCells> ChunkStore::generate(const ChunkGeometry& geometry, Job& job) const {
    if (job.again) return nullptr;
    job.freezes = terrain_.may_freeze(job.key);
    if (!config_.meshes) return std::make_shared<ChunkCells>(terrain_.generate(geometry));
    auto halo = std::make_shared<ChunkHalo>();
    auto fresh = std::make_shared<ChunkCells>(terrain_.generate(geometry, *halo));
    job.terrain_halo = std::move(halo);
    return fresh;
}

ChunkStore::Edited ChunkStore::apply_edits(const Job& job, const ChunkGeometry& geometry, ChunkCells* fresh) {
    // The halo is the job's own or one held, which nothing changes: copied
    // before the store is locked. Those that set() has changed by then go in;
    // for the others, it changes the version or the chunk held after.
    Edited out;
    if (job.terrain_halo) out.halo = *job.terrain_halo;
    const std::lock_guard<std::mutex> lock(mutex_);
    out.version = version_;
    if (edits_ != nullptr && fresh != nullptr) edits_->apply(*fresh);
    if (job.terrain_halo && edits_ != nullptr) edits_->apply(out.halo, geometry);
    if (job.again) {
        const auto found = held_.find(job.key);
        if (found != held_.end()) out.cells = found->second.cells;
    }
    return out;
}

void ChunkStore::finish(const Job& job, std::shared_ptr<ChunkCells> fresh, Packed packed,
                        std::shared_ptr<const ChunkMesh> mesh, std::uint64_t version) {
    const std::lock_guard<std::mutex> lock(mutex_);
    working_.erase(job.key);
    if (version != version_) {
        // Edited meanwhile: the cells again (packed again, seldom), and the
        // mesh after.
        if (edits_ != nullptr && fresh) {
            edits_->apply(*fresh);
            packed = std::make_shared<const PackedCells>(PackedCells::pack(*fresh, terrain_.ball().cell_count(job.key)));
        }
        if (config_.meshes) schedule_remesh(job.key);
    }
    if (fresh || held_.contains(job.key)) {
        keep(job.key, std::move(packed), std::move(mesh), job.again ? nullptr : job.terrain_halo);
        const auto found = held_.find(job.key);
        if (!job.again && found != held_.end()) {
            found->second.cover = job.cover;
            found->second.ice = job.ice;
            found->second.freezes = job.freezes;
        }
        mark_ready(job.key);
    } else {
        queue_changed(job.key);  // dropped while it was meshed again
    }
    // What stands on it changed meanwhile: once more.
    if (!job.again && (job.ice != ice_ || (job.cover != cover_ && int{job.key.level} <= terrain_.coarsest_piece_level()))) {
        queue_wanted();
    }
}

std::vector<CellChange> ChunkStore::set(const DeepCellId& id, std::uint8_t contents) {
    const CellEdit edit{id, contents};
    return set({&edit, 1});
}

std::vector<CellChange> ChunkStore::set(std::span<const CellEdit> edits) {
    if (edits_ == nullptr) throw std::logic_error("ChunkStore::set: the store has no edits");
    const DeepBall& ball = terrain_.ball();
    // One at a time, for the chunks to change in the order the edits do; but
    // what takes long with the store open: the frames go on meanwhile. A chunk
    // made meanwhile has some of the edits or none, and is put right below, if
    // it is held by then, or by finish().
    const std::lock_guard<std::mutex> setting(setting_);
    std::vector<CellChange> changes = edits_->set(edits);
    if (changes.empty()) return changes;
    // By chunks, in the order they are first changed: the finest first.
    std::vector<ChunkKey> touched;
    std::unordered_map<ChunkKey, std::vector<CellChange>> by_chunk;
    for (const CellChange& change : changes) {
        const auto [found, first] = by_chunk.try_emplace(change.cell.key);
        found->second.push_back(change);
        if (first) touched.push_back(change.cell.key);
    }
    const std::size_t own = touched.size();
    if (config_.meshes) {
        // The halos of the chunks it touches hold the cells on its edge, and
        // the occlusion of their faces goes by them.
        std::unordered_set<ChunkKey> all(touched.begin(), touched.end());
        for (const CellChange& change : changes) {
            for (const ChunkKey& next : chunks_touching(ball, change.cell)) {
                if (all.insert(next).second) touched.push_back(next);
            }
        }
    }
    /// A chunk held, and with the changes (null: it had them).
    struct Changed {
        Packed before, after;
    };
    std::vector<Changed> chunks(own);
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        for (std::size_t i = 0; i < own; ++i) {
            if (const auto found = held_.find(touched[i]); found != held_.end()) chunks[i].before = found->second.cells;
        }
    }
    const auto change = [&](std::size_t i, Packed held) {
        std::optional<PackedCells> cells = with_cells(*held, by_chunk.at(touched[i]));
        chunks[i] = {std::move(held), cells ? std::make_shared<const PackedCells>(std::move(*cells)) : nullptr};
    };
    for (std::size_t i = 0; i < own; ++i) {
        if (chunks[i].before) change(i, chunks[i].before);
    }
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        ++version_;
        for (std::size_t i = 0; i < own; ++i) {
            const auto found = held_.find(touched[i]);
            if (found == held_.end()) continue;
            if (found->second.cells != chunks[i].before) change(i, found->second.cells);  // made meanwhile, seldom
            if (!chunks[i].after) continue;
            keep(touched[i], std::move(chunks[i].after), nullptr, nullptr);
            if (!config_.meshes) mark_ready(touched[i]);
        }
        if (config_.meshes) {
            for (const ChunkKey& key : touched) {
                if (held_.contains(key)) schedule_remesh(key);
            }
        }
        for (const ChunkKey& key : touched) queue_changed(key);
    }
    pool_->wake();
    return changes;
}

std::size_t ChunkStore::pending() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return pending_locked();
}

std::size_t ChunkStore::pending_locked() const {
    std::size_t count = working_.size() + remesh_.size();
    for (std::size_t i = next_; i < queue_.size(); ++i) {
        if (!up_to_date(queue_[i]) && !working_.contains(queue_[i])) ++count;
    }
    return count;
}

void ChunkStore::wait_idle() const {
    std::unique_lock<std::mutex> lock(mutex_);
    idle_.wait(lock, [this] { return pending_locked() == 0; });
}

std::size_t ChunkStore::held() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return held_.size();
}

std::size_t ChunkStore::held_bytes() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return bytes_;
}

}  // namespace sphorex::terrain
