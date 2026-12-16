// Sphorex Viewer — a planet of cells of a metre (a DeepBall and its terrain):
// the chunks an eye needs, generated and meshed on other threads, the ones to
// draw meanwhile, a camera that flies over it and the cells it digs.
// Free of any windowing dependency, like scene.hpp.
#pragma once

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace sphorex::viewer {

/// The folder of --deep-cache: `option` itself, none for "off", and for an
/// empty one the user's cache folder, $XDG_CACHE_HOME/sphorex or else
/// $HOME/.cache/sphorex (none without either).
[[nodiscard]] std::filesystem::path deep_cache_folder(const std::string& option);

/// An eye over a planet: its place and which way it looks, from the north
/// towards the east (heading) and over the horizon (pitch).
struct DeepCamera {
    Vec3 eye;
    double heading = 0.0;  ///< radians
    double pitch = 0.0;    ///< radians, within ±89°
    double fovy = 1.0472;  ///< radians, of the window's height

    /// The way it looks, and the directions to the right and up of the view.
    struct Frame {
        Vec3 ahead, right, up;
    };
    [[nodiscard]] Frame frame() const;
    /// The local vertical, east and north at the eye (north is +z where it can
    /// be).
    [[nodiscard]] Frame local() const;

    /// Moves by metres along the view projected on the horizontal (forward),
    /// to its right and up the vertical.
    void move(double forward, double right, double up);
    /// Turns by radians, keeping the pitch within ±89°.
    void turn(double heading_change, double pitch_change);
};

struct DeepWorldOptions {
    int depth = 45;               ///< of the ball: cells of 0.9 m on the Earth
    double sky_m = 20'000.0;      ///< of air over the sea level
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
    /// The terrain's parameters say where its sea stands
    /// (terrain::deep_terrain_params() puts it where a planet has it); their
    /// planet_radius_km is the radius of the sea.
    /// `surface`: what the top of the ground is made of (null: rock).
    /// `waters`: its rivers and lakes (null: none).
    ~DeepWorld();
    DeepWorld(const DeepWorld&) = delete;
    DeepWorld& operator=(const DeepWorld&) = delete;
    DeepWorld(const terrain::DeepTerrainParams& params, const DeepWorldOptions& options,
              std::shared_ptr<const terrain::DeepSurface> surface = {},
              std::shared_ptr<const terrain::DeepWaters> waters = {});

    [[nodiscard]] const DeepBall& ball() const noexcept { return terrain_->ball(); }
    [[nodiscard]] const terrain::DeepTerrain& terrain() const noexcept { return *terrain_; }
    [[nodiscard]] terrain::DeepEdits& edits() noexcept { return *edits_; }
    [[nodiscard]] terrain::ChunkStore& store() noexcept { return *store_; }
    [[nodiscard]] const DeepWorldOptions& options() const noexcept { return options_; }

    /// A camera a few metres over land, near a latitude and longitude
    /// (degrees), looking at the horizon.
    [[nodiscard]] DeepCamera stand(double latitude_deg, double longitude_deg, double height_m = 2.0) const;
    /// Height of a point over the ground under it (m; under the ground, < 0),
    /// of the terrain at level 0, edits left aside.
    [[nodiscard]] double height_over_ground(const Vec3& point) const;
    /// Is the point in water (edits included)?
    [[nodiscard]] bool in_water(const Vec3& point) const;
    /// Is the point in something solid, neither air nor water (edits
    /// included)?
    [[nodiscard]] bool solid(const Vec3& point) const;
    /// What the cell at a point holds (edits included; outside the ball, air).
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
    /// works out what to draw: the chunks picked that are ready and, where one
    /// is not, a coarser one over it that is, drawn before or of the
    /// backdrop, or finer ones under it drawn before. So on turning, what
    /// comes into view is there at once, coarse, and grows finer as its
    /// chunks are made. `ready` tells which chunks can be
    /// drawn (by default, those whose meshes the store holds; the renderer
    /// says those it has on the GPU).
    using Ready = std::function<bool(const ChunkKey&)>;
    void update(const DeepCamera& camera, double aspect, double pixels_high, const Ready& ready = {},
                bool force = false);
    /// The chunks to draw, whose meshes are ready.
    [[nodiscard]] const std::vector<ChunkKey>& drawn() const noexcept { return drawn_; }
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
    /// in its margin, then those wholly under the ground (see seen()).
    [[nodiscard]] const std::vector<ChunkKey>& picked() const noexcept { return picked_; }
    /// The backdrop picked last, the nearest first.
    [[nodiscard]] const std::vector<ChunkKey>& backdrop() const noexcept { return backdrop_; }
    /// How much larger the backdrop's cells look than the picked ones' at most.
    static constexpr double kBackdropCoarser = 32.0;

    /// The first cell of the ball along a ray that is not air, within a
    /// distance (m), and the point just before it, in the air.
    struct Hit {
        DeepCellId cell;
        Vec3 point;   ///< where the ray meets it
        Vec3 before;  ///< a little before, in the cell it came from
    };
    [[nodiscard]] std::optional<Hit> cast(const Vec3& from, const Vec3& direction, double distance) const;
    /// Sets the cells within a ball (m) to some contents. Returns how many
    /// changed.
    std::size_t fill(const Vec3& centre, double radius, std::uint8_t contents);
    /// Writes the edits, if they are kept.
    void save();

private:
    /// Picks asked for, and made.
    struct Ask {
        DeepCamera camera;
        double aspect = 1.0;
        double pixels_high = 1.0;
        std::uint64_t number = 0;
    };
    struct Picks {
        std::uint64_t number = 0;
        std::vector<ChunkKey> picked;
        std::size_t seen = 0;
        std::size_t in_window = 0;
        std::vector<ChunkKey> backdrop;
    };
    /// Makes picks on a thread of its own, the latest asked for only, until
    /// it is destroyed.
    class Picker {
    public:
        using Work = std::function<Picks(const Ask&)>;
        explicit Picker(Work work);
        ~Picker();
        Picker(const Picker&) = delete;
        Picker& operator=(const Picker&) = delete;

        /// Asks for picks, in the place of any asked for and not begun.
        void ask(const Ask& ask);
        /// Waits until the picks asked for as `number` are made.
        void wait_for(std::uint64_t number);
        /// The picks made last, if made after `applied` (the number of the
        /// last taken); either way they are taken.
        [[nodiscard]] std::optional<Picks> take(std::uint64_t applied);

    private:
        void run();

        Work work_;
        std::mutex mutex_;
        std::condition_variable wake_;
        std::condition_variable done_wake_;
        std::optional<Ask> asked_;  ///< the latest only
        std::optional<Picks> done_;
        bool stop_ = false;
        std::thread thread_;  ///< last: started once the rest is
    };

    /// update()'s parts: whether the camera moved or turned enough to pick
    /// again, asking for picks (and waiting for them, if `wait`, on the
    /// picker's thread), and taking those the picker made.
    [[nodiscard]] bool needs_picks(const DeepCamera& camera) const;
    void ask_picks(const Ask& ask, bool wait);
    void take_picks();
    [[nodiscard]] Picks pick_chunks(const Ask& ask);
    /// Takes picks made, and asks the store for them.
    void apply(Picks picks);

    DeepWorldOptions options_;
    std::unique_ptr<terrain::DeepTerrain> terrain_;
    std::unique_ptr<terrain::DeepEdits> edits_;
    std::unique_ptr<terrain::ChunkStore> store_;
    std::unique_ptr<ChunkSelection> selection_;
    std::unique_ptr<ChunkSelection> backdrop_selection_;
    std::vector<ChunkKey> picked_;
    std::vector<ChunkKey> backdrop_;
    std::unordered_set<ChunkKey> backdrop_set_;
    std::vector<ChunkKey> drawn_;
    std::optional<DeepCamera> last_;  ///< where it asked for picks last
    std::size_t seen_ = 0;
    std::size_t in_window_ = 0;
    std::uint64_t asked_ = 0;
    std::uint64_t applied_ = 0;
    /// With pick_in_background (null without). Last: stopped before what
    /// its picks are made from goes.
    std::unique_ptr<Picker> picker_;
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

/// The side planes of a camera's view, a little wider than the window, for
/// ChunkSelection.
[[nodiscard]] View view_of(const DeepCamera& camera, double aspect, double margin, double opaque_radius);

}  // namespace sphorex::viewer
