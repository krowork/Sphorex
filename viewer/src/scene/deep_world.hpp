// Sphorex Viewer — a planet of cells of a metre (a DeepBall and its terrain):
// the chunks an eye needs, generated and meshed on other threads, the ones to
// draw meanwhile, a camera that flies over it and the cells it digs.
// Free of any windowing dependency.
#pragma once

#include "scene/deep_camera.hpp"
#include "scene/falling_cells.hpp"
#include "scene/flat_key_map.hpp"

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace sphorex::viewer {

template <class Ask, class Result>
class LatestOnly;  // latest_only.hpp

/// The folder of --deep-cache: `option` itself, none for "off", and for an
/// empty one the user's cache folder, $XDG_CACHE_HOME/sphorex or else
/// $HOME/.cache/sphorex (none without either).
[[nodiscard]] std::filesystem::path deep_cache_folder(const std::string& option);

/// The shape that slopes a cell of unit corners (a, b, c) towards a point:
/// the corners of its top (`top`) or of its bottom on the point's side of
/// the cell's middle collapse, or the one most so if none or all are.
[[nodiscard]] CellShape slope_towards(const std::array<Vec3, 3>& corners, const Vec3& towards, bool top);

/// A shape as the palette shows it, turned to how a cell of unit corners
/// (a, b, c) lies to an eye that looks along `ahead`: its corner a goes to the
/// cell's corner nearest the eye, and b and c to those that follow it
/// anticlockwise seen from over the ground (to the right, then to the left).
[[nodiscard]] CellShape turned_shape(const std::array<Vec3, 3>& corners, CellShape shape, const Vec3& ahead);

/// A part of a chunk that stands in for others: what of it is drawn.
struct ChunkPart {
    ChunkKey key;     ///< the chunk drawn
    ChunkKey within;  ///< over whose triangle, from the planet's centre
    /// Only from the inner to the outer radius of `within` too, where other
    /// chunks over or under it are drawn; else at any height.
    bool layer = false;

    friend constexpr auto operator<=>(const ChunkPart&, const ChunkPart&) = default;
};
/// Those of a chunk, of parts sorted: none if it is drawn whole.
[[nodiscard]] std::span<const ChunkPart> parts_of(std::span<const ChunkPart> parts, const ChunkKey& key);

struct DeepWorldOptions {
    double pixels = 6.0;          ///< the cells look at most this large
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
    /// What is at a point (edits included; outside the ball, air): what its
    /// cell holds, or, out of the cell's shape (cell_shape.hpp), what the
    /// cell over it holds (or under it, for a bottom shape). The cells of
    /// the chunks held are read as they are, the others asked of the terrain.
    [[nodiscard]] std::uint8_t contents(const Vec3& point) const;

    /// The shape of a cell (edits included).
    [[nodiscard]] CellShape shape(const DeepCellId& cell) const;

    /// Picks the chunks for a camera and a window `pixels_high` high and
    /// `aspect` wide, if it moved or turned enough since it last did (or
    /// `force`), and asks the store for them, the nearest first (with
    /// pick_in_background, on its thread: the picks are taken at a later
    /// update, once made, but for the first ones and when forced, which it
    /// waits for; meanwhile it draws as from the last). With them it
    /// picks a backdrop: chunks all around the eye, not only in view, with
    /// cells kBackdropCoarser times as large, asked for before them (they
    /// are few, and once made they stay ready while the eye stays). Then it
    /// works out what to draw: the chunks picked that are ready and, where one
    /// is not, a coarser one over it that is, drawn before or of the
    /// backdrop, or finer ones under it drawn before. So on turning, what
    /// comes into view is there at once, coarse, and grows finer as its
    /// chunks are made. A coarser one is drawn only where the finer ones are
    /// missing (parts()): its cells, up to 32 times as large, would stick
    /// out of the ground of those already there. `ready` tells which chunks can be
    /// drawn (by default, those whose meshes the store holds; the renderer
    /// says those it has on the GPU).
    using Ready = std::function<bool(const ChunkKey&)>;
    void update(const DeepCamera& camera, double aspect, double pixels_high, const Ready& ready = {},
                bool force = false);
    /// The chunks to draw, whose meshes are ready.
    [[nodiscard]] const std::vector<ChunkKey>& drawn() const noexcept { return drawn_; }
    /// Of those that stand in for finer ones, the parts to draw, sorted; the
    /// chunks drawn with none here are drawn whole.
    [[nodiscard]] const std::vector<ChunkPart>& parts() const noexcept { return parts_; }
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

    /// The first cell of the ball along a ray that is not air, within a
    /// distance (m), and the point just before it, in the air. A cell's
    /// slope is met where it is, and the air of its rest is gone through.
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
    /// (flow()), as with put() and slope().
    std::size_t fill(const Vec3& centre, double radius, std::uint8_t contents);
    /// So many kilograms of TNT go off at a place: they take the cells of a
    /// crater away, and fall() has what they push over or leave loose fall.
    /// Returns how many cells they took.
    std::size_t explode(const Vec3& place, double tnt_kg);
    /// What holds one content in a cell: all of it, its shape or, with
    /// `rest`, what it holds of its own in its rest (CellFill::rest).
    struct Part {
        DeepCellId cell;
        CellShape shape = CellShape::Normal;
        bool rest = false;
    };
    /// What a ray met: a part of the cell hit or, where it met the rest of a
    /// sloped cell that has nothing of its own there, of the cell over (or
    /// under) it that fills it.
    [[nodiscard]] Part part_at(const Hit& hit) const;
    /// The sloped cell that what is put against what a ray hit goes in
    /// (put_on_slope()): the one hit, from the side of its rest (from over a
    /// ground's slope, from under a ceiling's), its rest open or with
    /// something of its own; or the one that the ray came through the open
    /// rest of to hit another. None if there is no slope in either.
    [[nodiscard]] std::optional<DeepCellId> slope_at(const Hit& hit) const;
    /// Takes a part away: what else the cell holds stays. True if it changed.
    bool dig(const Part& part);
    /// Puts something solid in a slope's cell, in the shape given whatever
    /// the slope's; what that leaves of the cell holds what was on that side
    /// of it (over the slope or under it) before. True if it changed.
    bool put_on_slope(const DeepCellId& cell, std::uint8_t contents, CellShape shape);
    /// The cell that a new one goes in against what a ray hit: the one the
    /// ray came through or, where that is the open part of a sloped cell, the
    /// cell over the slope (or under a ceiling's). None if that holds neither
    /// air nor water.
    [[nodiscard]] std::optional<DeepCellId> room_at(const Hit& hit) const;
    /// Sets what a cell holds and its shape, turned to an eye that looks
    /// along `ahead` (turned_shape()). Where there was air or water, that
    /// stays in what the shape leaves. True if it changed.
    bool put(const DeepCellId& cell, std::uint8_t contents, CellShape shape, const Vec3& ahead);
    /// Slopes a cell that is neither air nor water towards a point (the
    /// eye): the corners of its top (`top`) or of its bottom nearest that
    /// way collapse (one or two of them, by slope_towards()), or it is made
    /// Normal again if it already had that shape. True if it changed.
    bool slope(const DeepCellId& cell, const Vec3& towards, bool top);
    /// Has the water that the edits let loose go on for some seconds (0 or
    /// more), a part of it at a time so that it is seen to run. True if it
    /// changed any cell.
    bool flow(double seconds);
    /// Whether no water is on its way.
    [[nodiscard]] bool still() const noexcept { return flow_->still(); }
    /// What fall() did.
    struct Fallen {
        bool changed = false;     ///< any cell, all of them in the world by now
        std::size_t stopped = 0;  ///< cells of the pieces that stopped
    };
    /// Has what the edits left with nothing to hold it up (terrain::CellFall)
    /// fall for some seconds more, and looks for more of it, a part at a time.
    /// The cells it leaves and those it stops in are written over some frames,
    /// for them to stay short: what falls waits for them where it is.
    /// Trees fall away from `watcher`, who is looking, if they may.
    Fallen fall(double seconds, const std::optional<Vec3>& watcher = std::nullopt);
    /// Has it all fall at once.
    void settle();
    /// What falls, as it is drawn.
    [[nodiscard]] const FallingCells& falling() const noexcept { return falling_; }
    /// Whether nothing falls, nor may be about to.
    [[nodiscard]] bool settled() const noexcept { return fall_->still() && writing_.empty() && opened_.empty(); }
    /// Whether fall() has nothing left to look for or to write: if anything,
    /// only to have what falls go on.
    [[nodiscard]] bool only_falls() const noexcept { return fall_->searched() && writing_.empty() && opened_.empty(); }
    /// Writes the edits, if they are kept, with what falls where it stops.
    void save();
    /// How large the cells look at most from now on: the next update picks
    /// again with it.
    void set_pixels(double pixels);
    /// The largest the cells picked for a camera and a window `pixels_high`
    /// high may be, per metre from the eye (m/m): the ground drawn is where
    /// it is to about that, its surface as much as a cell over or under.
    [[nodiscard]] double cell_per_metre(const DeepCamera& camera, double pixels_high) const;

private:
    /// What a cell holds, from the store or the edits.
    [[nodiscard]] CellFill fill_of(const ChunkCell& cell) const;
    /// The cell that a shape's rest takes what it holds from: the one over it,
    /// or under it for a bottom shape. None where another band begins.
    [[nodiscard]] std::optional<DeepCellId> beside_rest(const DeepCellId& id, CellShape shape) const;
    /// What the rest of a cell that is not Normal holds.
    [[nodiscard]] std::uint8_t in_rest(const DeepCellId& id, const CellFill& fill) const;
    /// Sets a cell, and has the water and what falls look at it.
    bool write(const DeepCellId& id, const CellFill& fill);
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
    void find_casting(const Ready& ready);

    DeepWorldOptions options_;
    std::shared_ptr<const terrain::DeepTerrain> terrain_;
    std::unique_ptr<terrain::DeepEdits> edits_;
    std::unique_ptr<terrain::ChunkStore> store_;
    std::unique_ptr<terrain::WaterFlow> flow_;
    double flow_due_ = 0.0;  ///< cells it may fill, of a part of one
    std::unique_ptr<terrain::CellFall> fall_;
    /// Writes what fall_ gave to be, for this long at least (s; all if none).
    void write_fallen(std::optional<double> seconds);
    std::vector<terrain::CellEdit> writing_;  ///< from written_ on
    std::size_t written_ = 0;
    std::vector<DeepCellId> left_;  ///< the cells it left, until they are written
    /// And then, until the water beside them is looked for, to run in.
    std::vector<DeepCellId> opened_;
    void open_left();
    std::size_t stopped_ = 0;       ///< Fallen::stopped, once they are written
    FallingCells falling_;
    std::unique_ptr<ChunkSelection> selection_;
    std::unique_ptr<ChunkSelection> backdrop_selection_;
    std::unique_ptr<ChunkSelection> casters_selection_;
    std::vector<ChunkKey> picked_;
    std::vector<ChunkKey> backdrop_;
    std::unordered_set<ChunkKey> backdrop_set_;
    std::vector<ChunkKey> drawn_;
    std::vector<ChunkPart> parts_;
    std::vector<ChunkKey> casters_;
    std::vector<ChunkKey> casting_;
    std::vector<ChunkKey> casting_of_;  ///< drawn_ as casting_ was worked out
    std::vector<ChunkPart> casting_parts_;  ///< and parts_
    bool casting_stale_ = true;         ///< other casters, or some that were not ready
    std::optional<DeepCamera> last_;  ///< where it asked for picks last
    std::size_t seen_ = 0;
    /// Of the chunks picked, whether each is wholly under the ground (as
    /// pick_chunks() finds), up to kMostBuriedKept: then forgotten.
    FlatKeyMap<bool> buried_;
    std::atomic<std::size_t> picks_made_{0};
    std::atomic<std::uint64_t> pick_ns_{0};
    static constexpr std::size_t kMostBuriedKept = std::size_t{1} << 20;
    std::size_t in_window_ = 0;
    std::uint64_t asked_ = 0;
    std::uint64_t applied_ = 0;
    bool repick_ = false;  ///< set_pixels() was called since the last picks asked for
    /// With pick_in_background (null without). Last: stopped before what
    /// its picks are made from goes.
    std::unique_ptr<LatestOnly<Ask, Picks>> picker_;
};

/// What to draw of the chunks picked, given those drawn before: those that
/// are ready and, where one is not, a coarser one over it that is and was
/// drawn before or is of the backdrop, or the finer ones under it drawn
/// before (see DeepWorld::update()). The ready ones picked first, in their
/// order, then those standing in, in the order of the keys.
[[nodiscard]] std::vector<ChunkKey> chunks_to_draw(const DeepBall& ball, std::span<const ChunkKey> picked,
                                                   std::span<const ChunkKey> before,
                                                   const std::unordered_set<ChunkKey>& backdrop,
                                                   const DeepWorld::Ready& ready);

/// Of the coarser chunks in `drawn` (chunks_to_draw() of `picked`) that stand
/// in for some not ready of the first `seen` picked, the parts to draw, sorted:
/// over the triangles where nothing finer is drawn, as large as they can be,
/// and where only a chunk over or under the one missing is, its layer. A
/// chunk with nothing drawn under it has none, and is drawn whole; one that
/// is not needed, as finer chunks drawn before are there, or only stands in
/// for chunks past `seen` (under the ground), is taken out of `drawn`.
[[nodiscard]] std::vector<ChunkPart> cut_stand_ins(const DeepBall& ball, std::span<const ChunkKey> picked,
                                                   std::size_t seen, std::vector<ChunkKey>& drawn);

/// The side planes of a camera's view, a little wider than the window, for
/// ChunkSelection.
[[nodiscard]] View view_of(const DeepCamera& camera, double aspect, double margin, double opaque_radius);

}  // namespace sphorex::viewer
