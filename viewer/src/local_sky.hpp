// Sphorex Viewer — the sky around a camera on the surface, finer than the
// planet's columns.
//
// The planet's columns are about a hundred kilometres across: the cloud over
// a camera on the surface would fill most of its sky with one flat face. Around
// it, the clouds are drawn on a finer mesh instead: a triangular lattice in the
// plane tangent to the sphere at its centre, put on the sphere, with cells
// kLocalSkySpacingKm across. It takes over the columns whose centres are within
// kLocalSkyColumnsKm of its centre (Columns::covered), and has the cells over
// them: whole columns, so that it fits among the others. Each cell samples the
// clouds at its centre, broken into small clouds (CloudField::sample's
// detail_km), and has the cloud, high cloud and rain cells of its column's air
// (PlanetCells::cloud_run). They are only drawn: the planet's cells keep the
// clouds of its columns.
#pragma once

#include "sphorex/climate/clouds.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace sphorex::viewer {

/// Size of the lattice's cells, and of the small clouds on them (km).
inline constexpr double kLocalSkySpacingKm = 4.0;
/// The columns whose centres are this near the centre are taken over (km).
inline constexpr double kLocalSkyColumnsKm = 150.0;
/// The sky moves when the camera is this far from its centre (km).
inline constexpr double kLocalSkyMoveKm = 40.0;

struct LocalSky {
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    Vec3 center;  ///< unit direction
    /// Of each cell: its triangle (unit directions, anticlockwise seen from
    /// outside, as the columns'), the cell across each of its edges (in the
    /// order of SphericalTri::edge(); kNone at the border), the planet's
    /// column it is over, and where the clouds sample it.
    std::vector<std::array<Vec3, 3>> corners;
    std::vector<std::array<std::uint32_t, 3>> across;
    std::vector<std::uint32_t> column;
    std::vector<climate::CloudField::Probe> probes;
    /// Per planet column: 1 if the local sky takes it over.
    std::vector<std::uint8_t> covered;

    [[nodiscard]] std::size_t size() const { return corners.size(); }
    /// Distance (km) from its centre to a unit direction, on a planet of that radius.
    [[nodiscard]] static double distance_km(const Vec3& a, const Vec3& b, double radius_km);
};

/// The sky around `center` (any length) on `planet`, whose physical radius is
/// `radius_km`, for the clouds of `clouds`.
[[nodiscard]] std::shared_ptr<const LocalSky> build_local_sky(const terrain::VoxelPlanet& planet,
                                                              const climate::CloudField& clouds, const Vec3& center,
                                                              double radius_km);

}  // namespace sphorex::viewer
