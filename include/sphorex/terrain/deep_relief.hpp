// Sphorex terrain — the relief of a DeepTerrain: how high its dry ground is,
// at any level of detail, before rivers and lakes cut it.
//
// The elevation of the ground, at a direction and a level of detail, is the
// plates' relief and a fractal detail over it:
//   * The plates (TectonicPlanet) are sampled at the vertices of the
//     quads of tectonic_depth() (about tectonic_spacing_km across) and
//     interpolated bilinearly within each (SphericalQuad::place(), as
//     SurfaceMesh::vertex_weights()). Their relief jumps by kilometres where
//     the plates, or the kind of boundary between them, change (up to
//     4.9 km within 100 m, while within a plate it rises at most 0.09 m per
//     metre): a metre apart, that would be a cliff kilometres high.
//     Interpolated, it is a slope across one quad. Within a plate the
//     relief is far smoother than that, and loses some tens of metres.
//   * The detail is a sum of octaves of gradient noise, from
//     detail_wavelength_m down, each half as long and detail_gain times as
//     high as the one before. A level keeps the octaves at least twice as
//     long as its cells: coarse levels are the fine ones with their smallest
//     waves left out, so the ground does not move as the eye comes nearer,
//     it only gains detail.
//   * In the mountains (DeepMountainParams), the detail is higher and
//     ridged. How much of a mountain a place is, from 0 to 1, comes from
//     what a convergent boundary raises the plates there
//     (TerrainSample::uplift_km), sampled and interpolated as their relief:
//     so it is the same at every level. There, each octave is partly
//     0.5 − 1.5·|noise|, which makes sharp crests along the zeros of the
//     noise and rounded hollows between them, its short waves are higher
//     (a gain of its own) and the whole detail is scaled up.
//   * Out of them, the ground goes by regions (DeepRegionParams): a wave of
//     some thousands of kilometres, taken where the plates are and
//     interpolated as they are, makes some of the land plains, whose detail
//     is lower, and some old massifs, which are partly mountains; the rest,
//     between them, is hills, with the detail as it is.
//   * With DeepValleys, the plates' relief and the long waves of the detail
//     give way to the valleys that water has cut in them, with gullies down
//     their sides, and the short waves of the detail are lower over them.
// Elevations are over the sea level, the sphere of TectonicParams::
// planet_radius_km, which stands at sea_level_m on the plates' relief.
//
// range() bounds the elevation over a chunk's quad, never too narrow:
//   * the plates' part is bilinear within each quad of tectonic_depth(), so
//     over a chunk within one of them it lies between its values at the
//     extremes of the places of the chunk's corners, and over a larger one
//     between those at the vertices within it. Over the largest, it is within what the parameters allow
//     (tectonic_range_m()).
//   * each octave of noise lies within ±kNoiseBound of its amplitude, and
//     changes by at most kNoiseSlope of it per wavelength (a unit of its
//     lattice): it is taken at the middles of the chunk's parts four
//     depths finer, and widened by as much as it can change from them.
//     Where the chunk may be in the mountains, its ridges and its scale
//     are bounded from those of the noise and from what the share of
//     mountain may be over the chunk (bilinear as the plates' relief).
//
// PlateValue, VertexValues and DetailCells let who asks for many places near
// each other (a chunk's columns) keep what they share. What comes out is the
// same, to the bit, with them or without.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/quad_grid.hpp"
#include "sphorex/terrain/deep_cover.hpp"
#include "sphorex/terrain/deep_terrain_params.hpp"
#include "sphorex/terrain/deep_valleys.hpp"
#include "sphorex/terrain/noise.hpp"
#include "sphorex/terrain/tectonics.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>

namespace sphorex::terrain {

class DeepRelief {
public:
    /// `finest_m`: how thick the cells of level 0 are; those of each level
    /// are twice as thick as the one before. Without `valleys`, none. Throws
    /// std::invalid_argument for invalid parameters (but the caves', which
    /// it does not look at).
    DeepRelief(const DeepTerrainParams& params, double finest_m, std::shared_ptr<const DeepValleys> valleys = {});

    [[nodiscard]] const DeepTerrainParams& params() const noexcept { return params_; }
    [[nodiscard]] const TectonicPlanet& tectonics() const noexcept { return tectonics_; }
    [[nodiscard]] const std::shared_ptr<const DeepValleys>& valleys() const noexcept { return valleys_; }
    /// Radius of the sea level (m).
    [[nodiscard]] double sea_radius() const noexcept { return sea_radius_; }
    /// Depth of the quads the plates are sampled at.
    [[nodiscard]] int tectonic_depth() const noexcept { return tectonic_depth_; }
    /// What the plates' relief may reach, from its parameters (m).
    [[nodiscard]] std::pair<double, double> tectonic_range_m() const noexcept { return tectonic_range_; }
    /// Octaves of detail at a level: those at least twice as long as its
    /// cells. Throws std::invalid_argument unless 0 ≤ level ≤ kMaxChunkLevel.
    [[nodiscard]] int detail_octaves(int level) const;

    /// The elevation towards a unit direction, at a level (m). Throws as
    /// detail_octaves().
    [[nodiscard]] double elevation(const Vec3& dir, int level) const;
    /// Bounds of elevation() over a chunk's quad at its level (m), never
    /// too narrow.
    [[nodiscard]] std::pair<double, double> range(const ChunkBounds& bounds) const;
    /// The elevation (m) at some directions with only the waves of the detail
    /// at least `shortest_m` long, without valleys, into `out` (as
    /// many): what the valleys are cut into.
    void long_waves(std::span<const Vec3> dirs, double shortest_m, std::span<double> out) const;

    /// The plates' relief (m), how much of a mountain the place is (0..1) and
    /// how high its detail is out of the mountains (1: in hills): at a vertex
    /// of the quads of tectonic_depth(), or interpolated within one.
    struct PlateValue {
        double relief = 0.0;
        double mountain = 0.0;
        double height = 1.0;
    };
    /// A point, by its bits.
    struct VertexKey {
        std::uint64_t x, y, z;
        [[nodiscard]] static VertexKey of(const Vec3& v) noexcept;
        friend bool operator==(const VertexKey&, const VertexKey&) = default;
    };
    struct VertexHash {
        std::size_t operator()(const VertexKey& k) const noexcept;
    };
    /// The plates' values at the vertices of the quads of
    /// tectonic_depth() asked for so far.
    using VertexValues = std::unordered_map<VertexKey, PlateValue, VertexHash>;
    /// Each octave's cell of the detail's lattice, in its lane, kept from
    /// one column of a chunk to the next near it: the long octaves are
    /// hashed once for many columns, and a chunk of level 0 takes 30% less.
    /// The cells of the gullies' lattices go with them.
    struct DetailCells {
        NoiseCells noise;
        DeepValleys::Cells gullies;
    };
    /// The plates' values at a vertex of the quads of tectonic_depth().
    [[nodiscard]] PlateValue plate_value(const Vec3& vertex, VertexValues& values) const;
    /// And at the corners of one of them.
    [[nodiscard]] std::array<PlateValue, 4> plate_values(const SphericalQuad& quad, VertexValues& values) const {
        return {plate_value(quad.at[0], values), plate_value(quad.at[1], values), plate_value(quad.at[2], values),
                plate_value(quad.at[3], values)};
    }
    /// The plates' values at a place within a quad of tectonic_depth(), from
    /// those at its corners.
    [[nodiscard]] static PlateValue interpolate(const SphericalQuad::Place& place, const std::array<PlateValue, 4>& at);
    /// The quad of tectonic_depth() that holds a unit direction.
    [[nodiscard]] SphericalQuad tectonic_quad(const Vec3& dir) const { return quad_holding(dir, tectonic_depth_).quad; }
    /// Whether a direction is well within a quad: then it is the one the walk
    /// to that direction ends in, whatever the rounding.
    [[nodiscard]] static bool well_within(const SphericalQuad& quad, const Vec3& dir);
    /// The plates' values at a direction, in the quad of tectonic_depth()
    /// walked to from its base: a function of the direction alone.
    [[nodiscard]] PlateValue plates_at(const Vec3& dir, VertexValues& values) const;
    /// elevation(), with the plates' values there and the level's octaves
    /// known (`cells`: see DetailCells; null: none kept).
    [[nodiscard]] double elevation(const Vec3& dir, const PlateValue& plates, int level, int octaves,
                                   DetailCells* cells) const;

    /// How the ground lies (CoverLie) comes from the ground at the vertices
    /// of quads about this wide (m), and from its mean this far around
    /// those of quads 4 times as wide, as that changes slowly; both
    /// interpolated within them: a function of the direction alone.
    static constexpr double kLieEdgeM = 110.0;
    static constexpr double kLieAroundM = 500.0;
    /// The vertices asked for so far, kept from one place to the next near it.
    struct LieValues {
        std::unordered_map<VertexKey, double, VertexHash> ground_m;
        std::unordered_map<VertexKey, double, VertexHash> around_m;
        VertexValues plates;
        DetailCells cells;
        /// The quads of the last place, which may be the next one's.
        std::optional<QuadHolding> wide, fine;
    };
    [[nodiscard]] CoverLie lie(const Vec3& dir, LieValues& values) const;

private:
    /// The ground at a vertex, with the waves that count for how it lies, and
    /// its mean around one.
    [[nodiscard]] double lie_ground(const Vec3& vertex, LieValues& values) const;
    [[nodiscard]] double lie_around(const Vec3& vertex, LieValues& values) const;
    /// How many times as high octave k of the detail is as octave k − 1,
    /// where the place is `mountain` of a mountain.
    [[nodiscard]] double gain_to(int k, double mountain) const;
    /// How many times as high the whole detail is in a place.
    [[nodiscard]] double detail_scale(double mountain, double height) const;
    /// All the detail, and that of its octaves from `short_from_` on.
    struct Detail {
        double all = 0.0;
        double shorter = 0.0;
    };
    /// The detail at a direction, with its octaves, where the plates' values
    /// are `plates` (the same, to the bit, keeping their cells in `cells`, if
    /// given).
    [[nodiscard]] Detail detail(const Vec3& dir, int octaves, const PlateValue& plates,
                                DetailCells* cells = nullptr) const;
    /// How much of the short waves is left over the valleys.
    [[nodiscard]] double short_share(double mountain) const;
    /// Bounds of the ground over a chunk with the valleys, from those without
    /// them (`low`, `high`), of the short waves of its detail and of its
    /// shares of mountain.
    void valleys_range(const ChunkBounds& bounds, std::pair<double, double> shorter,
                       std::pair<double, double> mountain, double& low, double& high) const;

    /// Thickness of the cells of a level.
    [[nodiscard]] double thickness(int level) const { return std::ldexp(finest_m_, level); }

    DeepTerrainParams params_;
    double finest_m_ = 0.0;
    TectonicPlanet tectonics_;
    GradientNoise noise_;
    GradientNoise regions_;  ///< of the plains, the hills and the massifs
    std::shared_ptr<const DeepValleys> valleys_;
    double sea_radius_ = 0.0;  ///< m
    int tectonic_depth_ = 0;
    std::pair<double, double> tectonic_range_;
    int lie_depth_ = 0;  ///< of the quads of kLieEdgeM
    int lie_level_ = 0;  ///< the level whose waves count for how the ground lies
    int short_from_ = 0;   ///< the first octave of the detail that is not of the valleys' long waves
    int fine_octave_ = 0;  ///< the first octave of the detail shorter than mountains.fine_wavelength_m
};

}  // namespace sphorex::terrain
