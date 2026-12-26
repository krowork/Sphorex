// Sphorex Viewer — a sample of what stands on the ground of a biome
// (procgen/ground_pieces.hpp), set ahead of the eye: the low pieces near it,
// the tall ones behind them. They are edits of the world's cells, as those
// dug and built.
#pragma once

#include "scene/deep_camera.hpp"
#include "scene/deep_world.hpp"

#include <sphorex/procgen.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace sphorex::viewer {

/// The word for the biome of the ground under the eye.
inline constexpr std::string_view kSamplesHere = "here";

/// The biome of a word: its name with hyphens for spaces ("tropical-forest");
/// none for the sea's, or another word.
[[nodiscard]] std::optional<surface::Biome> biome_named(std::string_view word);
/// Those words, with commas between them.
[[nodiscard]] std::string biome_words();

/// Sets the pieces of a biome on the ground ahead of an eye, two of each,
/// where there is air. Returns how many cells it set.
std::size_t set_samples(DeepWorld& world, const DeepCamera& camera, surface::Biome biome);

}  // namespace sphorex::viewer
