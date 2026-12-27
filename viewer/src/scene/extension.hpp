// Sphorex Viewer — what a program's own planet brings to the viewer: the parts
// its ground is made with, and what the materials of its own look like
// (docs/extending.md). The file of the CMake option SPHOREX_VIEWER_EXTENSION
// gives it; app/no_extension.cpp, by default, brings nothing. Free of any
// windowing dependency.
#pragma once

#include "scene/material_textures.hpp"

#include <sphorex/procgen/deep_planet.hpp>
#include <sphorex/terrain/deep_material.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace sphorex::viewer {

/// What a material looks like.
struct MaterialLook {
    std::string name;
    std::array<float, 3> color{};  ///< red, green and blue, in [0, 1]
    Pattern texture = Pattern::Smooth;
};
/// Of terrain::own_material(0) and those after it, in order.
using OwnLooks = std::vector<MaterialLook>;
/// The most of them that the shader has room for. Those without one are grey.
inline constexpr std::size_t kMostOwnLooks = 32;

struct Extension {
    procgen::DeepPlanetParts parts;
    OwnLooks materials;
};

/// Defined by the extension's file.
[[nodiscard]] Extension make_extension();

/// make_extension()'s, made once. Throws std::invalid_argument for more than
/// kMostOwnLooks materials.
[[nodiscard]] const Extension& extension();

/// A material's name: its look's, if it is one's own and has it.
[[nodiscard]] std::string material_name(terrain::DeepMaterial material, const OwnLooks& own);

}  // namespace sphorex::viewer
