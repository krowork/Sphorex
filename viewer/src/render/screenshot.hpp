// Sphorex Viewer — saving what the window shows.
#pragma once

#include <string>

namespace sphorex::viewer {

/// Saves the window's last frame as an image at `path`, as given (raylib's
/// TakeScreenshot() keeps only its file name, in the working folder), in the
/// format its extension names. Tells where it went, or that it could not.
/// Returns whether it was saved.
bool save_screenshot(const std::string& path);

}  // namespace sphorex::viewer
