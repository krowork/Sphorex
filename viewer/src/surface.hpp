// Sphorex Viewer — where the surface camera can stand on the planet. Free of
// any windowing dependency, like scene.hpp.
#pragma once

#include "scene.hpp"

#include <cstddef>
#include <vector>

namespace sphorex::viewer {

/// Whether there is a surface to stand on: that of a planet left whole.
[[nodiscard]] bool surface_fits(const ViewSettings& settings);

/// The columns of dry land: no sea, sea ice, river or lake on them, even if
/// the water is hidden.
[[nodiscard]] std::vector<std::size_t> land_columns(const Scene& scene);

/// The middle of the top of a planet column.
struct SurfaceSpot {
    Vec3 up{0.0, 0.0, 1.0};  ///< unit direction from the planet's centre
    double ground = 1.0;     ///< radius of the top of what is drawn there
    double eye_height = 0.0; ///< for the camera, over the ground

    [[nodiscard]] Vec3 eye() const { return up * (ground + eye_height); }
};
[[nodiscard]] SurfaceSpot surface_spot(const Scene& scene, std::size_t column);

/// The same of the column towards a direction, e.g. that of a spot of another
/// scene, whose columns may be others.
[[nodiscard]] SurfaceSpot surface_spot(const Scene& scene, const Vec3& direction);

}  // namespace sphorex::viewer
