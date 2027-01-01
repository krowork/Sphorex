#include "scene/deep_changes.hpp"

#include "scene/deep_camera.hpp"

#include <algorithm>
#include <chrono>
#include <ranges>
#include <span>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace sphorex::viewer {

namespace {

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

}  // namespace

std::uint8_t contents_of(const terrain::ChunkStore& store, const terrain::DeepEdits& edits, const ChunkCell& cell) {
    const std::optional<std::uint8_t> held = store.find_cell(cell);
    return held ? *held : edits.contents(cell);
}

/// What falls, the water that runs and the edits, as they are worked out: on
/// whichever thread, but one at a time. It knows of no other.
class DeepChanges::Simulation {
public:
    Simulation(const terrain::DeepTerrain& terrain, terrain::DeepEdits& edits, terrain::ChunkStore& store);

    /// DeepChanges' own, themselves.
    std::size_t explode(const Vec3& place, double tnt_kg);
    std::size_t fill(const Vec3& centre, double radius, std::uint8_t contents);
    bool put(const DeepCellId& id, std::uint8_t contents);
    bool flow(double seconds);
    Fallen fall(double seconds, const std::optional<Vec3>& watcher);

    [[nodiscard]] bool still() const noexcept { return flow_.still(); }
    [[nodiscard]] bool fed(const DeepCellId& cell) const { return flow_.fed(cell); }
    /// settled(), for who goes on with it.
    [[nodiscard]] bool rests() const noexcept { return fall_.still() && writing_.empty() && opened_.empty(); }
    [[nodiscard]] bool only_falls() const noexcept { return fall_.searched() && writing_.empty() && opened_.empty(); }
    /// Is all that fall_ gave to be written in the world?
    [[nodiscard]] bool written() const noexcept { return writing_.empty(); }
    /// What falls, as it is drawn by now.
    [[nodiscard]] FallingCells& falling() noexcept { return falling_; }

private:
    void write_later(std::span<const terrain::CellEdit> edits);
    /// Writes what fall_ gave to be, for this long at least (s; all if none).
    void write_fallen(std::optional<double> seconds);
    /// Those that the search let loose since know_pieces(), to leaving_.
    void find_let_loose();
    void know_pieces();
    [[nodiscard]] std::uint8_t read_for_fall(const DeepCellId& id);
    void open_left();
    /// Looks for what is loose for so long (s).
    void search_for(double seconds);

    const terrain::DeepTerrain& terrain_;
    terrain::DeepEdits& edits_;
    terrain::ChunkStore& store_;
    terrain::WaterFlow flow_;
    double flow_due_ = 0.0;  ///< cells it may fill, of a part of one
    terrain::CellFall fall_;
    std::vector<terrain::CellEdit> writing_;  ///< from written_ on
    std::size_t written_ = 0;
    static constexpr std::size_t kWriteCells = 48;
    std::size_t write_cells_ = kWriteCells;  ///< written at a time now
    /// A piece let loose, and how many of writing_ are to be written for its
    /// cells to be gone from where it was. One of very many falls meanwhile, from
    /// the top down.
    struct Leaving {
        std::uint64_t number = 0;
        std::size_t until = 0;
    };
    std::vector<Leaving> leaving_;
    std::uint64_t last_piece_ = 0;  ///< the last number known of fall_'s
    /// What fall_ reads of the chunks that the store does not hold: the terrain
    /// alone, which the edits are looked for over.
    struct ReadChunk {
        std::size_t read = 0;  ///< cells of it, one by one
        std::optional<ChunkCells> cells;
    };
    std::unordered_map<ChunkKey, ReadChunk> read_chunks_;
    double searching_s_ = 0.0;  ///< how long fall_ has been looking for what is loose
    std::vector<DeepCellId> left_;  ///< the cells it left, until they are written
    /// And then, until the water beside them is looked for, to run in.
    std::vector<DeepCellId> opened_;
    std::size_t stopped_ = 0;       ///< Fallen::stopped, once they are written
    FallingCells falling_;
};

DeepChanges::Simulation::Simulation(const terrain::DeepTerrain& terrain, terrain::DeepEdits& edits,
                                    terrain::ChunkStore& store)
    : terrain_(terrain), edits_(edits), store_(store),
      flow_(
          terrain.ball(),
          [this](const DeepCellId& id) {
              const ChunkCell cell = terrain_.ball().cell_of(id);
              return terrain::WaterFlow::Cell{contents_of(store_, edits_, cell), !edits_.edit(id)};
          },
          [this](const DeepCellId& id, std::uint8_t contents) { store_.set(id, contents); }),
      fall_(
          terrain.ball(), [this](const DeepCellId& id) { return read_for_fall(id); },
          [this](std::span<const terrain::CellEdit> edits_given) { write_later(edits_given); }) {}

std::uint8_t DeepChanges::Simulation::read_for_fall(const DeepCellId& id) {
    const ChunkCell cell = terrain_.ball().cell_of(id);
    if (const std::optional<std::uint8_t> held = store_.find_cell(cell)) return *held;
    ReadChunk& chunk = read_chunks_[cell.key];
    if (!chunk.cells) {
        if (++chunk.read < kReadAlone) return edits_.contents(cell);
        chunk.cells = terrain_.generate(terrain_.ball().geometry(cell.key));
    }
    return edits_.edit(id).value_or(chunk.cells->at(cell.local));
}

std::size_t DeepChanges::Simulation::explode(const Vec3& place, double tnt_kg) {
    write_fallen(std::nullopt);
    const std::vector<DeepCellId> cells = fall_.crater(place, tnt_kg);
    const std::vector<terrain::FallingPiece::Part> held = fall_.held_in(cells);
    std::vector<terrain::CellEdit> edits;
    for (const DeepCellId& id : cells) edits.push_back({.id = id, .contents = kAir});
    store_.set(edits);
    flow_.opened(cells);
    fall_.exploded(place, tnt_kg, held);
    return cells.size();
}

std::size_t DeepChanges::Simulation::fill(const Vec3& centre, double radius, std::uint8_t contents) {
    write_fallen(std::nullopt);  // or it would undo this
    const DeepBall& ball = terrain_.ball();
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
    for (const terrain::CellChange& change : store_.set(edits)) {
        if (change.cell.key.level == 0) changed.push_back(ball.first_cell(change.cell));
    }
    if (contents == kAir) flow_.opened(changed);
    if (contents == kWater) flow_.poured(changed);
    fall_.edited(changed);
    return changed.size();
}

bool DeepChanges::Simulation::put(const DeepCellId& id, std::uint8_t contents) {
    write_fallen(std::nullopt);
    if (store_.set(id, contents).empty()) return false;
    if (contents == kWater) {
        flow_.poured({&id, 1});
    } else {
        flow_.opened({&id, 1});
    }
    fall_.edited({&id, 1});
    return true;
}

bool DeepChanges::Simulation::flow(double seconds) {
    if (flow_.still()) {
        flow_due_ = 0.0;
        return false;
    }
    flow_due_ = std::min(flow_due_ + seconds * (kFlowCells + kFlowOfWaiting * static_cast<double>(flow_.waiting())),
                         kMostFlowCells);
    const auto most = static_cast<std::size_t>(flow_due_);
    flow_due_ -= static_cast<double>(most);
    return most > 0 && flow_.step(most) > 0;
}

void DeepChanges::Simulation::write_later(std::span<const terrain::CellEdit> edits) {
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
        if (band.first != id.depth) band = {id.depth, terrain_.ball().band(id.depth).first};
        return std::tuple{id.depth, id.base, id.path >> kChunkColumnDepth, (id.shell - band.second) / kChunkLayers};
    };
    std::optional<decltype(of(edits.front().id))> last;
    for (const terrain::CellEdit& edit : edits) {
        const auto its = of(edit.id);
        if (last != its) in = &chunks[terrain_.ball().chunk_of(edit.id, 0)];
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

void DeepChanges::Simulation::write_fallen(std::optional<double> seconds) {
    const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double began = now();
    for (double at = began; written_ < writing_.size();) {
        const std::size_t count = std::min(write_cells_, writing_.size() - written_);
        store_.set(std::span(writing_).subspan(written_, count));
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
    leaving_.clear();
    write_cells_ = kWriteCells;
    opened_.insert(opened_.end(), left_.begin(), left_.end());
    left_.clear();
}

void DeepChanges::Simulation::open_left() {
    const auto began = std::chrono::steady_clock::now();
    while (!opened_.empty()) {
        const std::size_t count = std::min(kOpenCells, opened_.size());
        flow_.opened(std::span(opened_).last(count));
        opened_.resize(opened_.size() - count);
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() >= kOpenS) return;
    }
}

void DeepChanges::Simulation::search_for(double seconds) {
    const auto began = std::chrono::steady_clock::now();
    // Until there is anything more to write.
    const std::size_t writing = writing_.size();
    while (writing_.size() == writing && !fall_.searched() &&
           std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() < seconds) {
        const std::vector<DeepCellId> left = fall_.search(kSearchCells);
        left_.insert(left_.end(), left.begin(), left.end());
    }
}

void DeepChanges::Simulation::find_let_loose() {
    for (const terrain::FallingPiece& piece : fall_.falling()) {
        if (piece.number <= last_piece_) continue;
        if (!piece.flight && piece.parts.size() <= kManyWritten) leaving_.push_back({piece.number, writing_.size()});
    }
    know_pieces();
}

void DeepChanges::Simulation::know_pieces() {
    for (const terrain::FallingPiece& piece : fall_.falling()) last_piece_ = std::max(last_piece_, piece.number);
}

DeepChanges::Fallen DeepChanges::Simulation::fall(double seconds, const std::optional<Vec3>& watcher) {
    if (watcher) fall_.keep_from(watcher);
    open_left();
    const bool wrote = !writing_.empty();
    if (wrote) write_fallen(writing_.size() > kManyWritten ? kMoreWriteS : kWriteS);
    Fallen told;
    if (writing_.empty()) {
        // Or those written at once meanwhile, for an edit (write_fallen()).
        told.changed = wrote || stopped_ > 0;
        told.stopped = std::exchange(stopped_, 0);
        if (rests() || read_chunks_.size() > kMostReadChunks) read_chunks_.clear();
    }
    searching_s_ = fall_.searched() ? 0.0 : searching_s_ + seconds;
    search_for(searching_s_ > kLongSearchS ? kMoreSearchS : kSearchS);
    find_let_loose();
    // The cells given to be written are as if they were already for what falls.
    // Only what was let loose just now waits, for its own to be gone from where it
    // was, or to be seen twice; or, of very many, for its meshes to be made.
    std::erase_if(leaving_, [&](const Leaving& its) { return its.until <= written_; });
    std::vector<std::uint64_t> waiting = falling_.making();
    for (const Leaving& its : leaving_) waiting.push_back(its.number);
    const std::vector<terrain::FallingPiece> stopped =
        seconds > 0.0 ? fall_.step(seconds, writing_.empty(), waiting) : std::vector<terrain::FallingPiece>{};
    know_pieces();
    for (const terrain::FallingPiece& piece : stopped) stopped_ += piece.parts.size();
    falling_.advance(terrain_.ball(), fall_.falling(), stopped, seconds, writing_.empty(), waiting);
    return told;
}

DeepChanges::DeepChanges(const terrain::DeepTerrain& terrain, terrain::DeepEdits& edits, terrain::ChunkStore& store)
    : terrain_(terrain), edits_(edits), store_(store),
      simulation_(std::make_unique<Simulation>(terrain, edits, store)) {}

DeepChanges::~DeepChanges() = default;

bool DeepChanges::exploding() const noexcept { return blasting_ || std::ranges::any_of(jobs_, &Job::blast); }

bool DeepChanges::still() const noexcept { return !working() && simulation_->still(); }

bool DeepChanges::fed(const DeepCellId& cell) const { return simulation_->fed(cell); }

bool DeepChanges::settled() const noexcept { return !working() && simulation_->rests(); }

bool DeepChanges::only_falls() const noexcept { return !working() && simulation_->only_falls(); }

std::size_t DeepChanges::explode(const Vec3& place, double tnt_kg) {
    finish_work();
    return simulation_->explode(place, tnt_kg);
}

void DeepChanges::explode_meanwhile(const Vec3& place, double tnt_kg) {
    ask({.run = [this, place, tnt_kg] { return simulation_->explode(place, tnt_kg) > 0; }, .blast = true});
}

void DeepChanges::ask(Job job) {
    jobs_.push_back(std::move(job));
    (void)go_on_working();
}

bool DeepChanges::go_on_working() {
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

void DeepChanges::finish_work() {
    while (go_on_working()) work_.wait();
}

std::size_t DeepChanges::fill(const Vec3& centre, double radius, std::uint8_t contents) {
    finish_work();
    return simulation_->fill(centre, radius, contents);
}

bool DeepChanges::fill_meanwhile(const Vec3& centre, double radius, std::uint8_t contents) {
    // Of fine cells it is long to find them, whatever goes on.
    ask({.run = [=, this] { return simulation_->fill(centre, radius, contents) > 0; }, .puts = contents != kAir});
    return true;
}

bool DeepChanges::put(const DeepCellId& id, std::uint8_t contents) {
    finish_work();
    return simulation_->put(id, contents);
}

bool DeepChanges::put_meanwhile(const DeepCellId& id, std::uint8_t contents) {
    if (!go_on_working() && simulation_->written()) return simulation_->put(id, contents);
    // But by what was asked for before it, which may be of the same cell.
    if (jobs_.empty() && !on_job_ && contents_of(store_, edits_, terrain_.ball().cell_of(id)) == contents) return false;
    ask({.run = [=, this] { return simulation_->put(id, contents); }, .puts = contents != kAir});
    return true;
}

bool DeepChanges::flow(double seconds) {
    finish_work();
    return simulation_->flow(seconds);
}

DeepChanges::Fallen DeepChanges::fall(double seconds, const std::optional<Vec3>& watcher) {
    finish_work();
    simulation_->falling().show_on_grid(on_grid_);
    const Fallen now = simulation_->fall(seconds, watcher);
    falling_seen_.show(simulation_->falling().looks());
    const Fallen before = std::exchange(untold_, {});
    return {.changed = before.changed || now.changed, .stopped = before.stopped + now.stopped, .put = before.put};
}

DeepChanges::Fallen DeepChanges::fall_meanwhile(double seconds, const std::optional<Vec3>& watcher) {
    due_s_ = std::min(due_s_ + seconds, kMostDueS);
    bool goes_on = go_on_working();
    if (!goes_on) {
        const bool calm = simulation_->rests() && simulation_->still();
        goes_on = !calm || !calm_ || !simulation_->falling().empty();
        if (goes_on) {
            calm_ = calm;
            working_s_ = std::exchange(due_s_, 0.0);
            work_ = std::async(std::launch::async, [this, watcher, step = working_s_, on_grid = on_grid_] {
                simulation_->falling().show_on_grid(on_grid);
                Done done;
                done.seconds = step;
                const bool ran = simulation_->flow(step);
                done.fallen = simulation_->fall(step, watcher);
                done.fallen.changed = done.fallen.changed || ran;
                done.looks = simulation_->falling().looks();
                return done;
            });
        }
    }
    // What falls waits for an explosion, and nothing for what rests.
    if (!goes_on || blasting_) due_s_ = 0.0;
    falling_seen_.advance(seconds, goes_on ? std::optional(working_s_ + due_s_) : std::nullopt);
    return std::exchange(untold_, {});
}

void DeepChanges::settle() {
    finish_work();
    while (!settled()) (void)fall(1.0);
    simulation_->falling().clear();
    falling_seen_.show({});
}

}  // namespace sphorex::viewer
