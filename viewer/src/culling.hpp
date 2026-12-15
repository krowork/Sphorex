// Sphorex Viewer — which parts of what is drawn can be seen: those in the
// window and not behind the planet. Patches, views and levels of detail are
// the library's (sphorex/view.hpp); this adds what follows from a scene.
// Free of any windowing dependency, like scene.hpp.
#pragma once

#include "scene.hpp"

#include <sphorex/view.hpp>

namespace sphorex::viewer {

/// The largest ball around the origin that a whole scene (see is_whole())
/// hides; 0 for any other scene.
[[nodiscard]] double opaque_radius(const Scene& scene);

}  // namespace sphorex::viewer
