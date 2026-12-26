// Sphorex Viewer — the window of a planet of cells of a metre: flies
// or walks over it, digs and builds, and keeps the edits.
#pragma once

#include "scene/options.hpp"

namespace sphorex::viewer {

/// Opens the window and runs until it is closed. Returns the exit status.
int run_deep(const Options& options);

}  // namespace sphorex::viewer
