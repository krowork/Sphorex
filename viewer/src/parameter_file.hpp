// Sphorex Viewer — the parameters of the planet (sphorex/procgen/parameters.hpp)
// together with those of how the surface camera sees it, named `viewer.*`,
// and those of a deep planet (deep_params.hpp), named `deep.*`.
// Free of any windowing dependency, like scene.hpp.
#pragma once

#include "deep_params.hpp"
#include "display_options.hpp"
#include "view_settings.hpp"

#include <iosfwd>
#include <string_view>

namespace sphorex::viewer {

/// Parses "name=value" and sets it. Throws std::invalid_argument for an
/// unknown name or a bad value.
void set_parameter(ViewSettings& settings, DisplayOptions& display, DeepParams& deep, std::string_view assignment);

/// Reads `name = value` lines; those missing keep their value. Throws
/// std::invalid_argument (with the line number) on the first bad line, and
/// then changes nothing.
void load_parameters(ViewSettings& settings, DisplayOptions& display, DeepParams& deep, std::istream& in);

/// Writes every parameter, as load_parameters() reads them. The library reads
/// the file too, without those of the viewer and the deep planet.
void save_parameters(const ViewSettings& settings, const DisplayOptions& display, const DeepParams& deep,
                     std::ostream& out);

/// The same without those of a deep planet: the `deep.*` are checked as the
/// others, but not kept, and not written.
void set_parameter(ViewSettings& settings, DisplayOptions& display, std::string_view assignment);
void load_parameters(ViewSettings& settings, DisplayOptions& display, std::istream& in);
void save_parameters(const ViewSettings& settings, const DisplayOptions& display, std::ostream& out);

}  // namespace sphorex::viewer
