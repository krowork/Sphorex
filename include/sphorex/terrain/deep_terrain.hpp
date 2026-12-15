// Sphorex terrain — the ground of a DeepBall, chunk by chunk, at any level of
// detail.
//
// The elevation of the ground, at a direction and a level of detail, is the
// plates' relief and a fractal detail over it:
//   * The plates (TectonicPlanet) are sampled at the vertices of the
//     triangles of tectonic_depth() (about tectonic_spacing_km across) and
//     interpolated linearly within each (by the weights of its plane, as
//     SurfaceMesh::vertex_weights()). Their relief jumps by kilometres where
//     the plates, or the kind of boundary between them, change: a metre
//     apart, that would be a cliff kilometres high. Interpolated, it is a
//     slope across one triangle. Within a plate the relief is far smoother
//     than that, and loses some tens of metres.
//   * The detail is a sum of octaves of gradient noise, from
//     detail_wavelength_m down, each half as long and detail_gain times as
//     high as the one before. A level keeps the octaves at least twice as
//     long as its cells: coarse levels are the fine ones with their smallest
//     waves left out, so the ground does not move as the eye comes nearer,
//     it only gains detail.
// Elevations are over the sea level, the sphere of TectonicParams::
// planet_radius_km. Below the ground is rock, between it and the sea level
// water, above it air: a cell holds what is at its middle (generate()).
//
// Bounds. uniform_material() and classify() say which chunks are all rock,
// all water or all air without generating them, from bounds of the elevation
// over the chunk's triangle (elevation_range()), which are never too narrow:
//   * the plates' part is linear within each triangle of tectonic_depth(), so
//     over a chunk within one of them it lies between the values at the
//     chunk's corners, and over a larger one between those at the vertices
//     within it. Over the largest, it is within what the parameters allow
//     (tectonic_range_m()).
//   * each octave of noise lies within ±kNoiseBound of its amplitude, and
//     changes by at most kNoiseSlope of it per wavelength (a unit of its
//     lattice): it is taken at the middles of the chunk's triangles four
//     depths finer, and widened by as much as it can change from them.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/deep_mesh.hpp"
#include "sphorex/deep_view.hpp"
#include "sphorex/terrain/noise.hpp"
#include "sphorex/terrain/tectonics.hpp"

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sphorex::terrain {

/// What a cell of a DeepTerrain holds (ChunkCells' bytes).
enum class DeepMaterial : std::uint8_t { Air, Water, Rock };

/// The largest value of GradientNoise (1.0026 measured over 2·10⁷ points),
/// and of its gradient per unit of the lattice (2.98), with some margin.
inline constexpr double kNoiseBound = 1.05;
inline constexpr double kNoiseSlope = 3.5;

struct DeepTerrainParams {
    /// The plates. planet_radius_km is the radius of the sea level.
    TectonicParams tectonics;
    /// Spacing of the samples of the plates' relief.
    double tectonic_spacing_km = 15.0;
    /// The longest wave of the detail, and its amplitude.
    double detail_wavelength_m = 50'000.0;
    double detail_amplitude_m = 400.0;
    /// Amplitude of each octave over the one before (each half as long).
    double detail_gain = 0.6;

    friend bool operator==(const DeepTerrainParams&, const DeepTerrainParams&) = default;
};

/// What each DeepMaterial is to the eye: air empty, water translucent, rock
/// (and any other byte) opaque.
[[nodiscard]] ContentKinds deep_material_kinds() noexcept;

/// The ground of a DeepBall (see the top of this header).
class DeepTerrain {
public:
    /// The ball must reach over the sea level. Throws std::invalid_argument
    /// for invalid parameters.
    DeepTerrain(DeepBall ball, const DeepTerrainParams& params);

    [[nodiscard]] const DeepBall& ball() const noexcept { return ball_; }
    [[nodiscard]] const DeepTerrainParams& params() const noexcept { return params_; }
    [[nodiscard]] const TectonicPlanet& tectonics() const noexcept { return tectonics_; }
    /// Radius of the sea level (m).
    [[nodiscard]] double sea_radius() const noexcept { return sea_radius_; }
    /// Depth of the triangles the plates are sampled at.
    [[nodiscard]] int tectonic_depth() const noexcept { return tectonic_depth_; }
    /// What the plates' relief may reach, from its parameters (m).
    [[nodiscard]] std::pair<double, double> tectonic_range_m() const noexcept { return tectonic_range_; }
    /// Octaves of detail at a level: those at least twice as long as its
    /// cells. Throws std::invalid_argument unless 0 ≤ level ≤ kMaxChunkLevel.
    [[nodiscard]] int detail_octaves(int level) const;

    /// Elevation of the ground over the sea level (m) towards a unit
    /// direction, at a level of detail. Throws as detail_octaves().
    [[nodiscard]] double elevation(const Vec3& dir, int level) const;
    /// Bounds of the elevation over a chunk's triangle at the chunk's level
    /// (m), never too narrow. Throws std::invalid_argument unless the chunk
    /// is one of the ball's.
    [[nodiscard]] std::pair<double, double> elevation_range(const ChunkBounds& bounds) const;
    /// What every cell of a chunk holds, if elevation_range() tells: rock if
    /// the ground is over its top everywhere, air or water if it is under its
    /// bottom, and water not within one of the chunk's cells of the sea
    /// level, whose top the chunk of the water draws. Throws as
    /// elevation_range().
    [[nodiscard]] std::optional<DeepMaterial> uniform_material(const ChunkBounds& bounds) const;
    /// Uniform where uniform_material() tells. The answers are kept: the same
    /// chunk is asked of every frame.
    [[nodiscard]] ChunkFill classify(const ChunkBounds& bounds) const;
    /// classify() as a ChunkSelection takes it (the terrain must outlive it).
    [[nodiscard]] ChunkClassifier classifier() const;
    /// Forgets the answers classify() keeps.
    void clear_classified() const;

    /// The cells of a chunk (DeepMaterial each): each column sampled at the
    /// middle of its triangle, each cell by its middle radius. Throws
    /// std::invalid_argument unless the chunk is one of the ball's. A chunk
    /// uniform_material() knows is not sampled.
    [[nodiscard]] ChunkCells generate(const ChunkGeometry& geometry) const;
    /// generate(), and the cells around the chunk for build_chunk_mesh(),
    /// all of the terrain: over and under its columns from their ground (a
    /// band of another depth over or under it is taken as the chunk's
    /// columns: kilometres under the ground), and across its edges as the
    /// chunks there would give them, to the bit. Outside the ball is air;
    /// under the centre, nothing.
    [[nodiscard]] ChunkCells generate(const ChunkGeometry& geometry, ChunkHalo& halo) const;
    /// What one cell of a level holds, as generate() would give it, to the
    /// bit. Throws std::invalid_argument unless the ball's is_chunk_cell().
    [[nodiscard]] DeepMaterial material(const ChunkCell& cell) const;
    /// material() of several cells, sharing the plates' samples: as quick
    /// as one for cells of a chunk near each other.
    [[nodiscard]] std::vector<DeepMaterial> materials(std::span<const ChunkCell> cells) const;

private:
    /// The plates' relief (m) at the vertices of the triangles of
    /// tectonic_depth() under or over a triangle, keyed by their bits.
    struct VertexKey {
        std::uint64_t x, y, z;
        friend bool operator==(const VertexKey&, const VertexKey&) = default;
    };
    struct VertexHash {
        std::size_t operator()(const VertexKey& k) const noexcept;
    };
    using VertexValues = std::unordered_map<VertexKey, double, VertexHash>;

    [[nodiscard]] double plate_relief(const Vec3& vertex, VertexValues& values) const;
    /// The plates' relief within a triangle of tectonic_depth(), from its
    /// values at the corners.
    [[nodiscard]] static double interpolate(const SphericalTri& tri, const std::array<double, 3>& at, const Vec3& dir);
    [[nodiscard]] double interpolate(const SphericalTri& tri, const Vec3& dir, VertexValues& values) const;
    /// The triangle of tectonic_depth() that holds a direction, under `from`
    /// (a triangle of depth `depth`, which holds it).
    [[nodiscard]] SphericalTri tectonic_triangle(SphericalTri from, int depth, const Vec3& dir) const;
    [[nodiscard]] double detail(const Vec3& dir, int octaves) const;
    /// The triangles along the last bisection path walked, from its base
    /// triangle: walking a path near it bisects only where they part.
    struct Walk {
        int base = -1;
        int depth = 0;
        std::uint64_t path = 0;
        std::vector<SphericalTri> tris;  ///< at each depth up to `depth`
    };
    static const SphericalTri& walk_to(Walk& walk, int base, int depth, std::uint64_t path);
    /// The cell of a level in a chunk's first shell holding the direction
    /// `dir`, found as DeepBall::locate() does, and the radius of the ground
    /// in its column, as ground() gives it.
    [[nodiscard]] std::pair<ChunkCell, double> ground_at(const Vec3& dir, const ChunkKey& like, std::uint32_t shell,
                                                         VertexValues& values) const;
    /// The radius of the ground in a cell's column.
    [[nodiscard]] double ground(const ChunkCell& cell, VertexValues& values, Walk& walk) const;
    [[nodiscard]] DeepMaterial material(const ChunkCell& cell, VertexValues& values, Walk& walk) const;
    /// What is at a radius over a ground.
    [[nodiscard]] DeepMaterial at(double radius, double ground) const noexcept {
        return radius < ground ? DeepMaterial::Rock : radius < sea_radius_ ? DeepMaterial::Water : DeepMaterial::Air;
    }
    [[nodiscard]] ChunkCells generate(const ChunkGeometry& geometry, ChunkHalo* halo) const;

    DeepBall ball_;
    DeepTerrainParams params_;
    TectonicPlanet tectonics_;
    GradientNoise noise_;
    double planet_radius_ = 0.0;  ///< m
    double sea_radius_ = 0.0;     ///< m
    int tectonic_depth_ = 0;
    std::pair<double, double> tectonic_range_;
    mutable std::mutex classified_mutex_;
    mutable std::unordered_map<ChunkKey, ChunkFill> classified_;
};

}  // namespace sphorex::terrain
