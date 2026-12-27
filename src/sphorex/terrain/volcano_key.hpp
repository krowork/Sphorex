// Sphorex — the volcanoes of the hotspots in a key (not part of the public
// headers).
#pragma once

#include "../detail.hpp"

#include "sphorex/terrain/tectonics.hpp"

namespace sphorex::terrain::detail_keys {

/// Adds the volcanoes to a key of the ground. A key made of the ground at
/// some places misses them, narrow as they are. Without any, nothing is
/// added: such a key is as it was before there were volcanoes.
inline void add_volcanoes(sphorex::detail::Fnv1a& h, const TectonicPlanet& planet) {
    for (const Volcano& v : planet.volcanoes()) {
        h.add(v.center);
        h.add(v.top_km);
        h.add(v.width_km);
    }
}

}  // namespace sphorex::terrain::detail_keys
