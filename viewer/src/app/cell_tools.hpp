// Sphorex Viewer — digging and building: what the mouse's buttons and R do to
// the cells the eye looks at, and the outline of what the left one would do.
#pragma once

#include "scene/blast_looks.hpp"
#include "scene/deep_camera.hpp"
#include "scene/deep_controls.hpp"
#include "scene/deep_world.hpp"
#include "scene/sound_synth.hpp"
#include "ui/deep_palette.hpp"

#include <optional>

namespace sphorex::viewer {

/// Marks what the left button would do: the open faces of the cell it would
/// take away, with the ball around there if it is one, or the whole of the
/// cell it would put, its faces filled so that one sees through, in red where the body is in the way, over the grid
/// of the triangles under that cell and those around it at its height, and
/// with the whole of that cell dashed.
void draw_target(const DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const CellTool& tool);

/// Does what the palette has chosen, puts water, or slopes a cell, where the
/// mouse's buttons and R ask, at what the eye looks at within reach. True if
/// it did; `sound` is of the cell it took away or put, if any.
bool edit(DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const CellTool& tool,
          std::optional<CellSound>& sound);

/// Has a charge go off at what the eye looks at within kBlastReachM, if X asks:
/// a small one, or with Shift a large one. Which, if it did.
std::optional<Blast> blow_up(DeepWorld& world, const DeepCamera& camera);

}  // namespace sphorex::viewer
