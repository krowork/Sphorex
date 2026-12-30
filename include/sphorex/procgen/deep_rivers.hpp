// Sphorex procgen — the rivers and lakes of a planet's models, cut into the
// ground of a DeepTerrain of a metre.
//
// The rivers model (surface::Rivers) finds how much water every column of
// the planet's grid gives, columns hundreds or tens of kilometres across.
// deep_waters() runs that water again over a finer tiling, the columns
// quartered until their cells are about cell_km across, on the ground of the
// DeepTerrain itself, its mountains and valleys and their detail:
//   * Every cell gets the runoff of its column as land, and its rain less
//     what open water loses there. A priority flood fills the hollows of the
//     ground, and the water of every cell goes down its steepest descent
//     (across its edges and theirs: nine ways) to the sea; see
//     src/sphorex/surface/drainage.hpp. Cells under the sea level, and those
//     at the edge of the tiling (the columns of land and of the sea next to
//     them), are the sea.
//   * Hollows are lakes only where the rivers model has lakes: the others
//     are of the noise of the ground, which no river has worn through, and
//     the water crosses them. A lake that loses more than it gets does not
//     spill, as in the model.
//   * Over a ground with DeepValleys the water runs over their nodes instead,
//     finer than the cells, by the way it cut them (DeepValleys::drainage()),
//     so the rivers run along the floors of the valleys; and the hollows the
//     valleys left, 400 m deep or so, are the lakes, wherever the model has
//     them.
//   * The cells whose water reaches min_discharge_m3s are rivers. A course
//     runs from every source, and from every place where rivers meet, down
//     to where it meets another river, a lake or the sea, through the middles
//     of its cells, and it is laid as stretches from point to point; over
//     valleys, along the smooth curve their floors follow between the nodes,
//     three stretches from each to the next.
//   * Width and depth grow with the discharge Q (m³/s) as rivers' do
//     (hydraulic geometry): width_coefficient · Q^0.5 and depth_coefficient
//     · Q^0.4 metres; 100 m³/s gives a river 40 m wide and 2 m deep. A
//     river's first stretch from its source grows from nothing to that
//     (RiverStretch::head), as the water gathers along it.
//   * The level of the water is that of the ground of the DeepTerrain at
//     every step_m along it (where the meanders take it, the lowest of its
//     middle and of halfway to its banks), but never higher than upstream:
//     the river cuts through what rises in its way. Nor does it fall more
//     than 8%, or 0.2% over the floodplain of the river it flows into: it has
//     cut down to it, and joins it at its level. Where the ground there
//     is under the sea, the river has reached it: its level is the sea's,
//     and past it, if land rises again, the river starts afresh.
//   * A lake is a set of lake cells side by side at one level; those of
//     fewer than four cells are left out.
// The rivers model is not changed: the planet seen from afar keeps its own
// rivers, which need not lie where these do.
#pragma once

#include "sphorex/procgen/planet_models.hpp"
#include "sphorex/progress.hpp"
#include "sphorex/terrain/deep_terrain.hpp"
#include "sphorex/terrain/deep_waters.hpp"

#include <filesystem>
#include <memory>

namespace sphorex::procgen {

struct DeepRiverParams {
    /// The least annual discharge of a river (m³/s).
    double min_discharge_m3s = 10.0;
    double width_coefficient = 4.0;
    double depth_coefficient = 0.3;
    /// Size of the cells the rivers run on (km): the columns of the rivers
    /// model quartered as often as it takes to come nearest it. Not used over
    /// valleys, whose nodes they run on.
    double cell_km = 4.5;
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
/// only leaves them uncached. `source`, if given, says which it was. The
/// planet's models are not kept so: they take some 4 s, the waters some 85.
///
/// Reports how far it has gone into `progress`, naming the stage under way,
/// and throws Cancelled, between stages or within one, if it is cancelled.
[[nodiscard]] std::shared_ptr<const terrain::DeepWaters> deep_waters(const PlanetModels& models,
                                                                      const terrain::DeepTerrain& plain,
                                                                      const DeepRiverParams& params = {},
                                                                      const std::filesystem::path& cache = {},
                                                                      DeepWatersSource* source = nullptr,
                                                                      ProgressSpan progress = {});

/// What deep_waters() takes to lay out the waters of a planet of this
/// configuration (not to read them from the cache), in the unit of
/// planet_models_cost(): about milliseconds on a laptop of 12 threads.
[[nodiscard]] double deep_waters_cost(const PlanetConfig& config, const DeepRiverParams& params = {});

}  // namespace sphorex::procgen
