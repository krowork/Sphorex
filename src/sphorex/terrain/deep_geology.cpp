// The rocks (see the top of deep_geology.hpp): what the plates say of a
// column, and then, down it, its strata, its basement and its ores.
#include "sphorex/terrain/deep_geology.hpp"
#include "../detail.hpp"

#include "sphorex/random.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace sphorex::terrain {

namespace {

constexpr detail::Require require{"DeepGeology"};

using M = DeepMaterial;
using Province = DeepGeology::Province;

/// How thick the cover is, at the vertices (m): on an ocean's floor, where
/// continents open or collide, on an arc, and inland under plains and hills;
/// over an old massif, the basement stands this far over the plates' relief.
constexpr double kOceanCoverM = 300.0;
constexpr double kRiftCoverM = 1'500.0;
constexpr double kCollisionCoverM = 200.0;
constexpr double kArcCoverM = 700.0;
constexpr double kPlainsCoverM = 2'500.0;
constexpr double kHillsCoverM = 700.0;
constexpr double kMassifBareM = 1'500.0;
/// A hotspot's volcano is all of its lavas where it is this high (km).
constexpr double kVolcanoKm = 1.0;
/// Under the contact (m): the basalt of an ocean's floor ends, and the crust
/// of the oceans and of the continents, whose lower part is gabbro too.
constexpr double kOceanBasaltM = 1'500.0;
constexpr double kOceanCrustM = 7'000.0;
constexpr double kUpperCrustM = 18'000.0;
constexpr double kCrustM = 35'000.0;

/// The waves of the folds: how long and how high (m).
struct Wave {
    double length_m, height_m;
};
constexpr Wave kBasins{150'000.0, 1'200.0};
constexpr Wave kGentle{4'000.0, 45.0};
constexpr Wave kSteep{2'500.0, 400.0};
constexpr double kBasementSteeper = 2.5;
constexpr Wave kContact{9'000.0, 200.0};
constexpr double kPlutonM = 7'000.0, kPlutonOver = 0.12;
/// And under this, on the continents, intrusions of gabbro.
constexpr double kMaficUnder = -0.25;
/// Dykes stand where a field this long (m) is this near 0: some 6 m wide.
constexpr double kDykeM = 900.0, kDykeNear = 0.005;
/// Seams of coal lie at the foot of these shares of the shales, this thick (m).
constexpr double kSeams = 0.45, kSeamM = 1.4, kSeamMoreM = 2.0;
/// Veins of quartz, at the foot of these of the basement's.
constexpr double kVeins = 0.12, kVeinM = 1.2;
/// The ores go by districts 2^this cubes wide (3 km): those of one are mostly of
/// what goes with one part of the tables of ores_of(), and spread this much about it.
constexpr int kDistrictBits = 7;
constexpr double kDistrictSpread = 0.35;
/// In a rift, this share of those out of the lavas is of rare earths.
constexpr double kRiftRare = 0.2;
/// The share of the cubes with a body of ore, and its half-widths (m).
constexpr double kOres = 0.3, kOreLeastM = 2.5, kOreMostM = 7.0;

/// In [0, 1), the n-th number of a hash.
double share_of(std::uint64_t hash, std::uint64_t n) {
    return static_cast<double>(derive_seed(hash, n) >> 11) * 0x1.0p-53;
}

/// Rocks, and up to where in [0, 1) each is.
struct Part {
    double until;
    M rock;
};
M pick(std::span<const Part> parts, double at) {
    for (const Part& part : parts) {
        if (at < part.until) return part.rock;
    }
    return parts.back().rock;
}

std::span<const Part> cover_of(Province province) {
    static constexpr Part kOcean[]{{0.55, M::Shale}, {1.0, M::Limestone}};
    static constexpr Part kVolcano[]{{0.78, M::Basalt}, {1.0, M::Tuff}};
    static constexpr Part kArc[]{{0.42, M::Andesite}, {0.70, M::Tuff}, {0.85, M::Basalt}, {1.0, M::Shale}};
    static constexpr Part kCollision[]{{0.40, M::Limestone}, {0.62, M::Slate}, {0.80, M::Sandstone}, {1.0, M::Shale}};
    static constexpr Part kRift[]{{0.35, M::Sandstone}, {0.70, M::Basalt}, {0.88, M::Shale}, {0.94, M::Gypsum}, {1.0, M::RockSalt}};
    static constexpr Part kInterior[]{{0.32, M::Sandstone}, {0.63, M::Shale}, {0.92, M::Limestone}, {0.96, M::Gypsum}, {1.0, M::RockSalt}};
    switch (province) {
        case Province::Ocean: return kOcean;
        case Province::Volcano: return kVolcano;
        case Province::Arc: return kArc;
        case Province::Collision: return kCollision;
        case Province::Rift: return kRift;
        case Province::Interior: break;
    }
    return kInterior;
}

std::span<const Part> basement_of(Province province) {
    static constexpr Part kArc[]{{0.7, M::Andesite}, {1.0, M::Basalt}};
    static constexpr Part kCollision[]{{0.32, M::Schist}, {0.55, M::Slate}, {0.79, M::Gneiss}, {0.92, M::Marble}, {1.0, M::Peridotite}};
    static constexpr Part kOld[]{{0.62, M::Gneiss}, {0.92, M::Schist}, {1.0, M::Marble}};
    if (province == Province::Arc) return kArc;
    if (province == Province::Collision) return kCollision;
    return kOld;
}

/// What the bodies of ore in a rock are of, by what they are found with; none
/// in those without any.
std::span<const Part> ores_of(M rock) {
    static constexpr Part kSandstone[]{{0.32, M::IronOre}, {0.56, M::CopperOre}, {0.74, M::UraniumOre},
                                       {0.88, M::LeadOre}, {1.00, M::TitaniumOre}};
    static constexpr Part kShale[]{{0.26, M::IronOre}, {0.46, M::Phosphate}, {0.62, M::ManganeseOre},
                                   {0.78, M::ZincOre}, {0.90, M::CopperOre}, {1.00, M::CobaltOre}};
    static constexpr Part kLimestone[]{{0.22, M::LeadOre}, {0.44, M::ZincOre}, {0.64, M::Bauxite},
                                       {0.80, M::Phosphate}, {0.92, M::IronOre}, {1.00, M::ManganeseOre}};
    static constexpr Part kMarble[]{{0.32, M::Graphite}, {0.52, M::TungstenOre}, {0.70, M::ZincOre},
                                    {0.88, M::IronOre}, {1.00, M::CopperOre}};
    static constexpr Part kGranite[]{{0.32, M::Quartz}, {0.48, M::TinOre}, {0.62, M::LithiumOre},
                                     {0.72, M::TungstenOre}, {0.83, M::CopperOre}, {0.92, M::UraniumOre},
                                     {0.95, M::RareEarthOre}, {1.00, M::GoldOre}};
    static constexpr Part kSchist[]{{0.32, M::Quartz}, {0.50, M::Graphite}, {0.66, M::IronOre},
                                    {0.76, M::ManganeseOre}, {0.86, M::ZincOre}, {0.93, M::GoldOre},
                                    {1.00, M::CobaltOre}};
    static constexpr Part kGneiss[]{{0.38, M::IronOre}, {0.60, M::Quartz}, {0.74, M::Graphite}, {0.82, M::UraniumOre},
                                    {0.90, M::TitaniumOre}, {0.96, M::GoldOre}, {1.00, M::RareEarthOre}};
    static constexpr Part kAndesite[]{{0.46, M::CopperOre}, {0.62, M::SilverOre}, {0.76, M::LeadOre},
                                      {0.90, M::ZincOre}, {1.00, M::GoldOre}};
    static constexpr Part kBasalt[]{{0.34, M::CopperOre}, {0.58, M::IronOre}, {0.74, M::TitaniumOre},
                                    {0.88, M::ZincOre}, {0.96, M::NickelOre}, {1.00, M::CobaltOre}};
    static constexpr Part kTuff[]{{0.55, M::Sulfur}, {0.75, M::SilverOre}, {0.90, M::LithiumOre},
                                  {1.00, M::UraniumOre}};
    static constexpr Part kGabbro[]{{0.26, M::NickelOre}, {0.50, M::Chromite}, {0.74, M::TitaniumOre},
                                    {0.84, M::CopperOre}, {0.93, M::CobaltOre}, {1.00, M::PlatinumOre}};
    static constexpr Part kPeridotite[]{{0.45, M::Chromite}, {0.80, M::NickelOre}, {0.93, M::CobaltOre},
                                        {1.00, M::PlatinumOre}};
    static constexpr Part kSalt[]{{1.00, M::Sulfur}};
    switch (rock) {
        case M::Sandstone: return kSandstone;
        case M::Shale: return kShale;
        case M::Limestone: return kLimestone;
        case M::Marble: return kMarble;
        case M::Granite: return kGranite;
        case M::Slate:
        case M::Schist: return kSchist;
        case M::Gneiss: return kGneiss;
        case M::Andesite: return kAndesite;
        case M::Basalt: return kBasalt;
        case M::Tuff: return kTuff;
        case M::Gabbro: return kGabbro;
        case M::Peridotite: return kPeridotite;
        case M::Gypsum:
        case M::RockSalt: return kSalt;
        default: return {};
    }
}

}  // namespace

const char* to_string(DeepGeology::Province province) {
    switch (province) {
        case Province::Ocean: return "ocean floor";
        case Province::Volcano: return "volcano";
        case Province::Arc: return "volcanic arc";
        case Province::Collision: return "collision range";
        case Province::Rift: return "rift";
        case Province::Interior: return "continental interior";
    }
    return "unknown";
}

DeepGeology::DeepGeology(const DeepGeologyParams& params, const DeepRelief& relief)
    : params_(params),
      relief_(relief),
      seed_(derive_seed(relief.params().tectonics.seed, 141)),
      noise_(derive_seed(seed_, 1)) {
    require(params.stratum_m > 0.0 && std::isfinite(params.stratum_m), "geology.stratum_m must be > 0");
    require(params.folds >= 0.0 && std::isfinite(params.folds), "geology.folds must be >= 0");
    require(params.ores >= 0.0 && std::isfinite(params.ores), "geology.ores must be >= 0");
}

DeepGeology::PlateRocks DeepGeology::plate_rocks(const Vec3& v, Cache& cache) const {
    const auto [found, fresh] = cache.vertices.try_emplace(DeepRelief::VertexKey::of(v));
    PlateRocks& out = found->second;
    if (!fresh) return out;
    const TerrainSample s = relief_.tectonics().sample(v);
    const DeepRelief::PlateValue ground = relief_.plate_value(v, cache.relief);
    const DeepTerrainParams& p = relief_.params();
    const bool sea = s.crust == CrustType::Oceanic, sea_across = s.neighbor_crust == CrustType::Oceanic;
    const double raised = detail::smoothstep(0.0, p.mountains.uplift_km, s.uplift_km);
    out.plate = static_cast<std::uint64_t>(s.plate);
    out.oceanic = sea ? 1.0 : 0.0;
    out.volcano = std::min(1.0, s.volcano_km / kVolcanoKm);
    (!sea && !sea_across ? out.collision : out.arc) = raised;
    if (s.boundary == BoundaryType::Divergent && !sea && !sea_across) {
        const ReliefParams& r = p.tectonics.relief;
        out.rift = std::exp(-s.boundary_distance_km / std::max(1.0, r.rift_shoulder_offset_km));
    }
    out.relief_m = ground.relief;
    if (sea) {
        out.cover_m = std::lerp(kOceanCoverM, kArcCoverM, out.arc);
        return out;
    }
    // Inland: how much of a plain and of an old massif it is, by the relief's regions.
    const double least = p.regions.plains, most = p.regions.massifs;
    const double plain = least < 1.0 ? std::clamp((1.0 - ground.height) / (1.0 - least), 0.0, 1.0) : 0.0;
    const double old = most > 0.0 && raised < 1.0
                           ? std::clamp((ground.mountain - raised) / ((1.0 - raised) * most), 0.0, 1.0)
                           : 0.0;
    double cover = std::lerp(std::lerp(kHillsCoverM, kPlainsCoverM, plain), -kMassifBareM, old);
    cover = std::lerp(cover, kRiftCoverM, out.rift);
    cover = std::lerp(cover, kCollisionCoverM, out.collision);
    out.cover_m = std::lerp(cover, kArcCoverM, out.arc);
    return out;
}

void DeepGeology::look(Column& column, const Vec3& dir) const {
    Cache own;
    Cache& cache = column.cache != nullptr ? *column.cache : own;
    // The last column's triangle, if this one is well within it; near its
    // edges, the one the walk from the base triangle gives.
    const auto well_within = [&](const SphericalTri& t) {
        const double margin = 1e-9 * (t.b - t.c).length_squared();
        return detail::fine_triple(t.b, t.c, dir) > margin && detail::fine_triple(t.c, t.a, dir) > margin &&
               detail::fine_triple(t.a, t.b, dir) > margin;
    };
    if (!cache.last || !well_within(*cache.last)) {
        cache.last = relief_.tectonic_triangle(dir);
        cache.at_last = {plate_rocks(cache.last->a, cache), plate_rocks(cache.last->b, cache),
                         plate_rocks(cache.last->c, cache)};
    }
    const SphericalTri& t = *cache.last;
    const std::array<PlateRocks, 3>& at = cache.at_last;
    // As DeepRelief::interpolate().
    std::array<double, 3> w{std::max(0.0, dot(dir, cross(t.b, t.c))), std::max(0.0, dot(dir, cross(t.c, t.a))),
                            std::max(0.0, dot(dir, cross(t.a, t.b)))};
    const double sum = w[0] + w[1] + w[2];
    if (sum > 0.0) {
        for (double& share : w) share /= sum;
    } else {
        w = {1.0, 0.0, 0.0};
    }
    const auto mean = [&](double PlateRocks::* value) {
        return w[0] * at[0].*value + w[1] * at[1].*value + w[2] * at[2].*value;
    };
    // All the waves at once, each from a part of the noise of its own.
    enum : std::size_t { kOfContact, kOfSteep, kOfBasins, kOfGentle, kOfPlutons, kOfDykes, kWaves };
    constexpr std::array<double, kWaves> kLengths{kContact.length_m, kSteep.length_m, kBasins.length_m,
                                                  kGentle.length_m,  kPlutonM,        kDykeM};
    std::array<Vec3, kWaves> points;
    for (std::size_t k = 0; k < kWaves; ++k) {
        const double shift = 211.3 * static_cast<double>(k);
        points[k] = dir * (relief_.sea_radius() / kLengths[k]) + Vec3{shift, -0.7 * shift, 0.4 * shift};
    }
    std::array<double, kWaves> waves;
    noise_(points, cache.noise, waves);

    // The borders of the provinces are uneven, as the contact is.
    const double strayed = 0.25 * waves[kOfContact];
    const double collision = mean(&PlateRocks::collision);
    if (mean(&PlateRocks::volcano) + strayed > 0.5) column.province = Province::Volcano;
    else if (mean(&PlateRocks::arc) + strayed > 0.4) column.province = Province::Arc;
    else if (mean(&PlateRocks::oceanic) + strayed > 0.5) column.province = Province::Ocean;
    else if (collision + strayed > 0.4) column.province = Province::Collision;
    else if (mean(&PlateRocks::rift) + strayed > 0.4) column.province = Province::Rift;
    else column.province = Province::Interior;

    // Each plate has strata of its own.
    const std::size_t nearest = w[0] >= w[1] && w[0] >= w[2] ? 0 : w[1] >= w[2] ? 1 : 2;
    column.strata = derive_seed(seed_, 1'000 + at[nearest].plate);
    column.contact_m = mean(&PlateRocks::relief_m) - mean(&PlateRocks::cover_m) +
                       kContact.height_m * waves[kOfContact];
    const double steep = params_.folds * kSteep.height_m * waves[kOfSteep];
    const double basin = kBasins.height_m * waves[kOfBasins];
    column.cover_fold_m = basin + params_.folds * kGentle.height_m * waves[kOfGentle] + collision * steep;
    column.basement_fold_m = basin + kBasementSteeper * steep;
    column.pluton = waves[kOfPlutons] > kPlutonOver;
    column.mafic = waves[kOfPlutons] < kMaficUnder;
    column.dyke = std::abs(waves[kOfDykes]) < kDykeNear;
    column.known = true;
}

void DeepGeology::enter_stratum(Column& column, bool cover, double height_m) const {
    // The foot of the k-th, unevenly spaced: each some 0.3 to 1.7 times as thick as the mean.
    const auto foot = [&](std::int64_t k) {
        return params_.stratum_m *
               (static_cast<double>(k) + 0.7 * share_of(column.strata, static_cast<std::uint64_t>(k)));
    };
    auto k = static_cast<std::int64_t>(std::floor(height_m / params_.stratum_m));
    if (height_m < foot(k)) --k;
    column.of_cover = cover;
    column.stratum_low = column.thin_until = foot(k);
    column.stratum_high = foot(k + 1);
    const std::uint64_t hash = derive_seed(column.strata ^ 0x57A7Au, static_cast<std::uint64_t>(k));
    const Province province = column.province;
    if (cover) {
        column.stratum = pick(cover_of(province), share_of(hash, 0));
        if (column.stratum == M::Shale && province != Province::Ocean && share_of(hash, 2) < kSeams) {
            column.seam = M::Coal;
            column.thin_until += kSeamM + kSeamMoreM * share_of(hash, 3);
        }
    } else {
        column.stratum = pick(basement_of(province), share_of(hash, 1));
        if (share_of(hash, 2) < kVeins) {
            column.seam = M::Quartz;
            column.thin_until += kVeinM;
        }
    }
}

DeepGeology::OreCube DeepGeology::ore_cube(const std::array<std::int64_t, 3>& at) const {
    OreCube out;
    out.at = at;
    std::uint64_t hash = seed_;
    for (const std::int64_t c : at) hash = derive_seed(hash, static_cast<std::uint64_t>(c));
    if (share_of(hash, 0) >= kOres * params_.ores) return out;
    out.body = hash;
    const auto half = [&](std::uint64_t n) { return std::lerp(kOreLeastM, kOreMostM, share_of(hash, n)); };
    out.half = {half(1), half(2), half(3)};
    // About its district's: any is as likely as by the tables, over them all.
    std::uint64_t district = derive_seed(seed_, 9);
    for (const std::int64_t c : at) district = derive_seed(district, static_cast<std::uint64_t>(c >> kDistrictBits));
    out.kind = detail::fraction(share_of(district, 0) + kDistrictSpread * share_of(hash, 7));
    // Whole within the cube.
    const auto middle = [&](std::int64_t c, double size, std::uint64_t n) {
        return static_cast<double>(c) * kOreCubeM + std::lerp(size, kOreCubeM - size, share_of(hash, n));
    };
    out.middle = {middle(at[0], out.half.x, 4), middle(at[1], out.half.y, 5), middle(at[2], out.half.z, 6)};
    return out;
}

void DeepGeology::enter_cube(Column& column, const Vec3& dir, double radius) const {
    const Vec3 q = dir * (radius / kOreCubeM);
    const std::array<double, 3> foot{std::floor(q.x), std::floor(q.y), std::floor(q.z)};
    const std::array<std::int64_t, 3> at{static_cast<std::int64_t>(foot[0]), static_cast<std::int64_t>(foot[1]),
                                         static_cast<std::int64_t>(foot[2])};
    if (column.cube.at != at) {
        if (column.cache != nullptr) {
            const auto slot = static_cast<std::size_t>(at[0] & 3) | static_cast<std::size_t>(at[1] & 3) << 2 |
                              static_cast<std::size_t>(at[2] & 3) << 4;
            OreCube& kept = column.cache->cubes[slot];
            if (kept.at != at) kept = ore_cube(at);
            column.cube = kept;
        } else {
            column.cube = ore_cube(at);
        }
    }
    // Where the column goes into the cube and out of it, less a micrometre:
    // nearer its faces, it is looked for again.
    double enter = 0.0, leave = std::numeric_limits<double>::infinity();
    const std::array<double, 3> d{dir.x, dir.y, dir.z};
    for (std::size_t a = 0; a < 3; ++a) {
        if (d[a] == 0.0) continue;
        const double r1 = foot[a] * kOreCubeM / d[a], r2 = (foot[a] + 1.0) * kOreCubeM / d[a];
        enter = std::max(enter, std::min(r1, r2));
        leave = std::min(leave, std::max(r1, r2));
    }
    column.cube_low = enter + 1e-6;
    column.cube_high = leave - 1e-6;
    // And into its body, from the radius it is nearest its middle at.
    column.body_low = column.body_high = 0.0;
    const OreCube& cube = column.cube;
    if (cube.body == 0) return;
    const double nearest = dot(dir, cube.middle);
    const auto scaled = [&](const Vec3& v) { return Vec3{v.x / cube.half.x, v.y / cube.half.y, v.z / cube.half.z}; };
    const Vec3 off = scaled(dir * nearest - cube.middle), along = scaled(dir);
    const double a = along.length_squared(), b = dot(off, along), c = off.length_squared() - 1.0;
    const double root = b * b - a * c;
    if (root <= 0.0) return;
    column.body_low = nearest + (-b - std::sqrt(root)) / a;
    column.body_high = nearest + (-b + std::sqrt(root)) / a;
}

DeepMaterial DeepGeology::with_ore(Column& column, const Vec3& dir, double radius, DeepMaterial rock) const {
    const std::span<const Part> ores = ores_of(rock);
    if (ores.empty()) return rock;
    if (!(radius > column.cube_low && radius < column.cube_high)) enter_cube(column, dir, radius);
    double low = column.cube_low, high = column.cube_high;
    const bool inside = radius > column.body_low && radius < column.body_high;
    if (inside) {
        low = std::max(low, column.body_low);
        high = std::min(high, column.body_high);
    } else if (column.body_low < column.body_high) {
        (radius <= column.body_low ? high : low) = radius <= column.body_low ? std::min(high, column.body_low)
                                                                              : std::max(low, column.body_high);
    }
    column.run_low = std::max(column.run_low, low);
    column.run_high = std::min(column.run_high, high);
    if (!inside) return rock;
    const bool lava = rock == M::Basalt || rock == M::Tuff;
    if (column.province == Province::Rift && !lava && share_of(column.cube.body, 8) < kRiftRare) return M::RareEarthOre;
    return pick(ores, column.cube.kind);
}

DeepMaterial DeepGeology::find_rock(Column& column, const Vec3& dir, double radius, double thick) const {
    if (thick > kStrataM) return M::Rock;
    if (!column.known) look(column, dir);
    const Province province = column.province;
    const double sea = relief_.sea_radius();
    const double height = radius - sea;
    const double under = column.contact_m - height;  // the contact
    const bool oceanic = province == Province::Ocean || province == Province::Volcano;
    const bool cover = under < 0.0 || province == Province::Volcano;
    const bool thin = thick <= kThinM;

    // The run it is in, narrowed below, less a micrometre at each end.
    double low = -std::numeric_limits<double>::infinity(), high = std::numeric_limits<double>::infinity();
    const auto within = [&](double from, double to) {
        low = std::max(low, from);
        high = std::min(high, to);
    };
    const auto keep = [&](M rock) {
        column.run_low = sea + low + 1e-6;
        column.run_high = sea + high - 1e-6;
        column.run_thick = thick;
        if (thin && params_.ores > 0.0) rock = with_ore(column, dir, radius, rock);
        return column.run = rock;
    };
    if (province != Province::Volcano) {
        if (cover) within(column.contact_m, high);
        else within(low, column.contact_m);
    }
    // Deep down, the lower crust and the mantle.
    const double upper = column.contact_m - (oceanic ? kOceanBasaltM : kUpperCrustM);
    const double crust = column.contact_m - (oceanic ? kOceanCrustM : kCrustM);
    if (height < crust) {
        within(low, crust);
        return keep(M::Peridotite);
    }
    if (height < upper) {
        within(crust, upper);
        return keep(M::Gabbro);
    }
    within(upper, high);
    if (!cover && province == Province::Ocean) return keep(M::Basalt);
    if (!cover && column.pluton) return keep(thin && column.dyke ? M::Basalt : M::Granite);
    if (!cover && column.mafic) return keep(M::Gabbro);
    if (!cover && thin && column.dyke) return keep(M::Quartz);
    const double fold = cover ? column.cover_fold_m : column.basement_fold_m;
    const double at = height - fold;
    if (cover != column.of_cover || !(at >= column.stratum_low && at < column.stratum_high)) {
        enter_stratum(column, cover, at);
    }
    if (thin && at < column.thin_until) {
        within(column.stratum_low + fold, column.thin_until + fold);
        return keep(column.seam);
    }
    within((thin ? column.thin_until : column.stratum_low) + fold, column.stratum_high + fold);
    return keep(column.stratum);
}

DeepGeology::Province DeepGeology::province(const Vec3& dir) const {
    Column column;
    look(column, dir);
    return column.province;
}

double DeepGeology::contact_m(const Vec3& dir) const {
    Column column;
    look(column, dir);
    return column.contact_m;
}

}  // namespace sphorex::terrain
