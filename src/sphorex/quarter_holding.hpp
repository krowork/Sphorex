// Sphorex — which quarter of a quad holds a direction (not part of the public
// headers).
#pragma once

#include "detail.hpp"
#include "sphorex/math_geo.hpp"

#include <cstdint>

namespace sphorex::detail {

/// The corner whose quarter holds a direction, from the middle of the quad and
/// those of its edges (`side(e)`, asked for as they are needed): the quarter
/// at corner k is between the arcs from the middle to those of edges k − 1 and k.
template <class Side>
std::uint32_t quarter_holding(const Vec3& middle, const Side& side, const Vec3& dir) {
    const auto past = [&](std::uint32_t e) { return fine_triple(middle, side(e), dir) >= 0.0; };
    if (past(0)) {
        if (!past(1)) return 1;
        return past(2) ? 3 : 2;
    }
    if (past(3)) return 0;
    return past(2) ? 3 : 2;
}

}  // namespace sphorex::detail
