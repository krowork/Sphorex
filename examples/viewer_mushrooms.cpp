// Sphorex example — an extension of the viewer: the mushrooms of
// mushrooms.hpp, and what their materials look like. Build the viewer with
//   -DSPHOREX_VIEWER_EXTENSION=examples/viewer_mushrooms.cpp
// See docs/extending.md.
#include "mushrooms.hpp"
#include "scene/extension.hpp"

namespace sphorex::viewer {

Extension make_extension() {
    Extension out;
    out.parts.pieces = mushrooms::pieces();
    // By their numbers: mushrooms::kStalk, then mushrooms::kCap.
    out.materials = {{.name = "mushroom stalk", .color = {0.86f, 0.80f, 0.68f}, .texture = Pattern::Fibres},
                     {.name = "mushroom cap", .color = {0.72f, 0.16f, 0.12f}, .texture = Pattern::Foliage}};
    return out;
}

}  // namespace sphorex::viewer
