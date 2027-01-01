// Sphorex procgen — a whole deep planet, of cells of a metre, from its
// configuration.
//
// build_deep_planet() makes the models of a PlanetConfig
// (build_planet_models()) and, as a DeepPlanetConfig says, the ground of a
// metre on them:
//
//   models → their climate at any place → valleys → rivers and lakes →
//   terrain, topped by the biomes, with what stands on it
//
// Given the planet built before, only its ground is made again when its
// PlanetConfig is the same.
//
// The parameters of a DeepPlanetConfig have names too, `deep.*`, in the same
// files as those of the planet (parameters.hpp).
#pragma once

#include "sphorex/procgen/deep_climate.hpp"
#include "sphorex/procgen/deep_rivers.hpp"
#include "sphorex/procgen/ground_cover.hpp"
#include "sphorex/procgen/named_values.hpp"
#include "sphorex/procgen/piece_catalogue.hpp"
#include "sphorex/procgen/planet_models.hpp"
#include "sphorex/progress.hpp"
#include "sphorex/terrain/deep_terrain.hpp"
#include "sphorex/terrain/deep_valleys.hpp"
#include "sphorex/terrain/deep_waters.hpp"

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <memory>
#include <string_view>
#include <vector>

namespace sphorex::procgen {

/// What a deep planet has over its PlanetConfig.
struct DeepPlanetConfig {
    int depth = 45;           ///< of its ball: cells of 0.9 m on the Earth
    double sky_m = 20'000.0;  ///< of air over the sea level

    // The terrain: those of DeepTerrainParams that do not come from the
    // planet (its plates, its sea and the range of its relief do).
    double tectonic_spacing_km = 15.0;
    double detail_wavelength_m = 50'000.0;
    double detail_amplitude_m = 400.0;
    double detail_gain = 0.6;
    terrain::DeepMountainParams mountains;
    terrain::DeepRegionParams regions;
    terrain::DeepCaveParams caves;

    /// The rocks under it, by its plates, with their strata and ores: with
    /// them or all of one.
    bool rocks = true;
    terrain::DeepGeologyParams geology;

    /// The valleys that water cuts in it, and their gullies: with them or not.
    bool carved = true;
    terrain::DeepValleyParams valleys;

    /// The rivers and lakes; none if their least discharge is under 0.
    DeepRiverParams rivers;

    /// Trees, stones... over the ground (GroundCover), this many times as
    /// often as its biomes have them; 0: none.
    double cover = 1.0;

    friend bool operator==(const DeepPlanetConfig&, const DeepPlanetConfig&) = default;
};

/// Do both make the same ground on a planet? They may differ in the valleys,
/// the rocks or the rivers that neither has.
[[nodiscard]] bool same_ground(const DeepPlanetConfig& a, const DeepPlanetConfig& b);

/// The parameters of the terrain of a deep planet on these models.
[[nodiscard]] terrain::DeepTerrainParams deep_terrain_params(const PlanetModels& models, const DeepPlanetConfig& deep);

/// How long the parts of a deep planet took to make (s), and where they were
/// taken from.
struct DeepPlanetReport {
    double models_s = 0.0;  ///< with their climate at any place; 0 if they were kept
    double valleys_s = 0.0;
    double waters_s = 0.0;
    double pieces_s = 0.0;  ///< the models of the trees, for balls of small cells
    terrain::DeepValleysSource valleys_source{};
    DeepWatersSource waters_source{};
};

/// A deep planet. Its parts are shared and never change.
struct DeepPlanet {
    DeepPlanetConfig config;  ///< that of its models is models.config
    PlanetModels models;
    std::shared_ptr<const DeepClimate> climate;
    std::shared_ptr<const terrain::DeepValleys> valleys;  ///< null without them
    std::shared_ptr<const terrain::DeepWaters> waters;    ///< null without them
    std::shared_ptr<const terrain::DeepTerrain> terrain;  ///< its ground, with all of them
    /// Which of its trees have their leaves (all at first), as its cover has
    /// it: to set() by the season, and then ChunkStore::renew().
    std::shared_ptr<TreeLeaves> leaves;
    /// Which of its sea is frozen (none at first), as its terrain has it: to
    /// set() by the season, and then ChunkStore::renew_ice().
    std::shared_ptr<terrain::SeaIce> sea_ice;
    DeepPlanetReport report;
};

/// What build_deep_planet() makes the top of the ground and what stands on it
/// with, in place of its own. Each function is called once, with the planet as far as
/// it is made (its models, climate, valleys and waters; not its terrain yet)
/// and the one it would have by default, to wrap or to leave: a function that
/// returns `standard` changes nothing. Those left empty do the same. What
/// they return must be safe to call from several threads.
struct DeepPlanetParts {
    /// The trees, bushes and stones GroundCover stands on it, and where.
    PieceCatalogue pieces = {};
    /// The top of the ground: BiomeSurface by default. Null: bare rock.
    std::function<std::shared_ptr<const terrain::DeepSurface>(const DeepPlanet& made,
                                                              std::shared_ptr<const terrain::DeepSurface> standard)>
        surface = {};
    /// What stands on it: GroundCover by default, or null if
    /// DeepPlanetConfig::cover is 0. Null: nothing.
    std::function<std::shared_ptr<const terrain::DeepCover>(const DeepPlanet& made,
                                                            std::shared_ptr<const terrain::DeepCover> standard)>
        cover = {};
};

/// Builds a deep planet. The valleys and the rivers, once made, are kept in
/// the `cache` folder, if there is one, for the next time (see
/// carve_valleys() and deep_waters()); once the files there take more than 2 GB,
/// those unused for the longest are removed. Of `previous` (left untouched; null: nothing) it
/// takes the models it can, and its climate if they are the same. Throws
/// std::invalid_argument for parameters out of range. Reports how far it has
/// gone into `progress`, and throws Cancelled if it is cancelled. The ground is
/// made with `parts`, which same_ground() knows nothing of: with others, build
/// it again.
[[nodiscard]] DeepPlanet build_deep_planet(const PlanetConfig& planet, const DeepPlanetConfig& deep = {},
                                           const std::filesystem::path& cache = {},
                                           const DeepPlanet* previous = nullptr, ProgressSpan progress = {},
                                           const DeepPlanetParts& parts = {});

/// What build_deep_planet() takes if nothing is in the cache, in the unit of
/// planet_models_cost(); on the models of `previous`, if they are the same.
[[nodiscard]] double deep_planet_cost(const PlanetConfig& planet, const DeepPlanetConfig& deep = {},
                                      const DeepPlanet* previous = nullptr);

/// The parameters of a deep planet by name (`deep.*`), over its fields.
[[nodiscard]] std::vector<NamedValue> deep_parameters(DeepPlanetConfig& deep);

/// Parses "name=value" and sets it: in `deep` if the name starts with
/// kDeepPrefix, else in `planet`. Throws std::invalid_argument for an unknown
/// name or a bad value.
void set_parameter(PlanetConfig& planet, DeepPlanetConfig& deep, std::string_view assignment);

/// Reads `name = value` lines, but those of the viewer
/// (is_viewer_parameter()); the parameters missing keep their value. Throws
/// std::invalid_argument (with the line number) on the first bad line, and
/// then changes nothing.
void load_parameters(PlanetConfig& planet, DeepPlanetConfig& deep, std::istream& in);

/// Writes every parameter of both, as load_parameters() reads them.
void save_parameters(const PlanetConfig& planet, const DeepPlanetConfig& deep, std::ostream& out);

}  // namespace sphorex::procgen
