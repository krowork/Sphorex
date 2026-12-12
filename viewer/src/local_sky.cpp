// Sphorex Viewer — the lattice of the sky around a camera on the surface.

#include "local_sky.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <utility>

namespace sphorex::viewer {

double LocalSky::distance_km(const Vec3& a, const Vec3& b, double radius_km) {
    return std::atan2(cross(a, b).length(), dot(a, b)) * radius_km;
}

LocalSky::Size LocalSky::size_on(const terrain::VoxelPlanet& planet) {
    Size size;
    // The grid's radius per km of the air at the top, over that of the planet.
    const double top = planet.top_elevation_km();
    const double per_km = planet.radius_of(top) - planet.radius_of(top - 1.0);
    size.exaggeration = std::max(1.0, per_km * planet.planet_radius_km());
    size.cloud_km = kSmallCloudKm * size.exaggeration;
    size.spacing_km = size.cloud_km / kCellsPerCloud;
    // At most a sixth of the planet's circumference.
    size.radius_km = std::min(kLocalSkyReachKm * size.exaggeration, planet.planet_radius_km());
    size.move_km = size.radius_km / 4.0;
    return size;
}

std::shared_ptr<const LocalSky> build_local_sky(const terrain::VoxelPlanet& planet, const climate::CloudField& clouds,
                                                const Vec3& center, double radius_km) {
    auto sky = std::make_shared<LocalSky>();
    sky->scale = LocalSky::size_on(planet);
    const LocalSky::Size& size = sky->scale;
    sky->center = center.normalized();
    const Vec3& up = sky->center;
    const auto& columns = planet.columns();
    const int depth = planet.grid().depth();

    // The columns it takes over, and how far their corners reach.
    sky->covered.assign(columns.size(), 0);
    double reach_km = 0.0;
    for (std::size_t c = 0; c < columns.size(); ++c) {
        const SphericalTri& t = columns[c].surface.tri;
        if (LocalSky::distance_km(up, t.vertex_centroid(), radius_km) > size.radius_km) continue;
        sky->covered[c] = 1;
        for (const Vec3& corner : {t.a, t.b, t.c}) {
            reach_km = std::max(reach_km, LocalSky::distance_km(up, corner.normalized(), radius_km));
        }
    }

    // A triangular lattice in the tangent plane, on the sphere by a central
    // projection: points P(i, j) = i·u + j·v, with u and v 60° apart.
    const Vec3 any = std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 east = cross(any, up).normalized();
    const Vec3 north = cross(up, east);
    const double step = size.spacing_km / radius_km;
    const Vec3 u = east * step;
    const Vec3 v = (east * 0.5 + north * (std::sqrt(3.0) / 2.0)) * step;
    // The plane's distance that the central projection maps to reach_km, and a cell more.
    const double extent = std::tan(reach_km / radius_km) + 2.0 * step;
    const int n = static_cast<int>(std::ceil(extent / step * 2.0 / std::sqrt(3.0))) + 1;
    auto point = [&](int i, int j) { return (up + u * i + v * j).normalized(); };

    // Up cells (i, j): P(i, j), P(i+1, j), P(i, j+1); down cells: P(i+1, j),
    // P(i+1, j+1), P(i, j+1). Both anticlockwise seen from outside.
    std::map<std::array<int, 3>, std::uint32_t> index;  // {i, j, down}
    for (int j = -n; j <= n; ++j) {
        for (int i = -n; i <= n; ++i) {
            for (int down = 0; down < 2; ++down) {
                const std::array<Vec3, 3> tri = down == 0
                                                    ? std::array{point(i, j), point(i + 1, j), point(i, j + 1)}
                                                    : std::array{point(i + 1, j), point(i + 1, j + 1), point(i, j + 1)};
                const Vec3 middle = (tri[0] + tri[1] + tri[2]).normalized();
                if (LocalSky::distance_km(up, middle, radius_km) > reach_km + size.spacing_km) continue;
                const std::optional<std::size_t> column = planet.column_index(locate_surface(middle, depth));
                if (!column || !sky->covered[*column]) continue;
                index[{i, j, down}] = static_cast<std::uint32_t>(sky->corners.size());
                sky->corners.push_back(tri);
                sky->column.push_back(static_cast<std::uint32_t>(*column));
                sky->probes.push_back(clouds.probe(middle));
            }
        }
    }
    // The cells across the edges opposite each corner.
    auto find = [&](int i, int j, int down) {
        const auto it = index.find({i, j, down});
        return it == index.end() ? LocalSky::kNone : it->second;
    };
    sky->across.resize(sky->size());
    for (const auto& [key, at] : index) {
        const auto [i, j, down] = key;
        sky->across[at] = down == 0 ? std::array{find(i, j, 1), find(i - 1, j, 1), find(i, j - 1, 1)}
                                    : std::array{find(i, j + 1, 0), find(i, j, 0), find(i + 1, j, 0)};
    }
    return sky;
}

}  // namespace sphorex::viewer
