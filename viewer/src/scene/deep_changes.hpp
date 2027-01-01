// Sphorex Viewer — what changes a planet of cells of a metre (DeepWorld): the
// cells dug and put, the explosions, what then falls with nothing to hold it up
// and the water that runs in, worked out on another thread while the frames go
// on. Free of any windowing dependency.
#pragma once

#include "scene/falling_cells.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <vector>

namespace sphorex::viewer {

/// What a cell holds: as the store has it, if it holds its chunk, else as the
/// edits and their terrain do. For any thread.
[[nodiscard]] std::uint8_t contents_of(const terrain::ChunkStore& store, const terrain::DeepEdits& edits,
                                       const ChunkCell& cell);

/// The edits of a world, and what comes of them. All is asked from one thread,
/// that of the frames. What ends in `_meanwhile` goes on on another, one thing
/// after another; the rest waits for that, and is done at once.
class DeepChanges {
public:
    /// Of the cells of a store, with its edits and their terrain: they must
    /// outlive it.
    DeepChanges(const terrain::DeepTerrain& terrain, terrain::DeepEdits& edits, terrain::ChunkStore& store);
    /// Waits for what goes on; what is asked for and not begun is not done.
    ~DeepChanges();
    DeepChanges(const DeepChanges&) = delete;
    DeepChanges& operator=(const DeepChanges&) = delete;

    /// Sets the cells within a ball (m) to some contents. Returns how many
    /// changed. Water runs into what it opens, and out of what it pours
    /// (flow()), as with put().
    std::size_t fill(const Vec3& centre, double radius, std::uint8_t contents);
    /// So many kilograms of TNT go off at a place: they take the cells of a
    /// crater away, and fall() has what they push over or leave loose fall.
    /// Returns how many cells they took.
    std::size_t explode(const Vec3& place, double tnt_kg);
    /// explode() on another thread, for the frames to go on meanwhile: in fine
    /// cells it takes some tenths of a second. One after another, in order;
    /// fall_meanwhile() has each begin, and tells when its crater is in the
    /// world (Fallen::changed). Until then what falls and the water that runs
    /// stay where they are, and all that edits the world waits for those asked for.
    void explode_meanwhile(const Vec3& place, double tnt_kg);
    /// Whether any of those is not in the world yet.
    [[nodiscard]] bool exploding() const noexcept;
    /// Sets what a cell holds. True if it changed.
    bool put(const DeepCellId& cell, std::uint8_t contents);
    /// put() and fill(), for no frame to wait for them: with anything being
    /// worked out or written (fall_meanwhile()) they wait for it on that
    /// thread, in order with the explosions, and are told of once in the world
    /// (Fallen::changed, and Fallen::put). Else one cell is put at once.
    /// False if it is known by now that they change nothing.
    bool put_meanwhile(const DeepCellId& cell, std::uint8_t contents);
    bool fill_meanwhile(const Vec3& centre, double radius, std::uint8_t contents);

    /// Has the water that the edits let loose go on for some seconds (0 or
    /// more), a part of it at a time so that it is seen to run. True if it
    /// changed any cell.
    bool flow(double seconds);
    /// Whether no water is on its way.
    [[nodiscard]] bool still() const noexcept;
    /// terrain::WaterFlow::fed(). It only reads the world: also while anything
    /// goes on.
    [[nodiscard]] bool fed(const DeepCellId& cell) const;

    /// What fall() did.
    struct Fallen {
        bool changed = false;     ///< any cell, all of them in the world by now
        std::size_t stopped = 0;  ///< cells of the pieces that stopped
        bool put = false;         ///< something other than air, by put_meanwhile() or fill_meanwhile(), after a wait
    };
    /// Has what the edits left with nothing to hold it up (terrain::CellFall)
    /// fall for some seconds more, and looks for more of it, a part at a time.
    /// The cells it leaves and those it stops in are written over some frames,
    /// for them to stay short: the rest goes on falling meanwhile, and what was
    /// let loose just now waits for its own where it is, unless it is of so many
    /// that it would be for seconds.
    /// Trees fall away from `watcher`, who is looking, if they may.
    Fallen fall(double seconds, const std::optional<Vec3>& watcher = std::nullopt);
    /// fall(), and flow() with it, on another thread, a step at a time, for no
    /// frame to wait for it: asked for every frame, it begins the next step
    /// once one is over, of all the seconds since. Tells what those that are over
    /// did, and has falling() go on. What edits the world, and fall() and flow(),
    /// waits for the step that goes on.
    Fallen fall_meanwhile(double seconds, const std::optional<Vec3>& watcher = std::nullopt);
    /// Has it all fall at once.
    void settle();
    /// What falls, as it is drawn.
    [[nodiscard]] std::vector<FallingCells::Look> falling() const { return falling_seen_.looks(); }
    /// How what falls is drawn (FallingCells::show_on_grid()).
    void show_falling_on_grid(bool on) noexcept { on_grid_ = on; }
    /// Whether nothing falls, nor may be about to, nor is being looked for
    /// (fall_meanwhile()).
    [[nodiscard]] bool settled() const noexcept;
    /// Whether fall() has nothing left to look for or to write: if anything,
    /// only to have what falls go on.
    [[nodiscard]] bool only_falls() const noexcept;

private:
    /// What is worked out, and all that it keeps: of one thread at a time. While
    /// work_ goes on it is that thread's own; else, the frames'.
    class Simulation;

    /// What was done on the other thread.
    struct Done {
        Fallen fallen;
        double seconds = 0.0;  ///< of falling
        std::optional<std::vector<FallingCells::Look>> looks;  ///< but after a Job
    };
    /// An explosion or an edit, to be made there.
    struct Job {
        std::function<bool()> run;  ///< true if it changed any cell
        bool blast = false;
        bool puts = false;  ///< something other than air
    };
    void ask(Job job);
    /// Takes what is done there and begins the next job, if any waits.
    /// True if anything goes on.
    bool go_on_working();
    [[nodiscard]] bool working() const noexcept { return work_.valid() || !jobs_.empty(); }
    /// Waits for it all, and for the jobs asked for.
    void finish_work();

    const terrain::DeepTerrain& terrain_;
    const terrain::DeepEdits& edits_;
    const terrain::ChunkStore& store_;
    std::unique_ptr<Simulation> simulation_;  ///< not to be touched while work_ goes on

    std::deque<Job> jobs_;       ///< not begun
    bool blasting_ = false;      ///< work_ is an explosion
    bool on_job_ = false;        ///< or any job
    Fallen untold_;              ///< of what work_ did, until fall_meanwhile() or fall() tells
    double due_s_ = 0.0;         ///< that fall_meanwhile() has not begun to work out
    double working_s_ = 0.0;     ///< and that work_ is of
    bool calm_ = false;          ///< a step was made since all was settled
    bool on_grid_ = true;        ///< show_falling_on_grid(), from the next step on
    FallingSeen falling_seen_;
    /// A job or a step of what falls, going on. Last: waited for before
    /// simulation_ goes.
    std::future<Done> work_;
};

}  // namespace sphorex::viewer
