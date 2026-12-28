// Sphorex Viewer — where its files are (assets/): next to the program when
// it is installed, else in its sources.
#pragma once

#include <raylib.h>

#include <string>

namespace sphorex::viewer {

/// The map of the far stars (NASA SVS, Deep Star Maps 2020).
inline constexpr const char* kStarMap = "starmap.jpg";

/// Where one of the viewer's files is: next to it, else in its sources.
inline std::string asset_path(const char* name) {
    const std::string near = std::string(GetApplicationDirectory()) + "assets/" + name;
    return FileExists(near.c_str()) || DirectoryExists(near.c_str()) ? near : std::string(SPHOREX_VIEWER_ASSETS) + "/" + name;
}

}  // namespace sphorex::viewer
