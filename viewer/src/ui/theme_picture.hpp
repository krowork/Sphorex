// Sphorex Viewer — reads a theme's pictures (theme.hpp) with raylib, which
// needs no window for it.
#pragma once

#include "scene/material_textures.hpp"

#include <filesystem>

namespace sphorex::viewer {

/// A square PNG as the texels of a texture, whatever its size: a smaller one
/// with its pixels as they are, a larger one smoothed. Its transparency is
/// not read. Throws std::invalid_argument if it cannot be read or is not
/// square.
[[nodiscard]] Texels read_theme_picture(const std::filesystem::path& path);

}  // namespace sphorex::viewer
