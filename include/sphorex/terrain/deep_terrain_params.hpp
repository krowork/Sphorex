// Sphorex terrain — the parameters of a DeepTerrain: those of its relief
// (deep_relief.hpp), of its caves (deep_caves.hpp) and of its rocks
// (deep_geology.hpp).
#pragma once

#include "sphorex/terrain/tectonics.hpp"

#include <limits>
#include <optional>

namespace sphorex::terrain {

/// The caves under the ground (deep_caves.hpp).
struct DeepCaveParams {
    /// Under the ground at most this deep (m); 0: no caves.
    double depth_m = 120.0;
    /// The wavelength of the fields whose zeros the tunnels follow (m), and
    /// how far from them a tunnel reaches, in their units (a tunnel is some
    /// radius·wavelength wide).
    double wavelength_m = 80.0;
    double radius = 0.045;
    /// How much wider the chambers are, where the third field is high.
    double chambers = 2.0;
    /// The regions with caves: where a field this long (m) is over the
    /// threshold (of [-1, 1]).
    double region_wavelength_m = 3'000.0;
    double region_threshold = 0.05;
    /// The rock over a tunnel at least this thick (m), but at the entrances:
    /// where a field this long (m) is over its threshold.
    double roof_m = 8.0;
    double entrance_wavelength_m = 250.0;
    double entrance_threshold = 0.45;

    friend bool operator==(const DeepCaveParams&, const DeepCaveParams&) = default;
};

/// The rocks under the ground (deep_geology.hpp).
struct DeepGeologyParams {
    /// How thick a stratum is, on average (m). > 0.
    double stratum_m = 14.0;
    /// The strata are folded this many times as much (0: level but for the
    /// basins). >= 0.
    double folds = 1.0;
    /// This many times as many bodies of ore (0: none). >= 0.
    double ores = 1.0;

    friend bool operator==(const DeepGeologyParams&, const DeepGeologyParams&) = default;
};

/// The mountains: where convergent boundaries raise the plates, a higher and
/// ridged detail (deep_relief.hpp).
struct DeepMountainParams {
    /// Where a convergent boundary raises the plates this much (km) or more,
    /// the ground is all mountain; less, partly, from none at 0. > 0.
    double uplift_km = 2.0;
    /// The detail is this many times as high there (1: no higher). ≥ 0.
    double amplitude = 7.0;
    /// And each octave there this many times as high as the one before
    /// (as detail_gain elsewhere; higher: rougher, steeper). In [0, 1).
    double gain = 0.70;
    /// But the octaves shorter than this (m) fall by fine_gain instead: so
    /// the ranges and their peaks are rough, and the ground under the feet
    /// no steeper than a slope of rock. > 0.
    double fine_wavelength_m = 1'000.0;
    /// In [0, 1). Under 0.5 the short waves are less steep than the long.
    /// With `gain` for all the octaves, down to the metre, the ground would
    /// be a field of spikes: its slopes over 1 m some 76° (a tenth over
    /// 85°). With 0.40 they are about as steep at every scale: along any one
    /// direction, over 1 m some 17° (a tenth over 38°, a hundredth over 51°),
    /// over 30 m 16° (36°, 49°), over 300 m 13° (30°, 42°), against 5°, 2.4°
    /// and 1.3° out of the mountains. Down the steepest way, over 30 m they
    /// are some 27°, as in the Earth's young ranges.
    double fine_gain = 0.40;
    /// The share of each octave there that is ridged (0..1; 0: none).
    double ridges = 0.75;

    friend bool operator==(const DeepMountainParams&, const DeepMountainParams&) = default;
};

/// The regions out of the mountains: plains, hills and old massifs
/// (deep_relief.hpp). `plains` 1 and `massifs` 0: hills everywhere.
struct DeepRegionParams {
    /// The longest wave of the field that tells them apart (km). > 0.
    double wavelength_km = 2'000.0;
    /// The detail is this many times as high in the plains. In (0, 1].
    double plains = 0.1;
    /// A massif is this much of a mountain (DeepMountainParams). In [0, 1].
    double massifs = 0.45;

    friend bool operator==(const DeepRegionParams&, const DeepRegionParams&) = default;
};

struct DeepTerrainParams {
    /// The plates. planet_radius_km is the radius of the sea level.
    TectonicParams tectonics;
    /// Spacing of the samples of the plates' relief.
    double tectonic_spacing_km = 15.0;
    /// The longest wave of the detail, and its amplitude.
    double detail_wavelength_m = 50'000.0;
    double detail_amplitude_m = 400.0;
    /// Amplitude of each octave over the one before (each half as long).
    double detail_gain = 0.6;
    DeepMountainParams mountains;
    DeepRegionParams regions;
    /// Where the sea stands on the plates' relief (m): the elevations of the
    /// ground are given over it, and the sea is still the sphere of
    /// planet_radius_km. So the same plates can be under any sea.
    double sea_level_m = 0.0;
    /// The plates' relief is clamped to these (m, on the plates' relief as
    /// sea_level_m), as ColumnTerrain clamps it to a fixed range.
    double lowest_relief_m = -std::numeric_limits<double>::infinity();
    double highest_relief_m = std::numeric_limits<double>::infinity();
    DeepCaveParams caves;
    /// None: all of it is DeepMaterial::Rock.
    std::optional<DeepGeologyParams> geology;

    friend bool operator==(const DeepTerrainParams&, const DeepTerrainParams&) = default;
};

}  // namespace sphorex::terrain
