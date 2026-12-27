// Sphorex Viewer — the clouds of a deep planet, as blocks: cells of a ball
// like the world's, coarser, made around the eye on a thread of their own,
// the whole sky at once, and made again as the eye moves and the weather
// changes. Free of any windowing dependency.
//
// The cells. A DeepBall of its own, kCloudLevel levels coarser than the
// world's (cells of some 58 m on the Earth), chunked as the world's and
// picked by a ChunkSelection all around the eye, out to the edge of the
// WeatherMap, coarser with distance, and finer as the eye rises
// (map_pixels_share()). Chunks that cannot hold weather (under
// the sea level, over CloudShape::ceiling_m(), off the map) are passed over.
// A cell is cloud where CloudShape::cells() makes the weather at its middle
// at least kSolid dense, of the genus it gives: so a heap is its bubbles
// stacked in blocks, a layer the blocks of its core, and the frayed edges
// are blocks gone or not. The shapes (cell_shape.hpp): a cell of cloud under
// air has the corners of its top lowered where the weather at its middle's
// height, at that corner of its column, is not cloud; one over air but
// under cloud, those of its bottom raised (Normal where all three or none
// are), so that the rest is air, as a shape's must be. The corners are
// sampled only at the layers of such cells, each once in a chunk; the cells
// across its edges of its own level are shaped so too. The far clouds and
// the cells across of other levels are Normal. The rain and the snow are not cells: their streaks
// fall around the eye (falling_streaks()).
//
// The faces. Only the shell of each cloud: those of build_chunk_mesh(), all
// translucent, between cells of different contents. On the edges between
// chunks of different levels, whose cells are not alike, none between two
// clouds, where it would stand within one; but each cloud cell has one where
// the cell across, as its own level has it, is air: else the step between
// the levels' clouds, of other heights and depths, would be a crack in them.
// The renderer draws them of the colour and opacity of their genus.
//
// The far clouds. Past the map, and over all the planet once the eye is
// higher than kFarOnlyM (where the cells of the map, thicker than the
// clouds are deep, would hold none), the clouds are one layer of blocks
// from kFarBaseM to kFarTopM over the sea level, in the chunks of the same
// ball around that height, picked by a ChunkSelection of their own with
// cells kFarPixelsShare as large. They are the CloudField's systems: a
// column is cloud where their pattern (CloudShape::system(), with few
// octaves, at a scale of some cells at least) is over the threshold that
// leaves the field's cover above it, of the genus the field gives; else
// cirrus and the like where the high pattern leaves the high cover. These
// are the systems the map's clouds lie in, seen from far, so the two agree
// where they meet and as the eye crosses kFarOnlyM. Within the map, while
// the eye is under kFarOnlyM, they are left out: the cells of the map are
// there.
//
// The weather is a pure function of the map and the time: nothing is kept
// of what is not in the sky around the eye, and what comes back into it is
// made again as it was.
#pragma once

#include "scene/deep_weather.hpp"

#include <sphorex/deep_ball.hpp>
#include <sphorex/deep_mesh.hpp>
#include <sphorex/deep_view.hpp>
#include <sphorex/work_pool.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::viewer {

template <class Ask, class Result>
class LatestOnly;  // latest_only.hpp

/// What each byte of the cells of the weather is to the eye: clouds are
/// translucent, all else empty.
[[nodiscard]] const ContentKinds& sky_kinds();

/// Is a chunk next to the one being made drawn at another level of detail
/// (one coarser or finer over it)?
using OtherLevel = std::function<bool(const ChunkKey&)>;
/// The level of detail of the chunk drawn holding a cell of the ball, if
/// one is.
using DrawnLevel = std::function<std::optional<int>(const DeepCellId&)>;

/// The faces of a chunk of the weather's ball, its heaps seen in cells of
/// its size, at the weather time of its level (DeepClouds::weather_time()
/// of `weather_days`). Empty if all its cells are air. Next to chunks drawn
/// at another level (`drawn_level`), the faces on its edge are those of its
/// clouds facing air as that level has it (see the top of this header);
/// without `drawn_level`, all are taken to be of its own. `finest`, if
/// given, is set to the finest level whose cells it was made from: it is as
/// it would be made again while their weather time is the same.
[[nodiscard]] ChunkMesh sky_chunk_mesh(const DeepBall& ball, const ChunkKey& key, const CloudShape& shape,
                                       const WeatherMap& map, double sea_radius_m, double weather_days,
                                       const DrawnLevel& drawn_level = {}, int* finest = nullptr);

/// The faces of a chunk of the weather's ball as far clouds (see the top of
/// this header): its columns, one layer each, at `frame` of `shape`'s
/// CloudField and the pattern at `weather_days`; none over `drawn`, a map
/// whose cells are drawn. Empty if all are air. Next to chunks of another
/// level (`other_level`), none on its edge: one layer at the same heights,
/// their cells meet with no step.
[[nodiscard]] ChunkMesh far_chunk_mesh(const DeepBall& ball, const ChunkKey& key, const CloudShape& shape,
                                       const clouds::CloudField::Frame& frame, double sea_radius_m,
                                       double weather_days, const WeatherMap* drawn = nullptr,
                                       const OtherLevel& other_level = {});

struct DeepCloudsOptions {
    double pixels = 20.0;  ///< the cells look at most this large
    /// Make the cells on a thread of their own (see DeepClouds::update()).
    bool in_background = true;
    /// The threads that help make the chunks, when they have nothing more
    /// urgent (the world's: DeepWorld::pool(), which must outlive the
    /// clouds); without, threads of their own (0: as many as the machine
    /// has, less one). With as many threads of their own as the world's,
    /// the clouds took half of the cores from its chunks, which at 1000 m/s
    /// were made half as fast.
    WorkPool* pool = nullptr;
    /// Their priority in it: after the chunks of the world.
    int priority = 1;
    std::size_t threads = 0;
    bool falling = true;      ///< with the rain and snow
    HeapParams heaps{};       ///< the numbers of the heaps
    /// The star and the land, for the heaps to follow the day (none: they
    /// keep their mean of a day).
    std::optional<Daylight> daylight{};
};

class DeepClouds {
public:
    /// The weather's ball is kCloudLevel levels coarser than the world's.
    static constexpr int kCloudLevel = 6;
    /// The far clouds' layer, over the sea level (m) …
    static constexpr double kFarBaseM = 2000.0;
    static constexpr double kFarTopM = 7000.0;
    /// … their cells this much of DeepCloudsOptions::pixels …
    static constexpr double kFarPixelsShare = 0.5;
    /// … their pattern this many of their cells across, at least.
    static constexpr double kFarCellsPerCloud = 3.0;
    /// … and over the planet only, without the map's, with the eye this
    /// high over the sea level (m).
    static constexpr double kFarOnlyM = 100'000.0;
    /// The cells of the map are as large as DeepCloudsOptions::pixels says
    /// with the eye this high over the sea level (m) or lower, and as the
    /// far ones (kFarPixelsShare) from kFarOnlyM up, shrinking between as
    /// the eye rises (the log of its height): so their size does not jump
    /// as the eye crosses kFarOnlyM.
    static constexpr double kNearPixelsM = 10'000.0;
    [[nodiscard]] static double map_pixels_share(double height_m);
    /// A cell is cloud from this density on (SkyCell, 0 … 255).
    static constexpr std::uint8_t kSolid = 128;
    /// A map is made again once the eye is this far from its centre (m) …
    static constexpr double kMapMoveM = WeatherMap::kHalfWidthM / 4.0;
    /// … or its time this far from the clock's (days).
    static constexpr double kMapAgeDays = 10.0 / 1440.0;
    /// The cells are made again once the eye moved this far (m) …
    static constexpr double kMoveM = 150.0;
    /// … or the weather's clock this far (days): the time the wind takes to
    /// carry the clouds a cell, at some 10 m/s.
    static constexpr double kStepDays = 6.0 / 86400.0;
    /// The weather's time of the cells of a level: in steps of kStepDays at
    /// level 0, twice as long at each level coarser, as their cells are
    /// twice as large. So a chunk is made again only when its cells would
    /// change, and the far ones, which are many, seldom.
    [[nodiscard]] static double weather_time(double weather_days, int level);

    /// `world_ball`: the deep planet's ball; `sea_radius_m`: its sea's radius.
    DeepClouds(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed, const DeepBall& world_ball,
               double sea_radius_m, const DeepCloudsOptions& options = {});
    ~DeepClouds();
    DeepClouds(const DeepClouds&) = delete;
    DeepClouds& operator=(const DeepClouds&) = delete;

    /// The cells of the sky around an eye, made at one time.
    struct Sky {
        std::uint64_t number = 0;
        std::shared_ptr<const WeatherMap> map;
        double weather_days = 0.0;
        Vec3 eye;
        /// Those with faces. A chunk not made again since the last sky has
        /// the same mesh (the same pointer).
        std::vector<std::shared_ptr<const ChunkMesh>> meshes;
        /// The heaps within kSunReachM of the eye, at the time of the cells
        /// of level 0, for the queries below.
        std::shared_ptr<const Heaps> heaps;
        std::size_t chunks = 0;  ///< picked, the far clouds' too
        /// Of them, made for this sky; the others are kept from the last
        /// (all are made again when the chunks picked change).
        std::size_t made = 0;
        double seconds = 0.0;    ///< it took to make
    };

    /// Asks for the sky around an eye, with a radian of the view this many
    /// pixels, at time `t_days` and the weather's `weather_days`, if it
    /// moved or the time went on enough since the last (or `force`), and
    /// the last is made. In the background the sky is taken by take() once
    /// made; else at once.
    void update(const Vec3& eye, double pixels_per_radian, double t_days, double weather_days, bool force = false);
    /// The sky made since it was last taken, if any; it is the one the
    /// queries below see from then on.
    [[nodiscard]] std::optional<Sky> take();
    /// How large the cells look at most from now on (DeepCloudsOptions::pixels):
    /// the next update asks for a sky with it.
    void set_pixels(double pixels) noexcept { options_.pixels = pixels; }
    /// Is a sky asked for and not taken yet?
    [[nodiscard]] bool making() const noexcept { return asked_ != taken_; }

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }
    [[nodiscard]] const CloudShape& shape() const noexcept { return *shape_; }
    /// The map of the last sky taken (null before the first).
    [[nodiscard]] const std::shared_ptr<const WeatherMap>& map() const noexcept { return map_; }
    /// The weather over a point, as the last sky taken has it (none before the first).
    [[nodiscard]] WeatherPoint weather_at(const Vec3& point) const;
    /// The column of the sky over a point.
    [[nodiscard]] SkyColumn column_at(const Vec3& point) const;
    /// What the sky holds at a point (air before the first sky).
    [[nodiscard]] std::uint8_t contents_at(const Vec3& point) const;
    /// How much of a point's surroundings is cloud, 0 … 1, as the finest
    /// level draws its blocks (sky_chunk_mesh() of level 0): 1 in a cloud's
    /// block, from the face the eye crosses on; else kNearShare of the
    /// share of the cells around its own that are, those next to it
    /// (across its edges, over and under) counting twice those next to
    /// them. So the haze the eye sees thickens as it nears a cloud (0
    /// before the first sky). Kept while the cell and the weather's time
    /// are the same.
    [[nodiscard]] double cloud_around(const Vec3& point) const;
    static constexpr double kNearShare = 0.6;
    /// Share of the sun's light (towards `sun`, unit) that the clouds let
    /// through to a point: kLeastSunlight through the thickest, which still
    /// let some light through around them.
    [[nodiscard]] double sunlight(const Vec3& point, const Vec3& sun) const;
    static constexpr double kLeastSunlight = 0.2;
    /// How far the sun is followed through the clouds (m), in steps of …
    static constexpr double kSunReachM = 40'000.0;
    static constexpr double kSunStepM = 150.0;

private:
    struct Ask {
        Vec3 eye;
        double pixels_per_radian = 1.0;
        double t_days = 0.0;
        double weather_days = 0.0;
        double pixels = 20.0;  ///< DeepCloudsOptions::pixels when asked
    };

    /// Makes the sky asked for (on the builder's thread, or the caller's).
    [[nodiscard]] Sky make(const Ask& ask);

    /// A chunk of the last sky.
    struct Made {
        int time_level = 0;  ///< the finest level it was made from
        double weather_days = 0.0;  ///< weather_time() of that level
        const WeatherMap* map = nullptr;
        std::shared_ptr<const ChunkMesh> mesh;  ///< null without faces
    };
    using MadeChunks = std::unordered_map<ChunkKey, Made>;
    /// A chunk to make, of the far clouds or of the map's.
    struct Job {
        ChunkKey key;
        bool far = false;
    };
    struct Meshed {
        ChunkMesh mesh;
        int finest = 0;  ///< sky_chunk_mesh()'s (not of the far clouds')
    };
    // The steps of make(), in order.
    /// Makes the map again, and the far clouds' field with it, if the eye
    /// or the time went too far from it.
    void renew_map(const Ask& ask);
    /// Picks the chunks around the eye, the map's and the far clouds';
    /// forgets those of the last sky where the ones picked change.
    void pick_chunks(const Ask& ask);
    /// The chunks picked, with those of `before` whose cells would not
    /// change (the far ones' until the map, and the field's time with it,
    /// changes); the others without a mesh yet, and added to `to_make`.
    [[nodiscard]] MadeChunks keep_made(const std::vector<ChunkKey>& picked, bool far, double weather_days,
                                       const MadeChunks& before, std::vector<Job>& to_make) const;
    /// The meshes of the chunks to make, in their order.
    [[nodiscard]] std::vector<Meshed> mesh_chunks(const std::vector<Job>& to_make, double weather_days) const;
    /// Calls make(i) for each i under `count`, on this thread and on those
    /// that help it (DeepCloudsOptions::pool), and returns once all are done.
    void share_out(std::size_t count, const std::function<void(std::size_t)>& make) const;

    std::shared_ptr<const clouds::CloudField> clouds_;
    std::shared_ptr<const CloudShape> shape_;
    DeepBall ball_;
    double sea_radius_m_;
    DeepCloudsOptions options_;
    // The builder's: its selection, its map and the chunks of its last sky.
    std::unique_ptr<ChunkSelection> selection_;
    std::shared_ptr<const WeatherMap> building_map_;
    MadeChunks made_;
    // The far clouds': their selection, the field at the map's time, the
    // chunks of the last sky, and whether the map's cells are left out.
    std::unique_ptr<ChunkSelection> far_selection_;
    std::shared_ptr<const clouds::CloudField::Frame> far_frame_;
    MadeChunks far_made_;
    bool far_only_ = false;
    // The caller's.
    std::shared_ptr<const WeatherMap> map_;
    std::shared_ptr<const Heaps> heaps_;
    // cloud_around()'s last cell, the weather's time it was found at, and
    // what it found.
    mutable std::optional<std::pair<DeepCellId, double>> around_cell_;
    mutable double around_ = 0.0;
    double weather_days_ = 0.0;
    std::optional<Ask> last_;
    std::optional<Sky> ready_;  ///< made at once, not taken
    std::uint64_t asked_ = 0;
    std::uint64_t taken_ = 0;
    std::unique_ptr<LatestOnly<Ask, Sky>> builder_;  ///< last: stopped first
};

}  // namespace sphorex::viewer
