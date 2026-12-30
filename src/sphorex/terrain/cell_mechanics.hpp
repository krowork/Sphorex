// The mechanics that the parts of CellFall share: how a section bends, and
// what is joined to what.
#pragma once

#include "sphorex/terrain/deep_material.hpp"
#include "sphorex/types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sphorex::terrain::fall {

/// The second moment of a triangle about its middle, over its area squared.
inline constexpr double kOwnMoment = 0.0962;

/// The side of a triangle, by its area.
[[nodiscard]] inline double side_of(double area) { return std::sqrt(area * 4.0 / std::sqrt(3.0)); }

/// A way along the ground there, any (unit).
[[nodiscard]] inline Vec3 level_way(const Vec3& up) {
    return cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
}
/// One turned from that about it (radians).
[[nodiscard]] inline Vec3 turned_way(const Vec3& up, const Vec3& way, double around) {
    return way * std::cos(around) + cross(up, way) * std::sin(around);
}

/// A level section across what stands, of some triangles.
class Section {
public:
    void add(const Vec3& place, double area, const Matter& matter) {
        parts_.push_back({place, area});
        area_ += area;
        middle_ += place * area;
        strength_ += area * matter.strength;
        bend_ += area * matter.bend;
        crush_ += area * matter.crush;
    }
    [[nodiscard]] bool empty() const noexcept { return parts_.empty(); }
    [[nodiscard]] double area() const noexcept { return area_; }
    [[nodiscard]] Vec3 middle() const { return middle_ / area_; }
    // The means of its materials (Matter).
    [[nodiscard]] double strength() const noexcept { return strength_ / area_; }
    [[nodiscard]] double bend() const noexcept { return bend_ / area_; }
    [[nodiscard]] double crush() const noexcept { return crush_ / area_; }

    /// Bent a way (unit): its second moment about its middle (m⁴), and how far
    /// from there the farthest of it is (m).
    struct Bent {
        double second = 0.0;
        double farthest = 0.0;
        [[nodiscard]] double modulus() const noexcept { return second / farthest; }  ///< m³
    };
    [[nodiscard]] Bent bent(const Vec3& ahead) const {
        const Vec3 from = middle();
        Bent out;
        for (const auto& [place, area] : parts_) {
            const double away = dot(place - from, ahead);
            out.second += area * away * away + kOwnMoment * area * area;
            out.farthest = std::max(out.farthest, std::abs(away) + 0.5 * std::sqrt(area));
        }
        return out;
    }

private:
    struct Part {
        Vec3 place;
        double area = 0.0;
    };
    std::vector<Part> parts_;
    double area_ = 0.0, strength_ = 0.0, bend_ = 0.0, crush_ = 0.0;
    Vec3 middle_;
};

/// Cells by number, and to which of them each is joined.
using JoinedTo = std::vector<std::vector<std::uint32_t>>;

/// Marks in `in` all that is joined to some, those too, but for what `stop`s.
template <typename Stop>
void spread(const JoinedTo& joined, std::vector<std::uint32_t> from, std::vector<char>& in, const Stop& stop) {
    for (const std::uint32_t cell : from) in[cell] = 1;
    while (!from.empty()) {
        const std::uint32_t cell = from.back();
        from.pop_back();
        for (const std::uint32_t to : joined[cell]) {
            if (in[to] || stop(to)) continue;
            in[to] = 1;
            from.push_back(to);
        }
    }
}

}  // namespace sphorex::terrain::fall
