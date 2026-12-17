// Sphorex Viewer — the clouds, rain and snow of a deep planet, as cells of a
// volume: made around the eye on a thread of their own, and made again as
// the eye moves and the weather changes. Free of any windowing dependency,
// like scene.hpp.
//
// The cells. Grids of kSide³ cubes around the eye, each level's twice as
// large as the one before's, from kFinestCellM: the nearest clouds in the
// finest, the farther in coarser ones, out past the WeatherMap's edge. Their
// axes are those of the plane that touches the planet under the map's
// centre, and their cells lie where whole cells of that size would, so that
// they stand still as the eye moves. Each cell holds how dense the weather
// in it is and what it is (SkyCell, from CloudShape::cells()); each column
// of a grid, the lowest and highest of its cells that hold any, so that the
// renderer passes over the rest. And each cell, how much of the sun's light
// and of the sky's the cells towards them let through to it (as light
// scattered forwards on and on gets through: kDiffusing), so that the
// renderer need not look for it: the sun moves little in the time a grid
// stands. A grid is made again when the eye has
// moved kRecentreCells of its cells from its middle, or the weather's clock
// its step (twice as long at each level), or the map changes.
//
// The weather is a pure function of the map and the time: nothing is kept
// of what is not in the sky around the eye, and what comes back into it is
// made again as it was.
#pragma once

#include "deep_weather.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sphorex::viewer {

template <class Ask, class Result>
class LatestOnly;  // latest_only.hpp

/// How much of the light the weather of each kind (SkyCell) takes per metre
/// at its densest (σ, 1/m): air; cirrus, cirrocumulus, cirrostratus,
/// altocumulus, altostratus, nimbostratus, stratocumulus, stratus, cumulus,
/// cumulonimbus; five unused; rain and snow. A cumulus hides what is behind
/// it in some 50 m of its core, a cirrus in a kilometre and more, rain in a
/// few.
inline constexpr int kSkyKinds = 18;
inline constexpr std::array<float, kSkyKinds> kSkySigma{0.0f,   0.002f, 0.004f, 0.0015f, 0.03f, 0.012f,
                                                        0.03f,  0.03f,  0.03f,  0.06f,   0.08f, 0.0f,
                                                        0.0f,   0.0f,   0.0f,   0.0f,    0.0015f, 0.004f};

/// The cells of the sky of one level around the eye.
struct CloudGrid {
    static constexpr int kSide = 128;
    /// A cell: its SkyCell, and the share of the sun's light and of the
    /// sky's that reaches it (0 to 255).
    struct Cell {
        std::uint8_t density = 0;
        std::uint8_t kind = 0;
        std::uint8_t sun = 0;
        std::uint8_t sky = 0;
    };
    /// The sun is followed in this many steps, each twice as long as the
    /// last from one cell (31 cells); the sky, straight up through the
    /// whole column.
    static constexpr int kSunSteps = 5;
    /// ¾(1 − g), g = 0.85 the mean cosine of the light scattered by a
    /// cloud's droplets: a cloud of optical depth τ lets 1 / (1 + kDiffusing·τ)
    /// of the light through (scattered forwards on and on).
    static constexpr double kDiffusing = 0.75 * (1.0 - 0.85);
    int level = 0;
    double cell_m = 0.0;
    /// Its axes: east, north and up at the map's centre.
    Vec3 east, north, up;
    /// The corner of its first cell, from the planet's centre (m).
    Vec3 corner;
    double weather_days = 0.0;  ///< of its weather
    const WeatherMap* map = nullptr;
    Vec3 sun;  ///< towards which its cells are lit (none: from all over)
    /// kSide³, x (east) the fastest, then y (north), then z (up).
    std::vector<Cell> cells;
    /// For each column (x, then y): the lowest of its cells that hold any
    /// weather and one over the highest (0 and 0 for none).
    std::vector<std::array<std::uint8_t, 2>> columns;
    std::size_t held = 0;  ///< cells that hold any

    [[nodiscard]] static std::size_t index(int x, int y, int z) noexcept {
        return (static_cast<std::size_t>(z) * kSide + static_cast<std::size_t>(y)) * kSide + static_cast<std::size_t>(x);
    }
    /// The middle of a cell, from the planet's centre.
    [[nodiscard]] Vec3 middle(int x, int y, int z) const noexcept {
        return corner + east * ((x + 0.5) * cell_m) + north * ((y + 0.5) * cell_m) + up * ((z + 0.5) * cell_m);
    }
    /// The cell at a point, if within.
    [[nodiscard]] std::optional<std::array<int, 3>> cell_at(const Vec3& point) const noexcept;
};

/// Makes the grid of a level around an eye (from the planet's centre) with
/// the map's weather at a weather time, lit by a sun (unit; zero: none), on
/// as many threads.
[[nodiscard]] CloudGrid make_cloud_grid(const CloudShape& shape, const WeatherMap& map, double sea_radius_m,
                                        const Vec3& eye, int level, double weather_days, const Vec3& sun,
                                        std::size_t threads = 1);

struct DeepCloudsOptions {
    /// Make the cells on a thread of their own (see DeepClouds::update()).
    bool in_background = true;
    std::size_t threads = 0;  ///< that make them (0: as many as the machine has, less one)
    bool falling = true;      ///< with the rain and snow
    /// The star and the land, for the heaps to follow the day (none: they
    /// keep their mean of a day).
    std::optional<Daylight> daylight{};
};

class DeepClouds {
public:
    /// Levels of grids, and the cells of the finest (m).
    static constexpr int kLevels = 7;
    static constexpr double kFinestCellM = 60.0;
    /// A grid is made again once the eye is this many of its cells from its
    /// middle …
    static constexpr int kRecentreCells = 6;
    /// A map is made again once the eye is this far from its centre (m) …
    static constexpr double kMapMoveM = WeatherMap::kHalfWidthM / 4.0;
    /// … or its time this far from the clock's (days).
    static constexpr double kMapAgeDays = 10.0 / 1440.0;
    /// The eye is looked at again once it moved this far (m) …
    static constexpr double kMoveM = 150.0;
    /// … or the weather's clock this far (days): the time the wind takes to
    /// carry the clouds a cell, at some 10 m/s.
    static constexpr double kStepDays = 6.0 / 86400.0;
    /// The weather's time of the cells of a level: in steps of kStepDays at
    /// level 0, twice as long at each level coarser, as their cells are
    /// twice as large. So a grid is made again only when its cells would
    /// change, and the coarse ones seldom.
    [[nodiscard]] static double weather_time(double weather_days, int level);

    /// `sea_radius_m`: the deep planet's sea's radius.
    DeepClouds(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed, double sea_radius_m,
               const DeepCloudsOptions& options = {});
    ~DeepClouds();
    DeepClouds(const DeepClouds&) = delete;
    DeepClouds& operator=(const DeepClouds&) = delete;

    /// The cells of the sky around an eye, made at one time.
    struct Sky {
        std::uint64_t number = 0;
        std::shared_ptr<const WeatherMap> map;
        double weather_days = 0.0;
        Vec3 eye;
        /// Finest first. A grid not made again since the last sky is the
        /// same (the same pointer).
        std::array<std::shared_ptr<const CloudGrid>, kLevels> grids;
        /// The heaps within kSunReachM of the eye, at the time of the cells
        /// of level 0, for the queries below.
        std::shared_ptr<const Heaps> heaps;
        std::size_t made = 0;    ///< grids made for this sky; the others are the last's
        double seconds = 0.0;    ///< it took to make
    };

    /// Asks for the sky around an eye, at time `t_days` and the weather's
    /// `weather_days`, if it moved or the time went on enough since the
    /// last (or `force`), and the last is made. In the background the sky is
    /// taken by take() once made; else at once.
    void update(const Vec3& eye, double t_days, double weather_days, bool force = false);
    /// The sky made since it was last taken, if any; it is the one the
    /// queries below see from then on.
    [[nodiscard]] std::optional<Sky> take();
    /// Is a sky asked for and not taken yet?
    [[nodiscard]] bool making() const noexcept { return asked_ != taken_; }

    [[nodiscard]] const CloudShape& shape() const noexcept { return *shape_; }
    /// The map of the last sky taken (null before the first).
    [[nodiscard]] const std::shared_ptr<const WeatherMap>& map() const noexcept { return map_; }
    /// The weather over a point, as the last sky taken has it (none before the first).
    [[nodiscard]] WeatherPoint weather_at(const Vec3& point) const;
    /// The column of the sky over a point.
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
        double t_days = 0.0;
        double weather_days = 0.0;
    };

    /// Makes the sky asked for (on the builder's thread, or the caller's).
    [[nodiscard]] Sky make(const Ask& ask);

    std::shared_ptr<const clouds::CloudField> clouds_;
    std::shared_ptr<const CloudShape> shape_;
    double sea_radius_m_;
    DeepCloudsOptions options_;
    // The builder's: its map and the grids of its last sky.
    std::shared_ptr<const WeatherMap> building_map_;
    std::array<std::shared_ptr<const CloudGrid>, kLevels> built_{};
    // The caller's.
    std::shared_ptr<const WeatherMap> map_;
    std::shared_ptr<const Heaps> heaps_;
    double weather_days_ = 0.0;
    std::optional<Ask> last_;
    std::optional<Sky> ready_;  ///< made at once, not taken
    std::uint64_t asked_ = 0;
    std::uint64_t taken_ = 0;
    std::unique_ptr<LatestOnly<Ask, Sky>> builder_;  ///< last: stopped first
};

}  // namespace sphorex::viewer
