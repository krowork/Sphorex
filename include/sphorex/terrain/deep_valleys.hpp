// Sphorex terrain — the valleys that water cuts into the ground of a
// DeepTerrain, and the gullies down their sides.
//
// Noise makes hollows that lead nowhere; water makes valleys that run down
// into each other to the sea. They are made in two scales:
//   * The valleys. The long waves of the ground (long_wave_m()) are taken at
//     the nodes of a grid some spacing_km apart, on the six faces of a cube
//     seen from its centre, and water runs over them (carve_valleys()): a
//     flood from the sea finds the way down from every node, the land
//     upstream of each is added up, and every node is lowered towards the one
//     it drains to, the more the more land it drains (the stream power law,
//     solved downstream first, so that no step is too long). Hollows are
//     filled, but the deep ones, which stay for the lakes. The nodes are
//     kept, in tiles, where there is land or shallow sea, and the ground
//     between them is a cubic B-spline of theirs: smooth, so its slope is
//     too. Near the edge of a face the faces that meet there are blended.
//   * The gullies. A function of the place alone, from the slope there:
//     octaves of furrows down the slope, each half as wide as the one before
//     and down the slope that it left, so that they branch. They are made of
//     stripes of cosine around points scattered one in each cell of a cubic
//     lattice, blended.
// The rest of the ground's short waves are lower over them (rough). Under a
// shallow sea all this fades out into the ground without valleys (share).
#pragma once

#include "sphorex/progress.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::terrain {

class DeepTerrain;

struct DeepValleyParams {
    /// Spacing of the nodes the water runs over (km). > 0.
    double spacing_km = 2.25;
    /// How deep the water cuts: 0, not at all (it only fills the hollows). ≥ 0.
    double cut = 1.5;
    /// Depth of a gully over its width. In [0, 0.2].
    double gullies = 0.12;
    /// The short waves of the ground's detail are this many times as high in
    /// the mountains, over the gullies (out of them, half as high). In [0, 1].
    double rough = 0.15;

    friend bool operator==(const DeepValleyParams&, const DeepValleyParams&) = default;
};

/// The valleys of a planet. Never changes once made: its functions may be
/// called from several threads.
class DeepValleys {
public:
    /// Nodes on the side of a tile.
    static constexpr int kTile = 64;
    static constexpr std::size_t kTileNodes = std::size_t{kTile} * kTile;
    /// A tile that is not kept.
    static constexpr std::uint32_t kNoTile = 0xffffffffu;
    /// Octaves of gullies.
    static constexpr int kGullies = 6;
    /// The ground of the nodes, as they are kept: kLowestM + kStepM·v.
    static constexpr double kLowestM = -400.0;
    static constexpr double kStepM = 0.25;
    /// The valleys fade out where the ground is this far under the sea (m):
    /// all there at the first, none at the second.
    static constexpr double kShoreM = -20.0;
    static constexpr double kGoneM = -300.0;
    /// The hollows left for lakes are at least this deep (m): with 400, lakes
    /// take some 2.5% of the land of the Earth of the defaults; with 40, 8%.
    static constexpr double kLakeM = 400.0;
    /// No node.
    static constexpr std::uint32_t kNoNode = 0xffffffffu;

    /// The nodes: `tiles` tiles on the side of each face; for each tile of
    /// each face, row by row, its place in `heights` (in tiles), or kNoTile;
    /// and the ground at the nodes of the tiles kept. Throws
    /// std::invalid_argument if they do not fit together.
    DeepValleys(const DeepValleyParams& params, double sea_radius_m, int tiles, std::vector<std::uint32_t> slots,
                std::vector<std::uint16_t> heights, std::uint64_t seed);

    [[nodiscard]] const DeepValleyParams& params() const noexcept { return params_; }
    /// What they are and from what, in a line, for DeepEdits' ball.info.
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] std::size_t node_count() const noexcept { return heights_.size(); }
    [[nodiscard]] double sea_radius() const noexcept { return sea_radius_; }
    [[nodiscard]] int tiles() const noexcept { return tiles_; }
    [[nodiscard]] const std::vector<std::uint32_t>& slots() const noexcept { return slots_; }
    [[nodiscard]] const std::vector<std::uint16_t>& heights() const noexcept { return heights_; }

    /// Of each tile kept, its place among them all: face, row, column.
    [[nodiscard]] const std::vector<std::uint32_t>& kept_tiles() const noexcept { return kept_; }
    /// Where a node is, how high, and the one nearest a direction (kNoNode if
    /// it is not kept). A node is its place in heights().
    [[nodiscard]] Vec3 node_direction(std::uint32_t node) const;
    [[nodiscard]] double node_m(std::uint32_t node) const { return kLowestM + kStepM * heights_[node]; }
    [[nodiscard]] std::uint32_t node_at(const Vec3& dir) const;
    /// The nodes' angle apart (rad).
    [[nodiscard]] double node_angle() const noexcept { return step_; }

    /// The way of the water over the nodes: a flood from the sea.
    struct Drainage {
        std::vector<std::uint32_t> to;     ///< where each drains, or kNoNode: in the sea
        std::vector<float> level_m;        ///< its ground, or in a hollow the level the hollow spills at
        std::vector<std::uint32_t> order;  ///< downstream first
    };
    [[nodiscard]] Drainage drainage(ProgressSpan progress = {}) const;

    /// The shortest of the ground's long waves (m), which the nodes hold: the
    /// others are not of the valleys.
    [[nodiscard]] double long_wave_m() const noexcept { return long_wave_m_of(params_); }
    [[nodiscard]] static double long_wave_m_of(const DeepValleyParams& params) noexcept {
        return 2500.0 * params.spacing_km;
    }
    /// The width of the widest gullies (m).
    [[nodiscard]] double gully_m() const noexcept { return 1550.0 * params_.spacing_km; }

    /// The valleys at a direction.
    struct Place {
        double height_m = 0.0;  ///< the ground over the sea level, without gullies
        Vec3 slope;             ///< its slope: up it, level, m per m
        double share = 0.0;     ///< of the ground that is theirs (0: none, and the rest is not set)
    };
    [[nodiscard]] Place at(const Vec3& dir) const;

    /// The points of the lattices around the last places asked for, kept from
    /// one to the next near it.
    struct Cells {
        std::array<std::array<std::int64_t, 3>, kGullies> cell;
        std::array<std::array<std::array<double, 27>, 3>, kGullies> points;
        Cells() noexcept;
    };
    /// What each octave of the gullies adds to the ground at a place (m), into
    /// `out` (as many octaves, from the widest, as it holds; kGullies at most).
    void gullies(const Vec3& dir, const Place& place, std::span<double> out, Cells* cells = nullptr) const;
    /// The octaves of gullies at least this wide (m).
    [[nodiscard]] int gullies_over(double width_m) const noexcept;
    /// The most an octave adds, down and up; and how much all of them together
    /// change per metre at most (m/m; measured, with a margin).
    [[nodiscard]] std::pair<double, double> gully_bounds(int octave) const noexcept;
    [[nodiscard]] double gullies_slope() const noexcept;

    /// Bounds of Place::height_m within `angle` of a direction (never too
    /// narrow), and of its slope there.
    struct Range {
        double low = 0.0;
        double high = 0.0;
        double slope = 0.0;
    };
    [[nodiscard]] Range range(const Vec3& centre, double angle) const;
    /// Place::share where the ground is at a height.
    [[nodiscard]] static double share_at(double height_m) noexcept;

private:
    /// A node of a face, or one past its edge (whose ground is that of the
    /// face there).
    [[nodiscard]] double node(int face, int i, int j) const;
    [[nodiscard]] double kept(int face, int i, int j) const;

    DeepValleyParams params_;
    double sea_radius_ = 0.0;
    int tiles_ = 0;
    int nodes_ = 0;       ///< on the side of a face
    double step_ = 0.0;   ///< the angle between them (rad)
    std::vector<std::uint32_t> slots_;
    std::vector<std::uint16_t> heights_;
    std::vector<std::uint32_t> kept_;
    std::vector<std::pair<std::uint16_t, std::uint16_t>> spans_;  ///< of each tile kept: its lowest and highest
    Range whole_;
    std::uint64_t seed_ = 0;
    std::string name_;
};

/// Where carve_valleys() took the valleys from.
enum class DeepValleysSource : std::uint8_t { Carved, CarvedAndCached, Cache };

/// The valleys of `plain`, a DeepTerrain without valleys or waters. Uses
/// several threads. With a folder, they are kept there once carved, in a file
/// named by a hash of what they are carved from, and read from it the next
/// time: some 2 bytes a node, 90 MB for the Earth. Throws
/// std::invalid_argument for parameters out of range, and Cancelled if
/// `progress` is.
[[nodiscard]] std::shared_ptr<const DeepValleys> carve_valleys(const DeepTerrain& plain,
                                                               const DeepValleyParams& params = {},
                                                               const std::filesystem::path& cache = {},
                                                               DeepValleysSource* source = nullptr,
                                                               ProgressSpan progress = {});
/// What carve_valleys() takes for a planet of this radius, in the unit of
/// procgen::planet_models_cost() (read from the cache, far less).
[[nodiscard]] double carve_valleys_cost(double radius_km, const DeepValleyParams& params = {});

}  // namespace sphorex::terrain
