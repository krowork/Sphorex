// Sphorex Viewer — the weather of a deep planet as cells: its clouds, rain
// and snow, from the clouds of its climate (clouds::CloudField), in cells
// some tens of metres across. Free of any windowing dependency, like
// scene.hpp.
//
//  * WeatherMap. The CloudField at one time, sampled on a square grid of
//    the plane that touches the planet under the eye, some hundreds of
//    kilometres across: where its clouds cover the sky and how much, their
//    bases and tops, genera, rain and wind, and the high ice clouds over
//    them; the cover of the heaps is the share of the sky their single
//    clouds take (CloudGenera::small_share()), which leave gaps between
//    them even where their systems fill it. Between its points it is
//    interpolated, the heights and genera
//    weighted by the cover, so that a clear point does not pull a cloud's
//    base down. Past its edge the sky is clear.
//  * CloudShape. The map's clouds are those of the model, hundreds of
//    kilometres across. Within them it draws single clouds a kilometre or
//    two across, from seeded noise: a point is cloudy where the noise is
//    above the threshold that leaves the map's cover above it, as
//    CloudField does. Heaps (cumulus and its kin) rise from a flat base to
//    a peak, as high as the map's top in their cores; sheets are of an even
//    depth. The noise drifts with the map's wind, and every kLifetimeHours
//    a new pattern forms while the old one dissolves (two patterns half a
//    lifetime apart are blended), so the clouds move and change without
//    jumping. Under the cores of the heaps that rain, and all under the
//    sheets that do, the rain (or snow, in cold air) falls to the ground.
//
// Nothing is kept of what is not seen: the same seed, map and time give the
// same clouds, so the cells of a place are made again, the same, when the
// eye comes back to it.
#pragma once

#include <sphorex/clouds.hpp>
#include <sphorex/terrain/noise.hpp>
#include <sphorex/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace sphorex::viewer {

/// What the cells of the weather hold, past the terrain's materials
/// (terrain::DeepMaterial, under 32).
enum class SkyContents : std::uint8_t {
    Air = 0,
    /// Clouds of a genus: kCloud + its number (clouds::CloudGenus).
    Cloud = 32,
    Rain = 48,
    Snow = 49,
};
[[nodiscard]] constexpr std::uint8_t cloud_contents(clouds::CloudGenus genus) noexcept {
    return static_cast<std::uint8_t>(static_cast<std::uint8_t>(SkyContents::Cloud) + static_cast<std::uint8_t>(genus));
}
[[nodiscard]] constexpr bool is_cloud(std::uint8_t contents) noexcept {
    return contents > static_cast<std::uint8_t>(SkyContents::Cloud) &&
           contents < static_cast<std::uint8_t>(SkyContents::Cloud) + clouds::kCloudGenusCount;
}
[[nodiscard]] constexpr bool is_falling(std::uint8_t contents) noexcept {
    return contents == static_cast<std::uint8_t>(SkyContents::Rain) ||
           contents == static_cast<std::uint8_t>(SkyContents::Snow);
}

/// The weather at a point of a WeatherMap: heights in metres over the sea
/// level.
struct WeatherPoint {
    double cover = 0.0;  ///< share of the sky under clouds (0 … 1)
    double base_m = 0.0;
    double top_m = 0.0;  ///< of their cores
    clouds::CloudGenus genus = clouds::CloudGenus::None;
    double high_cover = 0.0;
    double high_base_m = 0.0;
    double high_top_m = 0.0;
    clouds::CloudGenus high_genus = clouds::CloudGenus::None;
    double rain_mm_day = 0.0;  ///< in the cores of its clouds
    bool snow = false;         ///< what falls is snow
    double ground_m = 0.0;     ///< the ground around, its mean over hundreds of kilometres
    Vec3 wind;                 ///< of the clouds (m/s, tangent)
};

class WeatherMap {
public:
    /// Points on each side of the map, and the distance between them (m).
    static constexpr int kPoints = 101;
    static constexpr double kSpacingM = 4000.0;
    /// From its centre to its edges (m).
    static constexpr double kHalfWidthM = 0.5 * (kPoints - 1) * kSpacingM;

    /// The clouds at time `t_days` (their pattern at `weather_days`), around
    /// `centre` (a direction, need not be unit) on a planet whose sea has
    /// this radius (m).
    WeatherMap(const clouds::CloudField& clouds, const Vec3& centre, double sea_radius_m, double t_days,
               double weather_days);

    [[nodiscard]] const Vec3& centre() const noexcept { return centre_; }
    [[nodiscard]] double t_days() const noexcept { return t_days_; }
    [[nodiscard]] double weather_days() const noexcept { return weather_days_; }
    /// Angle from the centre (radians) within which a direction is on the map.
    [[nodiscard]] double reach() const noexcept { return reach_; }
    /// The weather towards a direction (need not be unit); clear off the map.
    [[nodiscard]] WeatherPoint at(const Vec3& dir) const;
    /// The mean cover of the sky within `radius_m` of a direction, of the
    /// clouds and of the high ones.
    [[nodiscard]] std::array<double, 2> mean_cover(const Vec3& dir, double radius_m) const;

private:
    [[nodiscard]] static std::size_t index(int x, int y) noexcept {
        return static_cast<std::size_t>(y) * kPoints + static_cast<std::size_t>(x);
    }
    /// Where a direction falls on the map, in points from its corner; false off it.
    [[nodiscard]] bool place(const Vec3& dir, double& x, double& y) const;

    Vec3 centre_;
    Vec3 east_, north_;
    double sea_radius_m_ = 0.0;
    double t_days_ = 0.0;
    double weather_days_ = 0.0;
    double reach_ = 0.0;
    std::vector<WeatherPoint> points_;  ///< row (north) by row, kPoints × kPoints
};

/// What a column of the sky holds, by height over the sea level (m): runs
/// [from, to) of one contents each, from the lowest up; none is empty.
struct SkyColumn {
    struct Run {
        double from_m = 0.0;
        double to_m = 0.0;
        std::uint8_t contents = 0;
    };
    std::array<Run, 3> runs{};  ///< falling, clouds, high clouds (as many as `count`)
    std::size_t count = 0;

    /// What is at a height.
    [[nodiscard]] std::uint8_t at(double height_m) const noexcept {
        for (std::size_t i = 0; i < count; ++i) {
            if (height_m >= runs[i].from_m && height_m < runs[i].to_m) return runs[i].contents;
        }
        return 0;
    }
    [[nodiscard]] double lowest_m() const noexcept { return count > 0 ? runs[0].from_m : 0.0; }
    [[nodiscard]] double highest_m() const noexcept { return count > 0 ? runs[count - 1].to_m : 0.0; }
};

class CloudShape {
public:
    /// A new pattern forms, and the old one dissolves, in this.
    static constexpr double kLifetimeHours = 1.0;
    /// The single clouds are about this large (m) …
    static constexpr double kCloudM = 1800.0;
    /// … and the high ones, which are thinner and wider.
    static constexpr double kHighCloudM = 5000.0;
    /// The least cover of the map that makes clouds.
    static constexpr double kMinCover = 0.03;
    /// The rain falls from this far into the cores of the heaps (of the
    /// noise over its threshold, 0 … 1), and from all of a sheet.
    static constexpr double kRainCore = 0.45;
    /// The octaves of the pattern that tell where the heaps rain.
    static constexpr int kRainDetail = 2;
    /// It reaches this far under the ground around (m), where the cells of
    /// the ground hide it.
    static constexpr double kRainUnderGroundM = 1500.0;

    /// `seed`: the planet's; `falling`: with the rain and snow.
    CloudShape(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed, bool falling = true);

    [[nodiscard]] const clouds::CloudField& clouds() const noexcept { return *clouds_; }
    /// The highest a cloud reaches (m over the sea level).
    [[nodiscard]] double ceiling_m() const noexcept;

    /// The column of the sky towards a unit direction, on a planet whose sea
    /// has this radius, with the map's weather and the pattern at
    /// `weather_days`. `detail`: the octaves of the noise (fewer for coarse
    /// cells, 1 … kOctaves).
    [[nodiscard]] SkyColumn column(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days,
                                   int detail = kOctaves) const;
    static constexpr int kOctaves = 4;

    /// The noise of a pattern (0: the clouds, 1: the high ones) towards a
    /// direction at a weather time, drifting with a wind (m/s), about −1 … 1
    /// and as spread whatever the blend.
    [[nodiscard]] double pattern(const Vec3& dir, double sea_radius_m, double weather_days, const Vec3& wind,
                                 int layer, int detail) const;
    /// Threshold of the pattern that leaves a share `cover` above it, and the
    /// most it reaches.
    [[nodiscard]] double threshold(double cover) const;
    [[nodiscard]] double highest() const noexcept { return quantile_.back(); }

private:
    std::shared_ptr<const clouds::CloudField> clouds_;
    terrain::GradientNoise noise_;
    bool falling_ = true;
    std::vector<double> quantile_;  ///< sorted samples of the pattern
};

/// The rain or snow falling around an eye, as short streaks: each from its
/// head to its tail, relative to the eye. They are fixed to the world, not to
/// the eye, in a box kFallingBoxM wide around it that they wrap around in, and
/// fall with the wind at `time_s` (seconds, any clock). As many as the rain is
/// hard (mm a day); none for contents that do not fall.
struct FallingStreak {
    Vec3 head;
    Vec3 tail;
};
inline constexpr double kFallingBoxM = 40.0;
[[nodiscard]] std::vector<FallingStreak> falling_streaks(const Vec3& eye, std::uint8_t contents, double mm_day,
                                                         const Vec3& wind, double time_s);

}  // namespace sphorex::viewer
