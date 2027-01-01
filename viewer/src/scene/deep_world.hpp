// Sphorex Viewer — a planet of cells of a metre (a DeepBall and its terrain):
// the chunks an eye needs, generated and meshed on other threads, the ones to
// draw meanwhile, a camera that flies over it and the cells it digs.
// Free of any windowing dependency.
#pragma once

#include "scene/chunk_drawing.hpp"
#include "scene/deep_camera.hpp"
#include "scene/falling_cells.hpp"
#include "scene/flat_key_map.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sphorex::viewer {

template <class Ask, class Result>
class LatestOnly;  // latest_only.hpp

/// The folder of --deep-cache: `option` itself, none for "off", and for an
/// empty one the user's cache folder, $XDG_CACHE_HOME/sphorex or else
/// $HOME/.cache/sphorex (none without either).
[[nodiscard]] std::filesystem::path deep_cache_folder(const std::string& option);

struct DeepWorldOptions {
    double pixels = 6.0;          ///< the cells look at most this large
    /// But those far from the eye, up to this many times larger (see
    /// kFullDetailM; 1: the same at any distance).
    double far_coarser = 2.0;
    std::filesystem::path edits;  ///< where the edits are kept (empty: not kept)
    std::size_t threads = 0;      ///< of the store (0: as many as it takes)
    /// Pick the chunks on a thread of its own, so that the frames go on
    /// meanwhile (see DeepWorld::update()).
    bool pick_in_background = false;
};

/// The planet, the chunks to draw and the edits.
class DeepWorld {
public:
    /// On the ground of a planet (procgen::DeepPlanet::terrain).
    DeepWorld(std::shared_ptr<const terrain::DeepTerrain> terrain, const DeepWorldOptions& options);
    /// On bare rock, without a climate, in a ball as deep planets have by
    /// default. The terrain's parameters say where its sea stands; `waters`:
    /// its rivers and lakes (null: none).
    DeepWorld(const terrain::DeepTerrainParams& params, const DeepWorldOptions& options,
              std::shared_ptr<const terrain::DeepWaters> waters = {});
    ~DeepWorld();
    DeepWorld(const DeepWorld&) = delete;
    DeepWorld& operator=(const DeepWorld&) = delete;

    [[nodiscard]] const DeepBall& ball() const noexcept { return terrain_->ball(); }
    [[nodiscard]] const terrain::DeepTerrain& terrain() const noexcept { return *terrain_; }
    [[nodiscard]] terrain::DeepEdits& edits() noexcept { return *edits_; }
    [[nodiscard]] terrain::ChunkStore& store() noexcept { return *store_; }
    [[nodiscard]] const terrain::ChunkStore& store() const noexcept { return *store_; }
    /// The threads that make the chunks (the store's), which other work may
    /// share at a lower priority (kChunksPriority first).
    [[nodiscard]] WorkPool& pool() const noexcept { return store_->pool(); }
    static constexpr int kChunksPriority = 0;
    [[nodiscard]] const DeepWorldOptions& options() const noexcept { return options_; }
    /// The trees have, or have shed, their leaves (procgen::TreeLeaves): those
    /// drawn stay as they are until each chunk is made again.
    void renew_trees() { store_->renew(); }
    /// The sea has frozen or thawed (terrain::SeaIce): as renew_trees().
    void renew_ice() { store_->renew_ice(); }

    /// A camera a few metres over land, or over the river or the lake that
    /// covers it, near a latitude and longitude (degrees), looking at the
    /// horizon.
    [[nodiscard]] DeepCamera stand(double latitude_deg, double longitude_deg, double height_m = 2.0) const;
    /// A camera a few metres over a place of dry land drawn at random from
    /// `seed` (evenly over the planet: no sea, river or lake under it),
    /// looking at the horizon; as stand(20, 10) if no such place turns up.
    [[nodiscard]] DeepCamera stand_anywhere(std::uint64_t seed, double height_m = 2.0) const;
    /// How far over the sea level the ground is towards `dir`, or the water
    /// over it: the sea, a river or a lake (m, ≥ 0; at level 0, edits left
    /// aside).
    [[nodiscard]] double surface_elevation(const Vec3& dir) const;
    /// Is there water over the ground towards `dir` (as surface_elevation())?
    [[nodiscard]] bool covered_by_water(const Vec3& dir) const;
    /// Whether that is the sea and it is frozen there.
    [[nodiscard]] bool frozen_sea(const Vec3& dir) const;
    /// Height of a point over the ground under it (m; under the ground, < 0),
    /// of the terrain at level 0, edits left aside.
    [[nodiscard]] double height_over_ground(const Vec3& point) const;
    /// Is the point in water (edits included)?
    [[nodiscard]] bool in_water(const Vec3& point) const;
    /// Is the point in something solid, neither air nor water (edits
    /// included)?
    [[nodiscard]] bool solid(const Vec3& point) const;
    /// What the cell at a point holds (edits included; outside the ball, air).
    /// The cells of the chunks held are read as they are, the others asked of
    /// the terrain.
    [[nodiscard]] std::uint8_t contents(const Vec3& point) const;

    /// Picks the chunks for a camera and a window `pixels_high` high and
    /// `aspect` wide, if it moved or turned enough since it last did (or
    /// `force`), and asks the store for them, the nearest first (with
    /// pick_in_background, on its thread: the picks are taken at a later
    /// update, once made, but for the first ones and when forced, which it
    /// waits for; meanwhile it draws as from the last). With them it
    /// picks a backdrop: chunks all around the eye, not only in view, with
    /// cells kBackdropCoarser times as large, asked for before them (they
    /// are few, and once made they stay ready while the eye stays). Then it
    /// works out what to draw (next_drawing()): so on turning, what comes into
    /// view is there at once, coarse, and grows finer as its chunks are made.
    /// `ready` tells which chunks can be drawn (by default, those whose meshes
    /// the store holds; the renderer says those it has on the GPU).
    void update(const DeepCamera& camera, double aspect, double pixels_high, const ChunkTest& ready = {},
                bool force = false);
    /// The chunks to draw, whose meshes are ready, and the parts of those cut
    /// to a gap (ChunkDrawing).
    [[nodiscard]] const std::vector<ChunkKey>& drawn() const noexcept { return drawing_.chunks; }
    [[nodiscard]] const std::vector<ChunkPart>& parts() const noexcept { return drawing_.parts; }
    /// Whether picks asked for are not taken yet (pick_in_background).
    [[nodiscard]] bool picking() const noexcept { return applied_ != asked_; }
    /// How many of picked(), from the first, are not wholly under the ground
    /// (all of them with the eye under it): those the eye may see but through
    /// the caves' entrances.
    [[nodiscard]] std::size_t seen() const noexcept { return seen_; }
    /// How many of those, from the first, are in the window (the rest of
    /// them only in the margin around it), nearest first.
    [[nodiscard]] std::size_t in_window() const noexcept { return in_window_; }
    /// The chunks picked last: those in the window, nearest first, then those
    /// in its margin, then those wholly under the ground (see seen()). Of
    /// these last, only those within kBuriedReachM of the eye are asked of
    /// the store, and after the backdrop: the caves' entrances farther are
    /// a few pixels, and at speed there is seldom time for them.
    [[nodiscard]] const std::vector<ChunkKey>& picked() const noexcept { return picked_; }
    /// Those that cast shadows: the chunks drawn, then those picked all
    /// around the eye within kCastersM, in view or not, that are ready and
    /// neither over nor under one drawn. So the trees behind the eye cast
    /// their shadows into the view, the same however it turns.
    [[nodiscard]] const std::vector<ChunkKey>& casting() const noexcept { return casting_; }
    /// The chunks picked around the eye for their shadows, the nearest first.
    [[nodiscard]] const std::vector<ChunkKey>& casters() const noexcept { return casters_; }
    /// Whether all of them are in casting(), or under or over one drawn.
    [[nodiscard]] bool casting_all() const noexcept { return !casting_stale_; }
    /// See casting(): to each side (m), as long as the shadow of a tree 35 m
    /// high with the sun 5 degrees up.
    static constexpr double kCastersM = 400.0;
    /// Their cells may look up to this many times larger than those in view,
    /// from this far on (m), in proportion to the distance.
    static constexpr double kCastersCoarser = 4.0;
    static constexpr double kCastersFineM = 20.0;
    /// The backdrop picked last, the nearest first.
    [[nodiscard]] const std::vector<ChunkKey>& backdrop() const noexcept { return backdrop_; }
    /// The picks made so far (pick_chunks()) and the seconds they took in all.
    struct PickWork {
        std::size_t picks = 0;
        double seconds = 0.0;
    };
    [[nodiscard]] PickWork pick_work() const noexcept {
        return {picks_made_.load(), 1e-9 * static_cast<double>(pick_ns_.load())};
    }
    /// How much larger the backdrop's cells look than the picked ones' at most.
    static constexpr double kBackdropCoarser = 32.0;
    /// See picked() (m).
    static constexpr double kBuriedReachM = 2'000.0;
    /// With more chunks than this to pick, their cells may look larger, for
    /// them to be fewer: from over a forest, through a narrow window, there
    /// would be ten times as many, not made in minutes nor fitting in memory.
    static constexpr std::size_t kMostPicked = 6'000;

    /// The first cell of the ball along a ray that is not air, within a
    /// distance (m), and the point just before it, in the air.
    struct Hit {
        DeepCellId cell;
        Vec3 point;   ///< where the ray meets it
        Vec3 before;  ///< a little before, in the cell it came from
    };
    [[nodiscard]] std::optional<Hit> cast(const Vec3& from, const Vec3& direction, double distance) const;
    /// What a ray digs: what cast() meets but, where that is water that would
    /// run back in (terrain::WaterFlow::fed()), what is solid behind it, if
    /// anything is within the distance.
    [[nodiscard]] std::optional<Hit> cast_to_dig(const Vec3& from, const Vec3& direction, double distance) const;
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
    [[nodiscard]] bool exploding() const noexcept { return blasting_ || std::ranges::any_of(jobs_, &Job::blast); }
    /// The cell that a new one goes in against what a ray hit: the one the
    /// ray came through. None if that holds neither air nor water.
    [[nodiscard]] std::optional<DeepCellId> room_at(const Hit& hit) const;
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
    [[nodiscard]] bool still() const noexcept { return !working() && flow_->still(); }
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
    [[nodiscard]] bool settled() const noexcept { return !working() && rests(); }
    /// Whether fall() has nothing left to look for or to write: if anything,
    /// only to have what falls go on.
    [[nodiscard]] bool only_falls() const noexcept { return !working() && fall_->searched() && writing_.empty() && opened_.empty(); }
    /// Writes the edits, if they are kept, with what falls where it stops: a
    /// large tree in fine cells takes many seconds to.
    void save();
    /// How large the cells look at most from now on: the next update picks
    /// again with it.
    void set_pixels(double pixels);
    /// As set_pixels(), how many times larger the far ones may (at least 1).
    void set_far_coarser(double times);
    /// The cells are as fine as DeepWorldOptions::pixels says to this far from
    /// the eye (m), or as far as the ground under it if that is more, so that
    /// from high up what is under it is; from there they coarsen in
    /// proportion to the distance.
    static constexpr double kFullDetailM = 50.0;
    /// The largest the cells picked for a camera and a window `pixels_high`
    /// high may be, per metre from the eye (m/m): the ground drawn is where
    /// it is to about that, its surface as much as a cell over or under.
    [[nodiscard]] double cell_per_metre(const DeepCamera& camera, double pixels_high) const;

private:
    /// What a cell holds, from the store or the edits.
    [[nodiscard]] std::uint8_t contents_of(const ChunkCell& cell) const;
    /// cast(), through water too if `solid_only`.
    [[nodiscard]] std::optional<Hit> cast(const Vec3& from, const Vec3& direction, double distance,
                                          bool solid_only) const;
    /// The nearest place to a direction where an eye `height_m` over the
    /// ground is clear of what stands on it (or the same, if none is near).
    [[nodiscard]] Vec3 clear_near(const Vec3& dir, double height_m) const;
    /// Picks asked for, and made.
    struct Ask {
        DeepCamera camera;
        double aspect = 1.0;
        double pixels_high = 1.0;
        double pixels = 6.0;  ///< DeepWorldOptions::pixels when asked
        double far_coarser = 1.0;  ///< and far_coarser
    };
    struct Picks {
        std::vector<ChunkKey> picked;
        std::size_t seen = 0;
        std::size_t asked = 0;  ///< of picked, from the first, those asked of the store
        std::size_t in_window = 0;
        std::vector<ChunkKey> backdrop;
        std::vector<ChunkKey> casters;
    };

    /// update()'s parts: whether the camera moved or turned enough to pick
    /// again, asking for picks (and waiting for them, if `wait`, on the
    /// picker's thread), and taking those the picker made.
    [[nodiscard]] bool needs_picks(const DeepCamera& camera) const;
    void ask_picks(const Ask& ask, std::uint64_t number, bool wait);
    void take_picks();
    [[nodiscard]] Picks pick_chunks(const Ask& ask);
    /// Takes picks made (asked for as `number`), and asks the store for them.
    void apply(Picks picks, std::uint64_t number);
    /// Works out casting_ again, if what it comes from changed.
    void find_casting(const ChunkTest& ready);

    DeepWorldOptions options_;
    std::shared_ptr<const terrain::DeepTerrain> terrain_;
    std::unique_ptr<terrain::DeepEdits> edits_;
    std::unique_ptr<terrain::ChunkStore> store_;
    std::unique_ptr<terrain::WaterFlow> flow_;
    double flow_due_ = 0.0;  ///< cells it may fill, of a part of one
    std::unique_ptr<terrain::CellFall> fall_;
    void write_later(std::span<const terrain::CellEdit> edits);
    /// Writes what fall_ gave to be, for this long at least (s; all if none).
    void write_fallen(std::optional<double> seconds);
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
    /// Those that the search let loose since know_pieces(), to leaving_.
    void find_let_loose();
    void know_pieces();
    /// What fall_ reads of the chunks that the store does not hold: the terrain
    /// alone, which the edits are looked for over.
    struct ReadChunk {
        std::size_t read = 0;  ///< cells of it, one by one
        std::optional<ChunkCells> cells;
    };
    std::unordered_map<ChunkKey, ReadChunk> read_chunks_;
    [[nodiscard]] std::uint8_t read_for_fall(const DeepCellId& id);
    double searching_s_ = 0.0;  ///< how long fall_ has been looking for what is loose
    std::vector<DeepCellId> left_;  ///< the cells it left, until they are written
    /// And then, until the water beside them is looked for, to run in.
    std::vector<DeepCellId> opened_;
    void open_left();
    /// Looks for what is loose for so long (s).
    void search_for(double seconds);
    std::size_t stopped_ = 0;       ///< Fallen::stopped, once they are written
    /// fall() and flow() themselves: on either thread.
    Fallen go_on_falling(double seconds, const std::optional<Vec3>& watcher);
    bool go_on_flowing(double seconds);
    /// settled(), for who goes on with it.
    [[nodiscard]] bool rests() const noexcept { return fall_->still() && writing_.empty() && opened_.empty(); }
    /// An explosion, whole: on either thread.
    std::size_t blow_up(const Vec3& place, double tnt_kg);
    /// put() and fill() themselves: on either thread.
    bool put_now(const DeepCellId& id, std::uint8_t contents);
    std::size_t fill_now(const Vec3& centre, double radius, std::uint8_t contents);
    /// What was done on the other thread.
    struct Done {
        Fallen fallen;
        double seconds = 0.0;  ///< of falling
        std::optional<std::vector<FallingCells::Look>> looks;  ///< but after a Job
    };
    /// Takes what is done there and begins the next job, if any waits.
    /// True if anything goes on.
    bool go_on_working();
    [[nodiscard]] bool working() const noexcept { return work_.valid() || !jobs_.empty(); }
    /// Waits for it all, and for the jobs asked for.
    void finish_work();
    /// An explosion or an edit, to be made there.
    struct Job {
        std::function<bool()> run;  ///< true if it changed any cell
        bool blast = false;
        bool puts = false;  ///< something other than air
    };
    void ask(Job job);
    std::deque<Job> jobs_;       ///< not begun
    bool blasting_ = false;      ///< work_ is an explosion
    bool on_job_ = false;        ///< or any job
    Fallen untold_;              ///< of what work_ did, until fall_meanwhile() or fall() tells
    double due_s_ = 0.0;         ///< that fall_meanwhile() has not begun to work out
    double working_s_ = 0.0;     ///< and that work_ is of
    bool calm_ = false;          ///< a step was made since all was settled
    bool on_grid_ = true;        ///< show_falling_on_grid(), from the next step on
    FallingCells falling_;
    FallingSeen falling_seen_;
    std::unique_ptr<ChunkSelection> selection_;
    std::unique_ptr<ChunkSelection> backdrop_selection_;
    std::unique_ptr<ChunkSelection> casters_selection_;
    std::vector<ChunkKey> picked_;
    std::vector<ChunkKey> backdrop_;
    std::unordered_set<ChunkKey> backdrop_set_;
    ChunkDrawing drawing_;
    std::vector<ChunkKey> casters_;
    std::vector<ChunkKey> casting_;
    ChunkDrawing casting_of_;           ///< drawing_ as casting_ was worked out
    bool casting_stale_ = true;         ///< other casters, or some that were not ready
    std::optional<DeepCamera> last_;  ///< where it asked for picks last
    std::size_t seen_ = 0;
    /// How many times larger the cells look now, for kMostPicked (the picker's).
    double crowded_ = 1.0;
    static constexpr double kMostCrowded = 64.0;
    /// Of the chunks picked, whether each is wholly under the ground (as
    /// pick_chunks() finds), up to kMostBuriedKept: then forgotten.
    FlatKeyMap<bool> buried_;
    std::atomic<std::size_t> picks_made_{0};
    std::atomic<std::uint64_t> pick_ns_{0};
    static constexpr std::size_t kMostBuriedKept = std::size_t{1} << 20;
    std::size_t in_window_ = 0;
    std::uint64_t asked_ = 0;
    std::uint64_t applied_ = 0;
    bool repick_ = false;  ///< set_pixels() or set_far_coarser() was called since the last picks asked for
    /// With pick_in_background (null without). Last: stopped before what
    /// its picks are made from goes.
    std::unique_ptr<LatestOnly<Ask, Picks>> picker_;
    /// A job or a step of what falls, going on. While it does, fall_,
    /// flow_, falling_ and what is to be written are its own: no other thread
    /// changes them. Last too: waited for before they go.
    std::future<Done> work_;
};

/// The side planes of a camera's view, a little wider than the window, for
/// ChunkSelection.
[[nodiscard]] View view_of(const DeepCamera& camera, double aspect, double margin, double opaque_radius);

}  // namespace sphorex::viewer
