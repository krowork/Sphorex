// Sphorex Viewer — the weather of a deep planet as cells: its clouds, rain
// and snow, from the clouds of its climate (clouds::CloudField), in cells
// some tens of metres across. Free of any windowing dependency.
//
//  * WeatherMap. The CloudField at one time, sampled on a square grid of
//    the plane that touches the planet under the eye, some hundreds of
//    kilometres across: the air of each place, how much of its sky its
//    clouds cover, their bases (the lifting condensation level of its air)
//    and the tops of the deepest, their genera, rain and wind, and the high
//    ice clouds over them. The single clouds are drawn here, not taken from
//    the CloudField: the cover is that of the systems (the share the single
//    clouds of the heaps leave them, CloudGenera::small_share()). Over land
//    the heaps follow the day: the ground the star warms makes the
//    thermals, so they are few and shallow in the morning, many and deep in
//    the afternoon and gone at night (Daylight). Between its points it is
//    interpolated, the heights and genera weighted by the cover, so that a
//    clear point does not pull a cloud's base down. Past its edge the sky
//    is clear. The CloudField is linear within each triangle of its mesh,
//    some 200 km across, so where its genera change the line between them
//    would be straight there, bent at the triangles' edges: it is read a
//    little away from each place (field_place()), and the line is frayed
//    as a front is.
//  * CloudShape. Within the map's clouds it draws single ones. They lie
//    in systems some tens of kilometres across, the same the far clouds
//    draw from orbit (deep_clouds.hpp): seeded noise, a point being in one
//    where the noise is above the threshold that leaves the CloudField's
//    cover above it (WeatherPoint::system_cover); seen closer, the noise
//    has more octaves, so their edges are finer, but they are the same.
//    The layers fill their systems, each from a flat base, thinning from
//    its middle to its edges (the sheets less). The heaps (cumulus,
//    cumulonimbus) are clouds of rising air (HeapField, deep_heaps.hpp)
//    that rise only within the systems, packed so as to cover the map's
//    share of the sky. The noise drifts with
//    the map's wind, and every kLifetimeHours a new pattern forms while the
//    old one dissolves (two patterns half a lifetime apart are blended), so
//    the clouds move and change without jumping. Under the heaps that
//    rain, the cores of the ripples that rain and all of the sheets that
//    do, the rain (or snow, in cold air) falls to the ground.
//
// Nothing is kept of what is not seen: the same seed, map and time give the
// same clouds, so the cells of a place are made again, the same, when the
// eye comes back to it.
#pragma once

#include "scene/deep_heaps.hpp"

#include <sphorex/clouds.hpp>
#include <sphorex/terrain/noise.hpp>
#include <sphorex/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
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

/// Where the CloudField is read for the clouds over a direction (unit): as
/// far as kFieldWarpM away from it (some third of that, mostly), by a noise
/// some kFieldWarpScaleM across and finer (see the top of this header). The far clouds read it there
/// too.
[[nodiscard]] Vec3 field_place(const Vec3& dir, double sea_radius_m);
inline constexpr double kFieldWarpM = 120'000.0;
inline constexpr double kFieldWarpScaleM = 120'000.0;
/// Within the map's cells, the genera are frayed by a noise some
/// kGenusFrayM across, moving the line between them as much as kGenusFray
/// of a cell (WeatherMap::at()).
inline constexpr double kGenusFrayM = 3'000.0;
inline constexpr double kGenusFray = 0.8;

/// The weather at a point of a WeatherMap: heights in metres over the sea
/// level.
struct WeatherPoint {
    double cover = 0.0;  ///< share of the sky under clouds (0 … 1)
    /// Share of the sky under the systems of its clouds: the CloudField's
    /// cover at the point. The clouds lie where the systems' pattern
    /// (CloudShape::system()) is over the threshold that leaves it above,
    /// as the far clouds do, seen from far.
    double system_cover = 0.0;
    double base_m = 0.0;
    double top_m = 0.0;  ///< of their cores
    clouds::CloudGenus genus = clouds::CloudGenus::None;
    double high_cover = 0.0;
    double high_system_cover = 0.0;
    double high_base_m = 0.0;
    double high_top_m = 0.0;
    clouds::CloudGenus high_genus = clouds::CloudGenus::None;
    double rain_mm_day = 0.0;  ///< in the cores of its clouds
    bool snow = false;         ///< what falls is snow
    double ground_m = 0.0;     ///< the ground around, its mean over hundreds of kilometres
    Vec3 wind;                 ///< of the clouds (m/s, tangent)
    /// How much the ground warms the air now, over its mean of a day: 1
    /// over the sea, from 0 at night to some 2 or 3 in the afternoon over
    /// land.
    double heating = 1.0;
};

/// The star over the planet and its land, for the heaps to follow the day.
/// The ground warms the air as the star is high over it, and the air keeps
/// the warmth for some hours (kHeatingHours): over land the heaps are as
/// many as that warmth, over its mean of a day, says, and as deep as its
/// root over kFullHeating (all of it from there); the sea does not change
/// from day to night.
struct Daylight {
    std::function<Vec3(double t_days)> star;  ///< unit direction to it, in the planet's frame
    double day_days = 1.0;                    ///< its solar day
    std::function<bool(const Vec3& dir)> land;
    static constexpr double kHeatingHours = 2.0;
    static constexpr double kFullHeating = 1.5;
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
    /// this radius (m); the heaps follow the day if `daylight` is given.
    WeatherMap(const clouds::CloudField& clouds, const Vec3& centre, double sea_radius_m, double t_days,
               double weather_days, const Daylight* daylight = nullptr);

    [[nodiscard]] const Vec3& centre() const noexcept { return centre_; }
    [[nodiscard]] double t_days() const noexcept { return t_days_; }
    [[nodiscard]] double weather_days() const noexcept { return weather_days_; }
    /// Angle from the centre (radians) within which a direction is on the map.
    [[nodiscard]] double reach() const noexcept { return reach_; }
    /// Is a direction (need not be unit) on the map?
    [[nodiscard]] bool covers(const Vec3& dir) const {
        double x = 0.0, y = 0.0;
        return place(dir, x, y);
    }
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

/// A cell of the sky's volume: what it holds (its kind: a cloud's genus,
/// clouds::CloudGenus, 1 … 10, or kRainKind or kSnowKind; 0 for air) and
/// how dense it is, from 0 to its kind's most (255).
struct SkyCell {
    std::uint8_t density = 0;
    std::uint8_t kind = 0;
};
inline constexpr std::uint8_t kRainKind = 16;
inline constexpr std::uint8_t kSnowKind = 17;

class CloudShape {
public:
    /// A new pattern forms, and the old one dissolves, in this.
    static constexpr double kLifetimeHours = 1.0;
    /// The pattern's scales start at this (m) …
    static constexpr double kCloudM = 1800.0;
    /// … and its systems, where the clouds of a layer and the heaps lie,
    /// are of this one: each thins from its middle to its edge …
    static constexpr double kSystemM = 24'000.0;
    /// … and the high clouds are of this one, thinner.
    static constexpr double kHighCloudM = 5000.0;
    /// The thinnest a layer is (m).
    static constexpr double kThinnestM = 200.0;
    /// The least cover of the map that makes clouds.
    static constexpr double kMinCover = 0.03;
    /// A cloud thins over this much of the noise from its threshold (its
    /// edge) in …
    static constexpr double kEdge = 0.25;
    /// … and the rain falls from this far into it (0 … 1), and from all of
    /// a sheet.
    static constexpr double kRainCore = 0.45;
    /// It reaches this far under the ground around (m), where the cells of
    /// the ground hide it.
    static constexpr double kRainUnderGroundM = HeapField::kRainUnderGroundM;

    /// `seed`: the planet's; `falling`: with the rain and snow; `heaps`: the
    /// numbers of the heaps (HeapField's).
    CloudShape(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed, bool falling = true,
               const HeapParams& heaps = {});

    [[nodiscard]] const clouds::CloudField& clouds() const noexcept { return *clouds_; }
    /// The highest a cloud reaches (m over the sea level).
    [[nodiscard]] double ceiling_m() const noexcept;

    /// The column of the sky towards a unit direction, on a planet whose sea
    /// has this radius, with the map's weather and the pattern at
    /// `weather_days`. `detail`: the octaves of the noise (fewer for coarse
    /// cells, 1 … kOctaves). `heaps`: those around, at that time and for
    /// cells of that detail (near()); found for the column if not given or
    /// not holding it.
    [[nodiscard]] SkyColumn column(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days,
                                   int detail = kOctaves, const Heaps* heaps = nullptr) const;
    /// The cells of the sky over a direction, at `points` (each over it, or
    /// about: their heights are theirs), as column() has it, how dense each
    /// is: a heap is densest in the middle of its bubbles and thins to their
    /// edges, and over its base the first hundred metres or so, as the water
    /// that condenses in rising air grows with its height; a layer is
    /// densest in its middle and thins to its top, its base and its edges;
    /// the rain as it is heavy. The edges are frayed by a noise some
    /// kFrayM across (or two cells, if larger), which drifts with the
    /// clouds. `cell_m`: the cells' size.
    void cells(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days, int detail,
               const Heaps& heaps, double cell_m, std::span<const Vec3> points, std::span<SkyCell> out) const;
    static constexpr double kFrayM = 150.0;
    /// How much the noise moves the edges, in the share of a cloud's depth
    /// into it …
    static constexpr double kFray = 0.25;
    /// … and how far into it a cell is at its densest (0 … 1).
    static constexpr double kDenseIn = 0.35;
    /// The water of a heap grows over its base for this far (m).
    static constexpr double kCondensingM = 150.0;
    /// Rain this heavy (mm a day, in the cores) is at its densest.
    static constexpr double kHeavyRainMmDay = 60.0;

    /// The heaps within `radius_m` of a direction, for columns at a weather
    /// time in cells `cell_m` across (0: the finest).
    [[nodiscard]] Heaps heaps_near(const WeatherMap& map, const Vec3& dir, double radius_m, double sea_radius_m,
                                   double weather_days, double cell_m = 0.0) const;
    [[nodiscard]] const HeapField& heap_field() const noexcept { return heaps_; }
    static constexpr int kOctaves = 4;

    /// The noise of a pattern (0: the clouds, 1: the high ones) towards a
    /// direction at a weather time, drifting with a wind (m/s), about −1 … 1
    /// and as spread whatever the blend. `scale_m` > 0: the clouds' at that
    /// scale (kCloudM otherwise). It may change from place to place: the
    /// patterns of fixed scales half an octave apart are blended, as one
    /// scaled from the planet's centre would be sheared where it changes.
    [[nodiscard]] double pattern(const Vec3& dir, double sea_radius_m, double weather_days, const Vec3& wind,
                                 int layer, int detail, double scale_m = 0.0) const;
    /// Threshold of the pattern that leaves a share `cover` above it, and the
    /// most it reaches.
    [[nodiscard]] double threshold(double cover) const;
    [[nodiscard]] double highest() const noexcept { return quantile_.back(); }
    /// The pattern of the systems of the clouds (layer 0) or of the high
    /// ones (1), of `detail` octaves: a place is in one where it is over the
    /// threshold of its system cover (WeatherPoint::system_cover). The far
    /// clouds take it at a scale of at least kSystemM (`scale_m`), with
    /// fewer octaves: the same systems, seen from far.
    [[nodiscard]] double system(const Vec3& dir, double sea_radius_m, double weather_days, const Vec3& wind, int layer,
                                int detail, double scale_m = kSystemM) const {
        return pattern(dir, sea_radius_m, weather_days, wind, layer, detail, scale_m);
    }

private:
    std::shared_ptr<const clouds::CloudField> clouds_;
    terrain::GradientNoise noise_;
    bool falling_ = true;
    std::vector<double> quantile_;  ///< sorted samples of the pattern
    HeapField heaps_;

    /// What a column of the sky is made of, before column() lays it out.
    struct Parts {
        WeatherPoint place;
        SkyColumn::Run layer{};  ///< of noise (no contents: none)
        double layer_core = 0.0;   ///< how far into its cloud (0 … 1)
        bool sheet = false;
        Heaps::Column heap;
        bool rains = false;
        double rain_from_m = 0.0;
        bool snow = false;
        SkyColumn::Run high{};
        double high_core = 0.0;
        /// The lowest of the clouds that rain, where the rain begins.
        [[nodiscard]] double cloud_from_m() const;
    };
    [[nodiscard]] Parts parts(const WeatherMap& map, const Vec3& dir, double sea_radius_m, double weather_days,
                              int detail, const Heaps* heaps) const;

    /// One pattern of a fixed scale, numbered `id`, at a weather time.
    [[nodiscard]] double drifting(const Vec3& place, double weather_days, const Vec3& wind, double scale_m, int id,
                                  int detail) const;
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
