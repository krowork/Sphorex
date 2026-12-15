// Sphorex procgen — the rivers and lakes of a planet's models, cut into the
// ground of a DeepTerrain of a metre.
//
// The rivers model (surface::Rivers) runs the water of every column of the
// planet's grid to a neighbour, hundreds of kilometres away on a coarse
// grid. deep_waters() lays a river along each column whose water reaches
// min_discharge_m3s, from its middle to its receiver's, and a lake over each
// set of lake columns that share a level:
//   * Width and depth grow with the discharge Q (m³/s) as rivers' do
//     (hydraulic geometry): width_coefficient · Q^0.5 and depth_coefficient
//     · Q^0.4 metres; 100 m³/s gives a river 40 m wide and 2 m deep.
//   * The level of the water is that of the ground of the DeepTerrain at
//     every step_m along it (where the meanders take it, the lowest of its
//     middle and of halfway to its banks), but never higher than upstream:
//     the river cuts through what rises in its way. Where the ground there
//     is under the sea, the river has reached it: its level is the sea's,
//     and past it, if land rises again, the river starts afresh.
//   * A lake's level is the model's, on the terrain's sea level.
// The ground of the DeepTerrain is that of the planet's plates, sampled more
// finely than its columns, so the coasts do not lie quite where the model's
// do: a river may cross an arm of the sea, and a lake may be dry or wider
// than its columns where the ground is higher or lower than theirs.
#pragma once

#include "sphorex/procgen/planet_models.hpp"
#include "sphorex/terrain/deep_terrain.hpp"
#include "sphorex/terrain/deep_waters.hpp"

#include <filesystem>
#include <memory>

namespace sphorex::procgen {

struct DeepRiverParams {
    /// The least annual discharge of a river (m³/s).
    double min_discharge_m3s = 100.0;
    double width_coefficient = 4.0;
    double depth_coefficient = 0.3;
    /// Spacing of the levels along a river (m).
    double step_m = 500.0;
    /// Lakes too.
    bool lakes = true;
    /// The shapes of the banks, the valleys and the meanders.
    terrain::DeepWaterParams shapes;

    friend bool operator==(const DeepRiverParams&, const DeepRiverParams&) = default;
};

/// Where deep_waters() took the waters from.
enum class DeepWatersSource : std::uint8_t {
    Laid,           ///< laid out, and not kept (no cache, or it could not be written)
    LaidAndCached,  ///< laid out, and kept in the cache
    Cache,          ///< read from the cache
};

/// The rivers and lakes of `models` (which must have rivers) over `plain`, a
/// DeepTerrain of their planet without waters. Uses several threads. Throws
/// std::invalid_argument for parameters out of range or models without
/// rivers.
///
/// Cache. With a folder, the waters are kept there once laid out, in a file
/// named by a hash of all they are laid from (the rivers model column by
/// column, the terrain's ground at 256 places and its sea, the parameters,
/// and the version of how they are laid out), and read from it the next
/// time instead: the same waters, to the bit, in a fraction of the time. A
/// file of other waters is never taken for them, one that cannot be read
/// is laid out again and written over, and a folder that cannot be written
/// only leaves them uncached. `source`, if given, says which it was.
[[nodiscard]] std::shared_ptr<const terrain::DeepWaters> deep_waters(const PlanetModels& models,
                                                                      const terrain::DeepTerrain& plain,
                                                                      const DeepRiverParams& params = {},
                                                                      const std::filesystem::path& cache = {},
                                                                      DeepWatersSource* source = nullptr);

}  // namespace sphorex::procgen
