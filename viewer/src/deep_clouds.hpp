// Sphorex Viewer — the clouds, rain and snow of a deep planet, as cells:
// made around the eye on a thread of their own, the whole sky at once, and
// made again as the eye moves and the weather changes. Free of any windowing
// dependency, like scene.hpp.
//
// The cells. A DeepBall of its own, kCloudLevel levels coarser than the
// world's (cells of some 58 m on the Earth), chunked as the world's and
// picked by a ChunkSelection all around the eye, out to the edge of the
// WeatherMap, coarser with distance. Chunks that cannot hold weather (under
// the sea level, over CloudShape::ceiling_m(), off the map) are passed over.
// Each chunk's cells are those of the SkyColumn of each of its columns
// (deep_weather.hpp), and its faces are those of build_chunk_mesh(), all
// translucent, between cells of different contents; none on the edges
// between chunks of different levels.
//
// The weather is a pure function of the map and the time: nothing is kept
// of what is not in the sky around the eye, and what comes back into it is
// made again as it was.
#pragma once

#include "deep_weather.hpp"

#include <sphorex/deep_ball.hpp>
#include <sphorex/deep_mesh.hpp>
#include <sphorex/deep_view.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace sphorex::viewer {

template <class Ask, class Result>
class LatestOnly;  // latest_only.hpp

/// What each byte of the cells of the weather is to the eye: clouds, rain
/// and snow are translucent, all else empty.
[[nodiscard]] const ContentKinds& sky_kinds();

/// Is a chunk next to the one being made drawn at another level of detail
/// (one coarser or finer over it)?
using OtherLevel = std::function<bool(const ChunkKey&)>;

/// The faces of a chunk of the weather's ball. Empty if all its cells are air.
/// Next to chunks of another level (`other_level`), it has no faces on its
/// edge: its cells and theirs are not alike, and a face between them would
/// stand within a cloud, seen through it.
[[nodiscard]] ChunkMesh sky_chunk_mesh(const DeepBall& ball, const ChunkKey& key, const CloudShape& shape,
                                       const WeatherMap& map, double sea_radius_m, double weather_days,
                                       const OtherLevel& other_level = {});

struct DeepCloudsOptions {
    double pixels = 20.0;  ///< the cells look at most this large
    /// Make the cells on a thread of their own (see DeepClouds::update()).
    bool in_background = true;
    std::size_t threads = 0;  ///< that make the chunks (0: as many as the machine has, less one)
    bool falling = true;      ///< with the rain and snow
};

class DeepClouds {
public:
    /// The weather's ball is kCloudLevel levels coarser than the world's.
    static constexpr int kCloudLevel = 6;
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
        std::size_t chunks = 0;  ///< picked
        /// Of them, made for this sky; the others are kept from the last
        /// (all are made again when the chunks picked change).
        std::size_t made = 0;
        double seconds = 0.0;    ///< it took to make
    };

    /// Asks for the sky around an eye, at time `t_days` and the weather's
    /// `weather_days`, if it moved or the time went on enough since the
    /// last (or `force`), and the last is made. In the background the sky is
    /// taken by take() once made; else at once.
    void update(const Vec3& eye, double pixels_per_radian, double t_days, double weather_days, bool force = false);
    /// The sky made since it was last taken, if any; it is the one the
    /// queries below see from then on.
    [[nodiscard]] std::optional<Sky> take();
    /// Is a sky asked for and not taken yet?
    [[nodiscard]] bool making() const noexcept { return asked_ != taken_; }

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }
    [[nodiscard]] const CloudShape& shape() const noexcept { return *shape_; }
    /// The map of the last sky taken (null before the first).
    [[nodiscard]] const std::shared_ptr<const WeatherMap>& map() const noexcept { return map_; }
    /// The weather over a point, as the last sky taken has it (none before the first).
    [[nodiscard]] WeatherPoint weather_at(const Vec3& point) const;
    /// The column of the sky over a point, as its cells have it.
    [[nodiscard]] SkyColumn column_at(const Vec3& point) const;
    /// What the sky holds at a point (air before the first sky).
    [[nodiscard]] std::uint8_t contents_at(const Vec3& point) const;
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
    };

    /// Makes the sky asked for (on the builder's thread, or the caller's).
    [[nodiscard]] Sky make(const Ask& ask);

    std::shared_ptr<const clouds::CloudField> clouds_;
    std::shared_ptr<const CloudShape> shape_;
    DeepBall ball_;
    double sea_radius_m_;
    DeepCloudsOptions options_;
    // The builder's: its selection, its map and the chunks of its last sky.
    struct Made {
        double weather_days = 0.0;
        const WeatherMap* map = nullptr;
        std::shared_ptr<const ChunkMesh> mesh;  ///< null without faces
    };
    std::unique_ptr<ChunkSelection> selection_;
    std::shared_ptr<const WeatherMap> building_map_;
    std::unordered_map<ChunkKey, Made> made_;
    // The caller's.
    std::shared_ptr<const WeatherMap> map_;
    double weather_days_ = 0.0;
    std::optional<Ask> last_;
    std::optional<Sky> ready_;  ///< made at once, not taken
    std::uint64_t asked_ = 0;
    std::uint64_t taken_ = 0;
    std::unique_ptr<LatestOnly<Ask, Sky>> builder_;  ///< last: stopped first
};

}  // namespace sphorex::viewer
