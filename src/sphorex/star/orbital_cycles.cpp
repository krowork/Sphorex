#include "sphorex/star/orbital_cycles.hpp"

#include "sphorex/types.hpp"

#include <algorithm>
#include <cmath>

namespace sphorex::star {

StarSystemParams orbital_state(const StarSystemParams& resolved, const OrbitalCycleParams& cycles, double years) {
    StarSystemParams p = resolved;
    p.random = false;
    const double kyr = years / 1000.0;
    if (cycles.precession_kyr != 0.0) {
        p.axis_azimuth_deg = std::fmod(resolved.axis_azimuth_deg + 360.0 * kyr / cycles.precession_kyr, 360.0);
    }
    if (cycles.obliquity_kyr > 0.0) {
        p.obliquity_deg = resolved.obliquity_deg +
                          cycles.obliquity_amplitude_deg * std::sin(2.0 * kPi * kyr / cycles.obliquity_kyr);
    }
    if (cycles.eccentricity_kyr > 0.0) {
        p.eccentricity = std::clamp(resolved.eccentricity + cycles.eccentricity_amplitude *
                                                                std::sin(2.0 * kPi * kyr / cycles.eccentricity_kyr),
                                    0.0, 0.9);
    }
    return p;
}

}  // namespace sphorex::star
