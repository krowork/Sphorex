// Sphorex star — orbital cycles: the slow drift of the orbit and the spin.
//
// Over tens of thousands of years (Milankovitch cycles) the spin axis
// precesses, so the season at periapsis changes; the obliquity nods; the
// eccentricity breathes. They drive the ice ages (climate/glaciation.hpp).
#pragma once

#include "sphorex/star/star_system.hpp"

namespace sphorex::star {

/// Slow cycles of the orbit and spin. Each one starts at the star system's
/// own values at t = 0.
struct OrbitalCycleParams {
    /// Period (kyr) of a full turn of axis_azimuth (precession of the
    /// equinoxes; 0 = none).
    double precession_kyr = 23.0;
    double obliquity_amplitude_deg = 1.2;  ///< obliquity swings ± this
    double obliquity_kyr = 41.0;           ///< over this period (> 0)
    double eccentricity_amplitude = 0.02;  ///< eccentricity swings ± this (kept in [0, 0.9])
    double eccentricity_kyr = 100.0;       ///< over this period (> 0)

    friend bool operator==(const OrbitalCycleParams&, const OrbitalCycleParams&) = default;
};

/// The star system `years` after t = 0 (resolved parameters: random = false).
[[nodiscard]] StarSystemParams orbital_state(const StarSystemParams& resolved, const OrbitalCycleParams& cycles,
                                             double years);

}  // namespace sphorex::star
