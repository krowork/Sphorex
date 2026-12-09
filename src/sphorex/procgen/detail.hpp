// Sphorex procgen — small helpers shared by the procgen sources (not part
// of the public headers).
#pragma once

#include "sphorex/types.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sphorex::procgen::detail {

/// Checks an input: `require(ok, "what must hold")` throws
/// std::invalid_argument("<where>: what must hold") unless ok (only the
/// text when `where` is empty). Each source keeps one, named after itself.
struct Require {
    const char* where;

    void operator()(bool ok, const char* what) const {
        if (ok) return;
        throw std::invalid_argument(*where ? std::string(where) + ": " + what : std::string(what));
    }
};

/// Fractional part in [0, 1).
inline double fraction(double x) {
    const double f = x - std::floor(x);
    return f < 1.0 ? f : 0.0;
}

}  // namespace sphorex::procgen::detail
