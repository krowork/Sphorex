// Sphorex Viewer — picking a cell of the scene with a ray, its edges and its
// description.
#pragma once

#include "scene.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

struct PickResult {
    std::size_t cell_index = 0;  ///< into SceneGeometry::cells
    Vec3 point;                  ///< hit point in display space
    double distance = 0.0;       ///< along the ray
};

/// Closest cell hit by the ray origin + t·dir (t ≥ 0), if any.
[[nodiscard]] std::optional<PickResult> pick(const Scene& scene, const Vec3& origin, const Vec3& dir);

/// Debug check: maps a hit point back to Sphorex space, nudges it into the
/// cell and asks the core which cell contains it. Returns true if the core
/// agrees with the picked cell.
[[nodiscard]] bool verify_pick(const Scene& scene, const PickResult& hit);

/// Edge segments (pairs of display-space points) of one cell: the arcs of its
/// caps plus the three radial edges.
void append_cell_edges(const SceneCell& cell, int tessellation, std::vector<Vec3>& out);

/// The edges of all the cells, each once although the cells next to each other share it.
struct SceneEdges {
    std::vector<Vec3> points;  ///< display-space segments: pairs of points
    /// The first points: the edges around the faces that are drawn. The rest
    /// are hidden within the planet while these are.
    std::size_t exposed = 0;
};
[[nodiscard]] SceneEdges scene_edges(const Scene& scene);

/// Multi-line, human-readable description of a cell for the HUD.
[[nodiscard]] std::vector<std::string> describe_cell(const SceneCell& cell, const Scene& scene);

}  // namespace sphorex::viewer
