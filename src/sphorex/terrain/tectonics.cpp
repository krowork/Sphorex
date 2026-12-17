#include "sphorex/terrain/tectonics.hpp"
#include "../detail.hpp"
#include "../parallel.hpp"

#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <span>
#include <stdexcept>

namespace sphorex::terrain {

namespace {

constexpr int kMaxPlates = 255;

/// Uniform over the sphere: a point of the unit ball, drawn in the cube around
/// it (only arithmetic and a square root, so the same on every platform).
Vec3 random_direction(Random& rng) {
    for (;;) {
        const Vec3 v{rng.uniform(-1.0, 1.0), rng.uniform(-1.0, 1.0), rng.uniform(-1.0, 1.0)};
        const double r2 = v.length_squared();
        if (r2 > 1e-12 && r2 <= 1.0) return v.normalized();
    }
}

/// Fibonacci lattice: `count` almost evenly spaced unit directions.
Vec3 fibonacci_direction(int i, int count) {
    const double golden = kPi * (3.0 - std::sqrt(5.0));
    const double z = 1.0 - (2.0 * i + 1.0) / count;
    const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
    const double phi = golden * i;
    return {r * std::cos(phi), r * std::sin(phi), z};
}

double gaussian(double d, double offset, double width) {
    const double x = (d - offset) / width;
    return std::exp(-x * x);
}

/// fbm() averages its octaves, so on the sphere it rarely exceeds ±0.6:
/// this rescales it to a peak of about ±1.
constexpr double kFbmToUnit = 1.0 / 0.6;

/// Directions used to estimate the area of each plate.
constexpr int kAreaSamples = 20000;

constexpr detail::Require require{""};

}  // namespace

const char* to_string(CrustType crust) {
    return crust == CrustType::Continental ? "continental" : "oceanic";
}

const char* to_string(BoundaryType boundary) {
    switch (boundary) {
        case BoundaryType::Convergent: return "convergent";
        case BoundaryType::Divergent: return "divergent";
        case BoundaryType::Transform: return "transform";
    }
    return "?";
}

TectonicPlanet::TectonicPlanet(const TectonicParams& params)
    : params_(params),
      warp_x_(derive_seed(params.seed, 1)),
      warp_y_(derive_seed(params.seed, 2)),
      warp_z_(derive_seed(params.seed, 3)),
      variability_(derive_seed(params.seed, 4)),
      roughness_(derive_seed(params.seed, 5)),
      base_variation_(derive_seed(params.seed, 6)) {
    require(params.plate_count >= 2 && params.plate_count <= kMaxPlates, "plate_count must be in [2, 255]");
    require(params.continental_fraction >= 0.0 && params.continental_fraction <= 1.0,
            "continental_fraction must be in [0, 1]");
    require(params.planet_radius_km > 0.0, "planet_radius_km must be > 0");
    require(params.plate_size_variation >= 0.0 && params.plate_size_variation <= 1.0,
            "plate_size_variation must be in [0, 1]");
    require(params.boundary_warp >= 0.0, "boundary_warp must be >= 0");
    require(params.plate_center_candidates >= 1, "plate_center_candidates must be >= 1");
    require(params.min_plate_speed >= 0.0 && params.max_plate_speed >= params.min_plate_speed,
            "plate speeds must satisfy 0 <= min_plate_speed <= max_plate_speed");
    for (const int o : {params.boundary_warp_octaves, params.feature_octaves, params.roughness_octaves,
                        params.relief.base_variation_octaves}) {
        require(o >= 1 && o <= 16, "noise octaves must be in [1, 16]");
    }
    require(params.relief.continental_variation_km >= 0.0 && params.relief.oceanic_variation_km >= 0.0,
            "base level variations must be >= 0");
    require(params.transform_ratio >= 0.0, "transform_ratio must be >= 0");
    require(params.speed_influence >= 0.0 && params.speed_influence <= 1.0, "speed_influence must be in [0, 1]");
    require(params.feature_variability >= 0.0 && params.feature_variability <= 1.0,
            "feature_variability must be in [0, 1]");
    const ReliefParams& r = params.relief;
    for (const double w : {r.margin_width_km, r.collision_width_km, r.trench_width_km, r.volcanic_arc_width_km,
                           r.island_arc_width_km, r.ridge_width_km, r.rift_width_km, r.transform_width_km}) {
        require(w > 0.0, "relief widths must be > 0");
    }

    Random rng(derive_seed(params.seed, 0));
    const auto n = static_cast<std::size_t>(params.plate_count);

    // 1) Plate centres: best-candidate sampling keeps them spread out, so no
    //    two plates start almost on top of each other.
    plates_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        Vec3 best = random_direction(rng);
        double best_score = -1.0;
        for (int c = 0; c < params.plate_center_candidates && i > 0; ++c) {
            const Vec3 candidate = c == 0 ? best : random_direction(rng);
            double closest = std::numeric_limits<double>::infinity();
            for (std::size_t j = 0; j < i; ++j) {
                closest = std::min(closest, angle_between(candidate, plates_[j].center));
            }
            if (closest > best_score) {
                best_score = closest;
                best = candidate;
            }
        }
        plates_[i].center = best;
    }

    // 2) Sizes (additive weights), fictitious rotations and densities.
    const double spacing = std::sqrt(4.0 * kPi / static_cast<double>(n));
    for (Plate& p : plates_) {
        p.weight = params.plate_size_variation * 0.5 * spacing * rng.unit();
        p.rotation = random_direction(rng) *
                     (params.min_plate_speed + (params.max_plate_speed - params.min_plate_speed) * rng.unit());
        p.density = rng.unit();
    }

    // 3) Area of every plate, estimated on an even lattice of directions.
    std::vector<int> hits(n, 0);
    const int samples = kAreaSamples;
    std::vector<int> nearest(static_cast<std::size_t>(samples));
    detail::in_parallel(nearest.size(), [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            nearest[i] = nearest_plates(warp(fibonacci_direction(static_cast<int>(i), samples))).first;
        }
    });
    for (const int plate : nearest) ++hits[static_cast<std::size_t>(plate)];
    for (std::size_t i = 0; i < n; ++i) {
        plates_[i].area_fraction = static_cast<double>(hits[i]) / samples;
    }

    // 4) Continental plates: visit the plates in random order and take each
    //    one if that brings the total closer to the target fraction.
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), std::size_t{0});
    rng.shuffle(std::span(order));
    double total = 0.0;
    for (const std::size_t i : order) {
        const double with = total + plates_[i].area_fraction;
        if (std::abs(with - params.continental_fraction) < std::abs(total - params.continental_fraction)) {
            plates_[i].crust = CrustType::Continental;
            total = with;
        }
    }
    continental_area_ = total;
}

Vec3 TectonicPlanet::warp(const Vec3& dir) const {
    const Vec3 d = dir.normalized();
    if (params_.boundary_warp <= 0.0) return d;
    const Vec3 q = d * params_.boundary_warp_frequency;
    const int o = params_.boundary_warp_octaves;
    const Vec3 offset = fbm3(warp_x_, warp_y_, warp_z_, q, o);
    const Vec3 warped = (d + offset * params_.boundary_warp).normalized();
    return warped.length_squared() > 0.0 ? warped : d;
}

TectonicPlanet::Nearest TectonicPlanet::nearest_plates(const Vec3& warped) const {
    double d1 = std::numeric_limits<double>::infinity();
    double d2 = d1;
    Nearest out;
    for (std::size_t i = 0; i < plates_.size(); ++i) {
        // Most plates are too far to be one of the two, and the chord to their
        // centre, shorter than its arc, is enough to tell.
        const double reach = d2 + plates_[i].weight;
        if (reach > 0.0 && (warped - plates_[i].center).length_squared() > reach * reach * (1.0 + 1e-9)) continue;
        const double d = angle_between(warped, plates_[i].center) - plates_[i].weight;
        if (d < d1) {
            d2 = d1;
            out.second = out.first;
            d1 = d;
            out.first = static_cast<int>(i);
        } else if (d < d2) {
            d2 = d;
            out.second = static_cast<int>(i);
        }
    }
    out.gap = d2 - d1;
    return out;
}

TerrainSample TectonicPlanet::sample(const Vec3& dir_in) const {
    const Vec3 dir = dir_in.length_squared() > 0.0 ? dir_in.normalized() : Vec3{1.0, 0.0, 0.0};
    const Nearest near = nearest_plates(warp(dir));
    const Plate& a = plates_[static_cast<std::size_t>(near.first)];
    const Plate& b = plates_[static_cast<std::size_t>(near.second)];

    TerrainSample s;
    s.plate = near.first;
    s.neighbor_plate = near.second;
    s.crust = a.crust;
    s.neighbor_crust = b.crust;
    // The boundary is where both (weighted) distances are equal, so the
    // distance to it is about half the gap.
    s.boundary_distance_km = 0.5 * near.gap * params_.planet_radius_km;

    // Boundary normal at this point: tangent direction from plate A towards B.
    Vec3 normal = b.center - a.center;
    normal -= dir * dot(normal, dir);
    normal = normal.normalized();
    const Vec3 relative = a.motion_at(dir) - b.motion_at(dir);
    s.closing_rate = dot(relative, normal);
    s.shear_rate = (relative - normal * s.closing_rate).length();
    if (std::abs(s.closing_rate) < params_.transform_ratio * s.shear_rate) {
        s.boundary = BoundaryType::Transform;
    } else {
        s.boundary = s.closing_rate > 0.0 ? BoundaryType::Convergent : BoundaryType::Divergent;
    }

    // Base level, blended towards the midpoint across a continent/ocean boundary.
    const ReliefParams& r = params_.relief;
    const double undulation =
        kFbmToUnit * base_variation_.fbm(dir * r.base_variation_frequency, r.base_variation_octaves);
    auto base_of = [&](CrustType c) {
        return c == CrustType::Continental ? r.continental_elevation_km + r.continental_variation_km * undulation
                                           : r.oceanic_elevation_km + r.oceanic_variation_km * undulation;
    };
    double elevation = base_of(a.crust);
    if (a.crust != b.crust) {
        const double mid = 0.5 * (base_of(a.crust) + base_of(b.crust));
        elevation = mid + (elevation - mid) * detail::smoothstep(0.0, 1.0, s.boundary_distance_km / r.margin_width_km);
    }

    const double relief = boundary_relief(s, dir, elevation);
    if (s.boundary == BoundaryType::Convergent) s.uplift_km = std::max(0.0, relief);
    elevation += relief;
    if (params_.roughness_km > 0.0) {
        elevation += params_.roughness_km * kFbmToUnit * roughness_.fbm(dir * params_.roughness_frequency, params_.roughness_octaves);
    }
    s.elevation_km = elevation;
    return s;
}

double TectonicPlanet::boundary_relief(const TerrainSample& s, const Vec3& dir, double base_km) const {
    const ReliefParams& r = params_.relief;
    const double d = s.boundary_distance_km;
    const bool own_continental = s.crust == CrustType::Continental;
    const bool other_continental = s.neighbor_crust == CrustType::Continental;

    double relief = 0.0;
    double rate = 0.0;
    switch (s.boundary) {
        case BoundaryType::Convergent:
            rate = s.closing_rate;
            if (own_continental && other_continental) {
                relief = r.collision_height_km * gaussian(d, 0.0, r.collision_width_km);
            } else if (!own_continental && other_continental) {
                relief = -r.trench_depth_km * gaussian(d, r.trench_offset_km, r.trench_width_km);
            } else if (own_continental) {
                relief = r.volcanic_arc_height_km * gaussian(d, r.volcanic_arc_offset_km, r.volcanic_arc_width_km);
            } else {
                // Ocean–ocean: the denser plate sinks under the other one.
                const Plate& own = plates_[static_cast<std::size_t>(s.plate)];
                const Plate& other = plates_[static_cast<std::size_t>(s.neighbor_plate)];
                const bool subducts = own.density > other.density ||
                                      (own.density == other.density && s.plate > s.neighbor_plate);
                relief = subducts ? -r.trench_depth_km * gaussian(d, r.trench_offset_km, r.trench_width_km)
                                  : r.island_arc_height_km *
                                        gaussian(d, r.island_arc_offset_km, r.island_arc_width_km);
            }
            break;
        case BoundaryType::Divergent:
            rate = -s.closing_rate;
            if (own_continental && other_continental) {
                relief = -r.rift_depth_km * gaussian(d, 0.0, r.rift_width_km) +
                         r.rift_shoulder_height_km * gaussian(d, r.rift_shoulder_offset_km, r.rift_width_km);
            } else if (!own_continental) {
                // The sea floor subsides roughly as the square root of its age,
                // i.e. of the distance to the ridge.
                relief = r.ridge_height_km * std::max(0.0, 1.0 - std::sqrt(d / r.ridge_width_km));
            }
            break;
        case BoundaryType::Transform:
            rate = s.shear_rate;
            relief = r.transform_height_km * gaussian(d, 0.0, r.transform_width_km);
            break;
    }
    // Far from the boundary it is too little to change the last bit of the
    // base level, whatever the scale below (the noise is within ±1.5, as each
    // corner's gradient is by the mean of its offsets: so the scale is ≤ 4).
    constexpr double kMaxScale = 4.0;
    if (base_km + kMaxScale * relief == base_km) return 0.0;

    // Faster boundaries build more relief, up to a relative speed of 1.
    const double speed = std::min(1.0, std::abs(rate));
    double scale = (1.0 - params_.speed_influence) + params_.speed_influence * speed;
    if (params_.feature_variability > 0.0) {
        const double v = variability_.fbm(dir * params_.feature_frequency, params_.feature_octaves);
        scale *= std::max(0.0, 1.0 + params_.feature_variability * 2.0 * v);
    }
    return relief * scale;
}

}  // namespace sphorex::terrain
