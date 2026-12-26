// Sphorex Viewer — the parameters of the planet (sphorex/procgen/parameters.hpp)
// and of its ground (sphorex/procgen/deep_planet.hpp) together with the
// viewer's own (deep_params.hpp), named `deep.*` as the ground's.
// Free of any windowing dependency.
#pragma once

#include "scene/deep_params.hpp"

#include <sphorex/procgen.hpp>

#include <iosfwd>
#include <string_view>
#include <vector>

namespace sphorex::viewer {

/// The viewer's own parameters by name: those of
/// procgen::is_viewer_parameter().
[[nodiscard]] std::vector<procgen::NamedValue> viewer_parameters(DeepParams& deep);

/// Parses "name=value" and sets it. Throws std::invalid_argument for an
/// unknown name or a bad value.
void set_parameter(procgen::PlanetConfig& planet, DeepParams& deep, std::string_view assignment);

/// Reads `name = value` lines; those missing keep their value. Throws
/// std::invalid_argument (with the line number) on the first bad line, and
/// then changes nothing.
void load_parameters(procgen::PlanetConfig& planet, DeepParams& deep, std::istream& in);

/// Writes every parameter, as load_parameters() reads them. The library reads
/// the file too, without those of the viewer.
void save_parameters(const procgen::PlanetConfig& planet, const DeepParams& deep, std::ostream& out);

}  // namespace sphorex::viewer
