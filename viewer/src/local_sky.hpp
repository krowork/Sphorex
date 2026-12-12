// Sphorex Viewer — the sky around a camera on the surface, finer than the
// planet's columns.
//
// The grid's heights are exaggerated (LocalSky::Size::exaggeration): the
// clouds are drawn tens of times higher than they are, and a camera on the
// surface sees them over hundreds of kilometres around, where they fill its
// sky with the flat faces of a few columns. Around it, the clouds are drawn on
// a finer mesh instead: a triangular lattice in the plane tangent to the
// sphere at its centre, put on the sphere. Its sizes are those of the air
// times that exaggeration, so that its clouds look as wide for their height
// as they are. It takes over the columns whose centres are within
// Size::radius_km of its centre (LocalSky::covered), and has the cells over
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

/// Width of a small cloud, in the air (km): drawn that many times wider as the
/// heights are exaggerated.
inline constexpr double kSmallCloudKm = 0.75;
/// Cells of the lattice across a small cloud.
inline constexpr double kCellsPerCloud = 3.0;
/// How far the sky reaches, in heights of the air (km): times the exaggeration.
inline constexpr double kLocalSkyReachKm = 12.0;

struct LocalSky {
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    /// Its sizes over the planet's ground (km).
    struct Size {
        double exaggeration = 1.0;  ///< of the grid's heights over its widths
        double cloud_km = 0.0;      ///< of the small clouds
        double spacing_km = 0.0;    ///< of the cells
        double radius_km = 0.0;     ///< the columns within it are taken over
        double move_km = 0.0;       ///< it moves when the camera is this far from its centre
    };
    [[nodiscard]] static Size size_on(const terrain::VoxelPlanet& planet);

    Size scale;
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
