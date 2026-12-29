// Sphorex Viewer — the map of the ground around the eye, shown in a corner of
// the window on the surface and in the isometric view (minimap_draw.hpp).
//
// It is a picture of the terrain seen straight from above, the north up:
// each pixel has the colour that the theme gives to the top of the ground
// there, in the season it is, under its snow, shaded by its slopes as if lit
// from the north-west; or that of the water over it, darker the deeper. It is
// asked of the terrain, not of the chunks: it is there whichever are loaded,
// and shows neither the edits nor what stands on the ground.
//
// The picture reaches farther than what is shown of it, so that while the eye
// moves and turns only the part shown changes. It is made again, on a thread
// of its own, once the eye nears its edge or something else it is made from
// changes; meanwhile the last one is shown. Free of any windowing dependency.
#pragma once

#include "scene/latest_only.hpp"
#include "scene/seasons.hpp"
#include "scene/theme.hpp"

#include <sphorex/terrain.hpp>
#include <sphorex/work_pool.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sphorex::viewer {

/// The colours of a theme for the map: of every number a cell may hold, all
/// the year and in each season (kSeasonNames).
struct MinimapColors {
    using Color = std::array<float, 3>;
    std::array<Color, 256> all_year{};
    std::array<std::array<Color, 256>, 4> seasons{};

    explicit MinimapColors(const Theme& theme);
};

/// What a picture is made from.
struct MinimapAsk {
    std::shared_ptr<const terrain::DeepTerrain> terrain;
    std::shared_ptr<const MinimapColors> colors;
    std::shared_ptr<const SeasonMap> seasons;  ///< null: the colours of all the year, without snow
    bool snow = true;                          ///< with the snow of the season
    double t_days = 0.0;
    Vec3 place{0.0, 0.0, 1.0};  ///< its middle (a unit direction)
    double half_m = 0.0;        ///< from its middle to its sides
};

struct MinimapImage {
    static constexpr int kSide = 320;  ///< pixels

    Vec3 place, east, north;  ///< its middle, and the ways to its right and up
    double half = 0.0;        ///< from its middle to its sides, in radii of the planet
    /// Red, green, blue and opacity, from the north-west corner row by row.
    /// The pixels at its edge are clear, so that nothing shows past them.
    std::vector<std::uint8_t> texels;

    /// Where a direction is on it, from the left and from the top: within 0
    /// and 1 inside. None if it is on the other side of the planet.
    [[nodiscard]] std::optional<std::array<double, 2>> at(const Vec3& dir) const;
};

/// Makes a picture, with the help of the threads of `pool` (null: none); stops
/// half way, with what it has, once `stop` is set.
[[nodiscard]] MinimapImage paint_minimap(const MinimapAsk& ask, const std::atomic<bool>& stop,
                                         WorkPool* pool = nullptr);

class Minimap {
public:
    /// What is shown on the surface: this far around the eye (m).
    static constexpr double kSurfaceM = 500.0;
    /// How much farther than what is shown its picture reaches, and how much
    /// of what is shown the eye moves before another is made.
    static constexpr double kReach = 1.5;
    static constexpr double kMoved = 0.3;
    /// Times of the year its seasons are taken at.
    static constexpr double kSeasonSteps = 72.0;
    /// Threads that help to make it, at a low priority.
    static constexpr std::size_t kHelpers = 4;

    Minimap();
    ~Minimap();
    Minimap(const Minimap&) = delete;
    Minimap& operator=(const Minimap&) = delete;

    /// How far around the place looked at to show from the isometric view,
    /// `distance_m` away: kSurfaceM times a power of two, about that. It stays
    /// at `shown_m` until that is clearly too much or too little.
    [[nodiscard]] static double radius_from(double distance_m, double shown_m);

    /// Shows `radius_m` around `now.place` (its half_m is not read), asking
    /// for another picture if the last asked for does not do, and takes the
    /// one made, if any.
    void show(MinimapAsk now, double radius_m);

    /// The last picture made (null: none yet), and how many have been.
    [[nodiscard]] const MinimapImage* image() const noexcept { return image_ ? &*image_ : nullptr; }
    [[nodiscard]] std::uint64_t made() const noexcept { return made_; }
    /// Whether that is the last asked for.
    [[nodiscard]] bool settled() const noexcept { return made_ == asked_; }
    [[nodiscard]] double radius_m() const noexcept { return radius_m_; }

private:
    [[nodiscard]] bool does(const MinimapAsk& now, double radius_m) const;

    MinimapAsk last_;  ///< asked for
    std::uint64_t ice_ = 0;  ///< SeaIce::version() then
    double radius_m_ = 0.0;
    std::optional<MinimapImage> image_;
    std::uint64_t asked_ = 0, made_ = 0;
    std::atomic<bool> stop_{false};
    WorkPool pool_;
    LatestOnly<MinimapAsk, MinimapImage> painter_;  ///< last: its thread uses those
};

}  // namespace sphorex::viewer
