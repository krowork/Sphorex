// Sphorex Viewer — the themes (scene/theme.hpp) among the viewer's files, in
// assets/themes: a folder each.
#pragma once

#include "app/assets.hpp"
#include "scene/extension.hpp"
#include "scene/theme.hpp"
#include "ui/theme_picture.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace sphorex::viewer {

inline std::string themes_folder() { return asset_path("themes"); }

/// load_theme() of one of them, or of a folder elsewhere, with the materials
/// of the extension. Tells what it leaves out.
[[nodiscard]] inline Theme open_theme(const std::string& name) {
    std::vector<std::string> warnings;
    Theme theme = load_theme(name, themes_folder(), extension().materials, read_theme_picture, &warnings);
    for (const std::string& warning : warnings) std::fprintf(stderr, "theme '%s': %s\n", name.c_str(), warning.c_str());
    return theme;
}

}  // namespace sphorex::viewer
