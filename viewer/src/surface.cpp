#include "surface.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sphorex::viewer {

namespace {

/// Shells under the top of what is drawn of a column.
std::uint32_t drawn_shells(const Scene& scene, std::size_t column) {
    std::uint32_t shells = scene.planet_cells->num_shells();
    while (shells > 0 && !drawn_solid(scene.settings, cell_kind(scene, column, shells - 1))) --shells;
    return shells;
}

}  // namespace

bool surface_fits(const ViewSettings& settings) { return settings.planet && is_whole(settings); }

std::vector<std::size_t> land_columns(const Scene& scene) {
    std::vector<std::size_t> land;
    const auto& columns = scene.planet->columns();
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (scene.planet->water_shells(columns[c]) > 0) continue;
        const std::uint32_t shells = drawn_shells(scene, c);
        if (shells == 0) continue;
        const procgen::CellKind top = cell_kind(scene, c, shells - 1);
        if (top != procgen::CellKind::River && top != procgen::CellKind::Lake) land.push_back(c);
    }
    return land;
}

SurfaceSpot surface_spot(const Scene& scene, std::size_t column) {
    const RadialLayers& layers = scene.planet->grid().layers();
    SurfaceSpot spot;
    spot.up = scene.planet->columns()[column].surface.tri.vertex_centroid().normalized();
    spot.ground = layers.boundary(drawn_shells(scene, column));
    // In proportion to the cells, which are far larger than a person: enough to
    // see over a step of the ground, and some columns around.
    const double width = scene.settings.radius * std::sqrt(4.0 * kPi / static_cast<double>(scene.cells_per_shell));
    const double step = (layers.boundary(layers.num_shells()) - layers.boundary(0)) / layers.num_shells();
    spot.eye_height = std::max(0.2 * width, 1.5 * step);
    return spot;
}

SurfaceSpot surface_spot(const Scene& scene, const Vec3& direction) {
    const ViewSettings& s = scene.settings;
    const double radius = 0.5 * (s.r_min + s.radius);
    const auto id = point_to_cell(direction.normalized() * radius, s.depth, s.num_shells, s.radial_mode, s.r_min, s.radius);
    return surface_spot(scene, id ? scene.planet->column_index(*id).value_or(0) : 0);
}

}  // namespace sphorex::viewer
