// Sphorex procgen — a whole planet from its configuration.
//
// build_planet_models() runs every model of a PlanetConfig in order, each on
// the result of the ones before:
//
//   terrain → star → moon, climate and precipitation (or the ice age that ends in
//   them) → clouds → rivers → biomes
//
// Given the planet built before, it takes from it whatever the change of
// configuration left as it was, and goes on from its climate when only the
// sea moved, so changing one parameter runs only the models that depend on it.
//
// An ice age holds water in its ice sheets: the planet's sea is lower than
// the one its climate was solved with, and the rivers run on over the shelf
// it uncovers to the coast of the ice age.
//
// What every cell of the planet holds (PlanetCells) is built from these models.
#pragma once

#include "sphorex/surface/biomes.hpp"
#include "sphorex/clouds/clouds.hpp"
#include "sphorex/clouds/cloudy_climate.hpp"
#include "sphorex/surface/glaciation.hpp"
#include "sphorex/surface/rivers.hpp"
#include "sphorex/procgen/parameters.hpp"
#include "sphorex/progress.hpp"
#include "sphorex/star/moon.hpp"
#include "sphorex/star/star_system.hpp"
#include "sphorex/terrain/voxel_planet.hpp"

#include <memory>

namespace sphorex::procgen {

/// The models of one planet. build_planet_models() sets all of them, except
/// `glaciation` without an ice age and `moon` without one that stays; by
/// default there is no planet. Each is shared and never changes: a model
/// kept from the planet before is the same object, so comparing the
/// pointers tells what was built again.
struct PlanetModels {
    /// What they were built from.
    PlanetConfig config;
    double ice_age_years = 0.0;

    /// The planet's columns. In an ice age its sea is lowered by the ice
    /// sheets' water, which the rivers run to.
    std::shared_ptr<const terrain::VoxelPlanet> planet;
    /// The same terrain under the sea of the configuration, on which the
    /// climate is solved: `planet` itself without an ice age.
    std::shared_ptr<const terrain::VoxelPlanet> climate_planet;
    /// Star, orbit and spin (in an ice age, at its end).
    std::shared_ptr<const star::StarSystem> star_system;
    /// The moon around the planet under `star_system`, when it has one that
    /// can stay there (moon_fate == Kept); null otherwise.
    std::shared_ptr<const star::Moon> moon;
    star::MoonFate moon_fate = star::MoonFate::None;
    /// Climate of the planet's land and sea under its star and its clouds,
    /// with its winds, moisture and precipitation.
    climate::SurfaceClimate climate;
    /// Ice sheets and orbit after ice_age_years (null when it is 0); then
    /// `climate` and `star_system` are its own, those of that time.
    std::shared_ptr<const surface::Glaciation> glaciation;
    /// The clouds of `climate` as seen, from the planet's seed.
    std::shared_ptr<const clouds::CloudField> clouds;
    /// Rivers and lakes of `climate` on `planet`.
    std::shared_ptr<const surface::Rivers> rivers;
    /// Biomes of `climate` on the land of `planet`.
    std::shared_ptr<const surface::Biomes> biomes;
};

/// Builds the planet of a configuration after an ice age of at least
/// `ice_age_years` (whole glacial steps; 0 = none), reusing what it can of
/// `previous` (which is left untouched; null or without a planet = nothing).
/// An ice age goes on from the previous one when that is not ahead. Throws
/// std::invalid_argument for parameters out of range. Reports how far it has
/// gone into `progress`, each model a share of it as planet_models_cost()
/// weighs them, and throws Cancelled between two models (or two glacial
/// steps) if it is cancelled.
[[nodiscard]] PlanetModels build_planet_models(const PlanetConfig& config, double ice_age_years = 0.0,
                                               const PlanetModels* previous = nullptr, ProgressSpan progress = {});

/// What build_planet_models() takes to build these models from nothing, in
/// about milliseconds on a laptop of 12 threads: it is only an estimate,
/// for sharing out a progress bar among the models and whatever else is
/// worked out with them, in the same unit.
[[nodiscard]] double planet_models_cost(const PlanetConfig& config, double ice_age_years = 0.0);

/// True if two configurations give the same terrain (they may differ in sea
/// level, in the star system and in the climate): no parameter that feeds
/// Affects::Terrain changed.
[[nodiscard]] bool same_terrain(const PlanetConfig& a, const PlanetConfig& b);
/// True if two configurations give the same climate: none of its inputs
/// changed (climate_inputs(ice_age)). It depends on every parameter but
/// rivers.*, moon.* (it has no tides) and those of clouds.* that only change
/// how the clouds look (those that make their genera, Affects::CloudGenera,
/// do count). `ice_age`: false when no ice age is run, so the glacial and
/// orbital cycle parameters (glacial.*, cycles.*) do not matter either.
[[nodiscard]] bool same_climate(const PlanetConfig& a, const PlanetConfig& b, bool ice_age = true);

}  // namespace sphorex::procgen
