#include "sphorex/procgen/ground_cover.hpp"

#include "sphorex/random.hpp"
#include "quads_near.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <span>
#include <stdexcept>

namespace sphorex::procgen {

using surface::Biome;
using terrain::CoverCanopy;
using terrain::CoverCell;
using terrain::CoverGround;
using terrain::CoverPlace;
using terrain::DeepMaterial;

namespace {

/// The great places are this many depths over the small ones (even: each holds 16).
constexpr int kGreatDepths = 4;
/// What a piece's foot moves to a corner of the cells (m).
constexpr double kFootM = 4.0;
/// The farthest any of the library's pieces reaches from its place's foot (m).
constexpr double kReachM = 14.0 + kFootM;
/// The most any of them stands over the ground around it (m).
constexpr double kMostOverM = 48.0;
/// A piece of the coarsest cells is up to this much higher (m).
constexpr double kCoarseM = 2.0 * terrain::DeepCover::kPiecesM;
/// Ground lower than this (m over the sea) has no crown over it, however
/// near the shore: sea and beach need not be looked at.
constexpr double kLowestM = -3.0;
/// The ground is looked at this far around a foot (m).
constexpr double kAroundM = 3.0;
/// The water stands at least this much under the ground of a piece (m).
constexpr double kDryM = 0.3;
constexpr double kGroveM = 160.0;
constexpr double kWoodM = 900.0;
/// The species of a wood stand together over some this long (m).
constexpr double kStandM = 260.0;
/// The thickets are some as large as the first of these, and lie together over
/// some the second (m).
constexpr double kThicketM = 45.0;
constexpr double kThicketsM = 140.0;
/// The rows of hedges bend over some this long (m), break off over the other,
/// and are up to kRowM to each side of their line.
constexpr double kHedgeM = 170.0;
constexpr double kHedgeBreakM = 75.0;
constexpr double kRowM = 3.2;
/// From far, ground with more of it under crowns than this (and up to
/// kFarSpread more, by the place) has their colour.
constexpr double kFarShare = 0.4;
constexpr double kFarSpread = 0.2;
/// The share of the ground under the crowns of the woods is at most this:
/// some light comes through.
constexpr double kMostWood = 0.9;
/// By the water, the plants have this much more moisture (precipitation over
/// the potential evaporation), and the noise of the groves this much more.
constexpr double kBankMoisture = 0.5;
constexpr double kBankGrove = 0.35;
/// How the ground lies: this much over or under what is around counts for
/// most of what it may (m).
constexpr double kLieOverM = 20.0;
/// The slopes the sun faces the most (as kSunnyM of BiomeSurface) are drier by
/// this much of the wetness of a crest.
constexpr double kSunnyDry = 1.2;
constexpr double kMostSunny = 0.6;
/// For a wetness of 1, the plants have this much more of their moisture, and
/// the noise of the groves is this much higher.
constexpr double kLieMoisture = 0.4;
constexpr double kLieGrove = 0.2;
/// Plants thin out from this much of the steepest ground they stand on.
constexpr double kThinFrom = 0.5;
/// The banks' woods widen, narrow and break off over these lengths (m).
constexpr double kBankReachM = 700.0;
constexpr double kBankPatchM = 170.0;
constexpr double kBankEdgeM = 45.0;
/// And from a tree to the next by as much as this either way, which mingles
/// the kinds of both biomes.
constexpr double kBankMingle = 0.35;

double ramp(double from, double to, double x) {
    const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// How many of a piece's kind are left on ground this steep, of 1.
double left_on(const GroundPiece& piece, double steep) {
    if (!piece.plant) return steep <= piece.steepest ? 1.0 : 0.0;
    return piece.steepest > 0.0 ? 1.0 - ramp(kThinFrom * piece.steepest, piece.steepest, steep) : steep <= 0.0 ? 1.0 : 0.0;
}

constexpr std::size_t kHabits = 6;

/// Of a place, what the sites go by.
struct Spot {
    double elevation_m = 0.0;
    double damp = 0.0;  ///< CoverGround::damp
    double mean_c = 0.0, warmest_c = 0.0;
};

/// How much of a site a place is, in [0, 1].
double site_at(GrowthSite site, const Spot& at) {
    switch (site) {
        case GrowthSite::All: return 1.0;
        case GrowthSite::Bank: return ramp(0.55, 0.85, at.damp);
        case GrowthSite::Shore: return 1.0 - ramp(4.0, 9.0, at.elevation_m);
        case GrowthSite::Warm: return ramp(10.0, 14.0, at.mean_c);
        case GrowthSite::TreeLine: {
            constexpr double kLine = surface::Biomes::kTreeLineWarmestC;
            return ramp(250.0, 700.0, at.elevation_m) * ramp(kLine - 2.5, kLine - 0.5, at.warmest_c) *
                   (1.0 - ramp(kLine + 0.5, kLine + 3.5, at.warmest_c));
        }
    }
    return 0.0;
}
/// How much of the other plants' places those of a site take there.
double taken_by(GrowthSite site) {
    switch (site) {
        case GrowthSite::Bank: return 0.5;
        case GrowthSite::Shore: return 0.9;
        case GrowthSite::TreeLine: return 0.7;
        default: return 0.0;
    }
}

/// How the plants of a biome grow with the moisture: from `least` times as
/// often as the catalogue says, at `dry` or less, to `most` times, at `wet` or
/// more: about once at the moisture most of the biome has. About its own
/// borders (surface::Biomes).
struct Lushness {
    double dry = 0.0, wet = 1.0, least = 1.0, most = 1.0;
};
Lushness lushness_of(Biome biome) {
    using B = surface::Biomes;
    switch (biome) {
        case Biome::Tundra: return {0.5, 8.0, 0.5, 1.1};
        case Biome::ColdSteppe: return {0.1, B::kColdDryMoisture, 0.4, 1.5};
        case Biome::Taiga: return {B::kColdDryMoisture, 2.0, 0.55, 1.1};
        case Biome::ColdDesert: return {0.1, 0.26, 0.2, 1.6};
        case Biome::Grassland: return {B::kDryMoisture, B::kTemperateWetMoisture, 0.3, 1.8};
        case Biome::TemperateForest: return {B::kTemperateWetMoisture, 1.2, 0.7, 1.2};
        case Biome::Desert: return {0.1, 0.26, 0.2, 1.6};
        case Biome::Savanna: return {B::kDryMoisture, B::kWarmWetMoisture, 0.35, 1.7};
        case Biome::TropicalForest: return {B::kWarmWetMoisture, 1.6, 0.75, 1.15};
        default: return {};
    }
}
double lushness_at(Biome biome, double moisture) {
    const Lushness l = lushness_of(biome);
    return l.least + (l.most - l.least) * std::clamp((moisture - l.dry) / (l.wet - l.dry), 0.0, 1.0);
}

/// Of a place, what the habits go by.
struct Fields {
    double grove = 0.0;    ///< the noise of the groves
    double thicket = 0.0;  ///< GroundCover::Bushes
    double row = 0.0;
};

/// A chance where the plants of the biome grow `lush` times as often.
double chance_at(const Growth& g, bool plant, const Fields& at, double lush) {
    const double chance = plant ? g.chance * lush : g.chance;
    switch (g.habit) {
        case GrowthHabit::Anywhere: return chance;
        case GrowthHabit::Wood: return chance * (0.06 + 0.94 * ramp(-0.42, -0.12, at.grove));
        case GrowthHabit::Grove: return chance * ramp(0.18, 0.42, at.grove);
        // Little light comes down between the trees.
        case GrowthHabit::Clearing: return chance * at.thicket * (1.0 - 0.8 * ramp(-0.15, 0.15, at.grove));
        case GrowthHabit::Scrub: return chance * at.thicket * (0.5 + 0.5 * ramp(-0.05, 0.2, at.grove));
        case GrowthHabit::Row: return chance * at.row;
    }
    return 0.0;
}

/// The chances of a biome's growths there: its trees by chance_at(), but
/// shared out anew between those of a habit by how each does in the place's
/// stand (stand(kind), about 1), as many trees in all. Lower than kShoreM only
/// what grows by the sea.
template <class Stand>
std::array<double, PieceCatalogue::kMostGrowths> chances_of(const PieceCatalogue& pieces, std::span<const Growth> growths,
                                                            const Fields& fields, double lush, const Spot& at,
                                                            Stand&& stand) {
    std::array<double, PieceCatalogue::kMostGrowths> out{};
    double left = 1.0;  // to what grows all over
    for (const Growth& g : growths) {
        if (taken_by(g.site) > 0.0) left *= 1.0 - taken_by(g.site) * site_at(g.site, at);
    }
    std::array<double, kHabits> before{}, after{};  // by habit
    const auto stands = [&](const Growth& g) {
        return g.habit != GrowthHabit::Anywhere && pieces.piece(g.kind).crown.area_m2 > 0.0;
    };
    for (std::size_t i = 0; i < growths.size(); ++i) {
        const Growth& g = growths[i];
        const bool plant = pieces.piece(g.kind).plant;
        out[i] = chance_at(g, plant, fields, lush) * site_at(g.site, at);
        if (g.site != GrowthSite::Shore && at.elevation_m < GroundCover::kShoreM) out[i] = 0.0;
        if (g.site == GrowthSite::All && plant) out[i] *= left;
        if (out[i] <= 0.0 || growths.size() < 2 || !stands(g)) continue;
        const auto h = static_cast<std::size_t>(g.habit);
        before[h] += out[i];
        out[i] *= stand(g.kind);
        after[h] += out[i];
    }
    for (std::size_t i = 0; i < growths.size(); ++i) {
        const auto h = static_cast<std::size_t>(growths[i].habit);
        if (after[h] > 0.0 && stands(growths[i])) out[i] *= before[h] / after[h];
    }
    return out;
}

/// How many of the trees of a wood or a grove are of each age, by the noise of
/// the groves: at the edges and in the clearings most are young; within, where
/// they have stood for longer, there are more old and dead ones.
std::array<double, kTreeAges> ages_at(GrowthHabit habit, double grove) {
    constexpr std::array<double, kTreeAges> kEdge{0.15, 0.35, 0.40, 0.07, 0.02, 0.01};
    constexpr std::array<double, kTreeAges> kWithin{0.04, 0.16, 0.56, 0.17, 0.05, 0.02};
    const double within = habit == GrowthHabit::Grove ? ramp(0.2, 0.6, grove) : ramp(-0.35, 0.1, grove);
    std::array<double, kTreeAges> out{};
    for (std::size_t a = 0; a < kTreeAges; ++a) out[a] = kEdge[a] + (kWithin[a] - kEdge[a]) * within;
    return out;
}
TreeAge age_drawn(const std::array<double, kTreeAges>& ages, double unit) {
    for (std::size_t a = 0; a < kTreeAges; ++a) {
        unit -= ages[a];
        if (unit < 0.0) return static_cast<TreeAge>(a);
    }
    return TreeAge::Mature;
}
/// The crown of a tree of an age from over it and its height, over those of a
/// mature one: the means of the library's.
struct AgeCrown {
    double area, height;
};
constexpr std::array<AgeCrown, kTreeAges> kAgeCrowns{{{0.10, 0.22}, {0.27, 0.55}, {1.0, 1.0}, {1.45, 1.1}, {0.0, 0.0}, {0.0, 0.0}}};

/// The share of the spruces and of the tundra's snowy boulders with snow on
/// them, by the mean of the year (°C).
double snowy_share(double mean_c) { return ramp(1.0, -6.0, mean_c); }

/// A number in [0, 1) of a direction.
double hash_of(std::uint64_t seed, const Vec3& dir) {
    return Random(derive_seed(derive_seed(derive_seed(seed, std::bit_cast<std::uint64_t>(dir.x)),
                                          std::bit_cast<std::uint64_t>(dir.y)),
                              std::bit_cast<std::uint64_t>(dir.z)))
        .unit();
}

}  // namespace

struct GroundCover::Woods {
    struct Kind {
        PieceCrown crown;
        double share = 0.0;
        bool spruce = false;
    };
    std::vector<Kind> kinds;
    double covered = 0.0;  ///< by all of them
    double mean_c = 0.0;

    /// One of the kinds (there must be some), each by its share, from a
    /// number in [0, 1).
    [[nodiscard]] const Kind& drawn(double unit) const {
        double sum = 0.0;
        for (std::size_t i = 0; i < kinds.size(); ++i) sum += kinds[i].share;
        double left = unit * sum;
        for (std::size_t i = 0; i + 1 < kinds.size(); ++i) {
            left -= kinds[i].share;
            if (left < 0.0) return kinds[i];
        }
        return kinds.back();
    }
};

void TreeLeaves::set(Share share) {
    const std::lock_guard<std::mutex> lock(mutex_);
    share_ = share ? std::make_shared<const Share>(std::move(share)) : nullptr;
    ++version_;
}

double TreeLeaves::share(DeepMaterial leaves, const Vec3& dir, double elevation_m) const {
    std::shared_ptr<const Share> share;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        share = share_;
    }
    return share ? (*share)(leaves, dir, elevation_m) : 1.0;
}

GroundCover::GroundCover(std::shared_ptr<const DeepClimate> climate, const GroundCoverParams& params,
                         PieceCatalogue pieces, std::shared_ptr<const TreeLeaves> leaves)
    : climate_(std::move(climate)), params_(params), pieces_(std::move(pieces)), leaves_(std::move(leaves)), noise_(derive_seed(params.seed, 0x6702)) {
    if (!climate_) throw std::invalid_argument("GroundCover: no climate");
    if (!(params.density >= 0.0) || !std::isfinite(params.density)) {
        throw std::invalid_argument("GroundCover: the density must be >= 0");
    }
    if (!(params.planet_radius_m > 0.0) || !std::isfinite(params.planet_radius_m)) {
        throw std::invalid_argument("GroundCover: the planet's radius must be > 0");
    }
    const double base_m2 =
        4.0 * std::numbers::pi * params.planet_radius_m * params.planet_radius_m / quad_bases(0);
    small_depth_ = std::clamp(static_cast<int>(std::lround(std::log2(base_m2 / kSmallPlaceM2))), kGreatDepths, 52);
    great_depth_ = small_depth_ - kGreatDepths;
    for (std::size_t b = 0; b < surface::kBiomeCount; ++b) {
        const auto biome = static_cast<Biome>(b);
        const double lush = std::max(1.0, lushness_of(biome).most);
        for (const bool great : {false, true}) {
            MostChances sum;
            for (const Growth& g : pieces_.growths(biome, great)) {
                const GroundPiece& piece = pieces_.piece(g.kind);
                const double chance = g.chance * (piece.plant ? lush : 1.0);
                const bool thicket = g.habit == GrowthHabit::Clearing || g.habit == GrowthHabit::Scrub;
                (thicket ? sum.thicket : g.habit == GrowthHabit::Row ? sum.row : sum.anywhere) += chance;
                crowned_ += piece.crown.area_m2 > 0.0 ? 1 : 0;
                if (is_own_piece(g.kind)) {
                    reach_m_ = std::max(reach_m_, piece.reach_m + kFootM);
                    // On a slope the ground on one side is lower than the foot.
                    most_over_m_ = std::max(most_over_m_, piece.height_m + piece.reach_m * piece.steepest + kCoarseM);
                }
            }
            MostChances& most = most_[great ? 1 : 0];
            most.anywhere = std::max(most.anywhere, sum.anywhere);
            most.thicket = std::max(most.thicket, sum.thicket);
            most.row = std::max(most.row, sum.row);
        }
    }
}

double GroundCover::max_over_m(double highest_m) const {
    return params_.density > 0.0 && highest_m > kLowestM ? std::max(kMostOverM, most_over_m_) : 0.0;
}

double GroundCover::reach_m() const { return std::max(kReachM, reach_m_); }

std::uint64_t GroundCover::seed_of(const CoverPlace& place) const {
    return derive_seed(derive_seed(derive_seed(params_.seed, 0x6701), place.path),
                       std::uint64_t{place.depth} << 8 | place.base);
}

CoverPlace GroundCover::place_of(std::uint8_t base, int depth, std::uint64_t path, const SphericalQuad& quad) const {
    CoverPlace out{path, base, static_cast<std::uint8_t>(depth), {}};
    // Evenly in the quad, drawn in towards its middle: the great ones
    // more, whose clearing must not reach far out of it.
    Random random(derive_seed(seed_of(out), 1));
    const double drawn = depth == great_depth_ ? 0.25 : 0.85;
    const double x = 0.5 + drawn * (random.unit() - 0.5), y = 0.5 + drawn * (random.unit() - 0.5);
    const std::array<double, 4> w = SphericalQuad::Place{x, y}.weights();
    out.foot = (quad.at[0] * w[0] + quad.at[1] * w[1] + quad.at[2] * w[2] + quad.at[3] * w[3]).normalized();
    return out;
}

void GroundCover::places(const Vec3& centre, double angle, std::vector<CoverPlace>& out) const {
    const double reach = angle + reach_m() / params_.planet_radius_m;
    for (const int depth : {great_depth_, small_depth_}) {
        for (const detail::NearQuad& q : detail::quads_near(centre, reach, depth)) {
            const CoverPlace place = place_of(q.base, depth, q.path, q.quad);
            if ((place.foot - centre).length_squared() <= reach * reach) out.push_back(place);
        }
    }
}

double GroundCover::bank_at(const Vec3& dir, double damp) const {
    if (damp <= 0.0) return 0.0;
    const double r = params_.planet_radius_m;
    const double uneven = 0.8 * noise_(dir * (r / kBankReachM) + Vec3{-31.7, 8.3, 22.9}) +
                          0.7 * noise_(dir * (r / kBankPatchM) + Vec3{11.1, 27.7, -38.5}) +
                          0.4 * noise_(dir * (r / kBankEdgeM) + Vec3{-7.9, -19.3, 45.1}) +
                          kBankMingle * (2.0 * hash_of(derive_seed(params_.seed, 0x6706), dir) - 1.0);
    // It takes damper ground here than there for the same plants: the strip
    // is wide where that is little, and broken where it is much.
    return ramp(0.0, 0.7, damp - 0.35 - uneven) * std::min(1.0, 4.0 * damp);
}

double GroundCover::wetness_of(const Vec3& dir, const terrain::CoverLie& lie) {
    const double over = lie.over_m / kLieOverM;
    // How far it leans to the equator, by how much lower the sun is there
    // than overhead: 1 at 45° of latitude down a slope of 45°.
    const double steep = lie.slope.length_squared();
    const double sunny = 2.0 * std::numbers::sqrt2 * dir.z * lie.slope.z / std::sqrt(1.0 + steep);
    return -over / std::sqrt(1.0 + over * over) - std::clamp(kSunnyDry * sunny, -kMostSunny, kMostSunny);
}

surface::BiomeClimate GroundCover::climate_of(const Vec3& dir, double elevation_m, double bank,
                                               double wetness) const {
    surface::BiomeClimate out = climate_->climate_at(dir, elevation_m);
    out.precipitation_mm_day *= 1.0 + kLieMoisture * wetness;
    out.precipitation_mm_day += kBankMoisture * bank * out.evaporation_mm_day;
    return out;
}

double GroundCover::grove(const Vec3& dir, double bank, double wetness) const {
    return kBankGrove * bank + kLieGrove * wetness + 0.6 * noise_(dir * (params_.planet_radius_m / kGroveM)) +
           0.7 * noise_(dir * (params_.planet_radius_m / kWoodM) + Vec3{17.3, -41.9, 5.7});
}

double GroundCover::stand(const Vec3& dir, PieceKind kind) const {
    // Each has a field of its own: the same one, looked at elsewhere.
    const double k = static_cast<double>(kind);
    return std::exp(3.5 * noise_(dir * (params_.planet_radius_m / kStandM) + Vec3{61.3 + 37.7 * k, 13.9 - 53.1 * k, 29.3 * k}));
}

GroundCover::HedgeLine GroundCover::hedge_line(const Vec3& dir) const {
    const auto field = [&](const Vec3& at) {
        return noise_(at * (params_.planet_radius_m / kHedgeM) + Vec3{-53.3, 21.7, 39.1});
    };
    const Vec3 east = cross(std::abs(dir.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, dir).normalized();
    const Vec3 north = cross(dir, east);
    constexpr double kStepM = 2.0;
    const double step = kStepM / params_.planet_radius_m;
    const double here = field(dir);
    return {here, (field(dir + east * step) - here) / kStepM, (field(dir + north * step) - here) / kStepM};
}

GroundCover::Bushes GroundCover::bushes_at(const Vec3& dir) const {
    const double r = params_.planet_radius_m;
    Bushes out;
    out.thicket = ramp(0.08, 0.28, 0.6 * noise_(dir * (r / kThicketM) + Vec3{43.9, 5.3, -17.7}) +
                                       0.5 * noise_(dir * (r / kThicketsM) + Vec3{-9.1, 33.1, 58.3}));
    const double whole = ramp(-0.05, 0.1, noise_(dir * (r / kHedgeBreakM) + Vec3{25.3, -47.9, 3.7}));
    if (whole > 0.0) {
        const HedgeLine line = hedge_line(dir);
        const double slope = std::hypot(line.east, line.north);
        // How far the line is, as the field goes there.
        if (std::abs(line.value) < kRowM * slope) out.row = whole;
    }
    return out;
}

bool GroundCover::may_have(const CoverPlace& place, double drawn, const Bushes& bushes) const {
    const MostChances& most = most_[place.depth == great_depth_ ? 1 : 0];
    return drawn < params_.density * (most.anywhere + most.thicket * bushes.thicket + most.row * bushes.row);
}

std::optional<GroundCover::Standing> GroundCover::drawn_at(const CoverPlace& place, const CoverGround& ground,
                                                           const Bushes& bushes) const {
    const bool great = place.depth == great_depth_;
    Random random(derive_seed(seed_of(place), 2));
    double drawn = random.unit();
    const double bank = bank_at(place.foot, ground.damp);
    const double wetness = wetness_of(place.foot, ground.lie);
    const surface::BiomeClimate climate = climate_of(place.foot, ground.elevation_m, bank, wetness);
    const surface::BiomeWeights weights = surface::biome_weights(climate);
    const Fields fields{grove(place.foot, bank, wetness), bushes.thicket, bushes.row};
    const double moisture = climate.moisture();
    const Spot spot{ground.elevation_m, ground.damp, climate.mean_c, climate.warmest_c};
    for (std::size_t b = 0; b < weights.size(); ++b) {
        if (weights[b] <= 0.0) continue;
        const double lush = lushness_at(static_cast<Biome>(b), moisture);
        const std::span<const Growth> growths = pieces_.growths(static_cast<Biome>(b), great);
        const auto chances =
            chances_of(pieces_, growths, fields, lush, spot, [&](PieceKind kind) { return stand(place.foot, kind); });
        for (std::size_t i = 0; i < growths.size(); ++i) {
            const Growth& g = growths[i];
            drawn -= params_.density * weights[b] * chances[i];
            if (drawn >= 0.0) continue;
            Standing out{g.kind, TreeAge::Mature, g.habit == GrowthHabit::Row};
            if (pieces_.piece(g.kind).aged) {
                out.age = g.age ? *g.age
                                : age_drawn(ages_at(g.habit, fields.grove), Random(derive_seed(seed_of(place), 6)).unit());
            }
            if (g.kind == PieceKind::Spruce && random.unit() < snowy_share(climate.mean_c)) out.kind = PieceKind::SnowySpruce;
            // The tundra blends into milder ground, where no snow lies.
            if (g.kind == PieceKind::SnowyBoulder && static_cast<Biome>(b) == Biome::Tundra &&
                random.unit() >= snowy_share(climate.mean_c)) {
                out.kind = PieceKind::MossyBoulder;
            }
            return out;
        }
    }
    return std::nullopt;
}

std::optional<PieceKind> GroundCover::kind_at(const CoverPlace& place, terrain::CoverProbe& probe) const {
    const std::optional<Standing> it = standing_at(place, probe);
    return it ? std::optional(it->kind) : std::nullopt;
}

std::optional<GroundCover::Standing> GroundCover::standing_at(const CoverPlace& place, terrain::CoverProbe& probe) const {
    // Most places have none by the draw alone, whatever their ground.
    const bool great = place.depth == great_depth_;
    const Bushes bushes = great ? Bushes{} : bushes_at(place.foot);
    if (!may_have(place, Random(derive_seed(seed_of(place), 2)).unit(), bushes)) return std::nullopt;
    CoverGround ground = probe.ground(place.foot, 0);
    if (ground.elevation_m < kLowShoreM || ground.water_m > ground.elevation_m - kDryM) return std::nullopt;
    ground.lie = probe.lie(place.foot);
    const std::optional<Standing> it = drawn_at(place, ground, bushes);
    if (!it) return std::nullopt;
    const Vec3& up = place.foot;
    const Vec3 east = cross(std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, up).normalized();
    const Vec3 north = cross(up, east);
    double steep = 0.0;
    for (int i = 0; i < 3; ++i) {
        const double a = 2.0 * std::numbers::pi * i / 3.0;
        const Vec3 beside =
            (up + (east * std::cos(a) + north * std::sin(a)) * (kAroundM / params_.planet_radius_m)).normalized();
        const CoverGround there = probe.ground(beside, 0);
        if (there.water_m > there.elevation_m - kDryM) return std::nullopt;
        steep = std::max(steep, std::abs(there.elevation_m - ground.elevation_m) / kAroundM);
    }
    if (Random(derive_seed(seed_of(place), 3)).unit() >= left_on(pieces_.piece(it->kind), steep)) return std::nullopt;
    if (probe.hollow(place.foot)) return std::nullopt;
    if (!great) {
        // Off the great piece of the great place around, if it has one.
        const std::uint64_t path = place.path >> kGreatDepths;
        const CoverPlace over = place_of(place.base, great_depth_, path, path_quad(place.base, great_depth_, path));
        const double far = (over.foot - place.foot).length() * params_.planet_radius_m;
        if (far < PieceCatalogue::kMostClearM) {
            const std::optional<PieceKind> great_one = kind_at(over, probe);
            if (great_one && far < pieces_.piece(*great_one).clear_m) return std::nullopt;
        }
    }
    return it;
}

std::vector<CoverCell> GroundCover::grow(const DeepBall& ball, double sea_radius, const CoverPlace& place, int level,
                                         terrain::CoverProbe& probe) const {
    const std::optional<Standing> it = standing_at(place, probe);
    if (!it) return {};
    const Vec3 foot = place.foot * (sea_radius + probe.ground(place.foot, level).elevation_m);
    std::optional<double> heading;
    if (it->row) {  // along its row, across the way its field rises
        const HedgeLine line = hedge_line(place.foot);
        heading = std::atan2(line.east, -line.north);
    }
    std::vector<CoverCell> out;
    const GroundPiece& of = pieces_.piece(it->kind);
    const std::uint64_t seed = seed_of(place);
    Random random(derive_seed(seed, static_cast<std::uint64_t>(it->kind)));
    // The higher a tree draws, the sooner it sheds its leaves and the later it
    // has them again; by its height at the finest level, alike at every one.
    const bool bare = leaves_ && of.bare &&
                      Random(derive_seed(seed, 5)).unit() >=
                          leaves_->share(of.crown.material, place.foot, probe.ground(place.foot, 0).elevation_m);
    modelling::Piece piece = of.aged ? of.aged(random, it->age, bare) : bare ? of.bare(random) : of.design(random, heading);
    piece.reach = std::min(piece.reach, of.reach_m);
    piece.height = std::min(piece.height, of.height_m);
    const std::vector<PieceCell> cells = piece_cells(ball, piece, foot, seed, level, params_.leaf_gaps);
    out.reserve(cells.size());
    for (const PieceCell& c : cells) {
        out.push_back({c.id.path >> (2 * level), c.id.shell, c.id.base, c.material});
    }
    return out;
}

GroundCover::Woods GroundCover::woods_at(const Vec3& dir, const CoverGround& ground) const {
    Woods out;
    out.kinds.reserve(4 * crowned_);  // by age, those that have leaves
    const double bank = bank_at(dir, ground.damp);
    const double wetness = wetness_of(dir, ground.lie);
    const double steep = ground.lie.slope.length();
    const surface::BiomeClimate climate = climate_of(dir, ground.elevation_m, bank, wetness);
    const double moisture = climate.moisture();
    const surface::BiomeWeights weights = surface::biome_weights(climate);
    out.mean_c = climate.mean_c;
    const Spot spot{ground.elevation_m, ground.damp, climate.mean_c, climate.warmest_c};
    Fields fields;  // no crowns in the thickets and the rows
    bool known = false;
    double open = 1.0;
    for (std::size_t b = 0; b < weights.size(); ++b) {
        if (weights[b] <= 0.0) continue;
        const double lush = lushness_at(static_cast<Biome>(b), moisture);
        for (const bool great : {true, false}) {
            const std::span<const Growth> growths = pieces_.growths(static_cast<Biome>(b), great);
            if (std::ranges::none_of(growths, [&](const Growth& g) { return pieces_.piece(g.kind).crown.area_m2 > 0.0; })) {
                continue;
            }
            if (!known) {
                fields.grove = grove(dir, bank, wetness);
                known = true;
            }
            const auto chances =
                chances_of(pieces_, growths, fields, lush, spot, [&](PieceKind kind) { return stand(dir, kind); });
            for (std::size_t i = 0; i < growths.size(); ++i) {
                const Growth& g = growths[i];
                const GroundPiece& piece = pieces_.piece(g.kind);
                const PieceCrown& crown = piece.crown;
                if (crown.area_m2 == 0.0) continue;
                const double place = great ? kSmallPlaceM2 * (1 << kGreatDepths) : kSmallPlaceM2;
                const double each = params_.density * weights[b] * chances[i] * left_on(piece, steep) / place;
                const auto add = [&](const PieceCrown& of, double times) {
                    const double share = 1.0 - std::exp(-each * times * of.area_m2);
                    if (share <= 0.0) return;
                    open *= 1.0 - share;
                    out.kinds.push_back({of, share, g.kind == PieceKind::Spruce});
                };
                if (!piece.aged) {
                    add(crown, 1.0);
                    continue;
                }
                std::array<double, kTreeAges> ages{};
                if (g.age) {
                    ages[static_cast<std::size_t>(*g.age)] = 1.0;
                } else {
                    ages = ages_at(g.habit, fields.grove);
                }
                for (std::size_t a = 0; a < kTreeAges; ++a) {
                    const AgeCrown& of = kAgeCrowns[a];
                    if (of.area > 0.0) add({crown.area_m2 * of.area, crown.height_m * of.height, crown.material}, ages[a]);
                }
            }
        }
    }
    out.covered = std::min(kMostWood, 1.0 - open);
    return out;
}

namespace {

/// The share p of the corners that puts a share `covered` of the columns under
/// two of them or more, as each is drawn by itself: 6p² − 8p³ + 3p⁴ are.
double share_of_corners(double covered) {
    double low = 0.0, high = 1.0;
    for (int i = 0; i < 24; ++i) {
        const double p = 0.5 * (low + high);
        (p * p * (6.0 - p * (8.0 - 3.0 * p)) < covered ? low : high) = p;
    }
    return 0.5 * (low + high);
}

}  // namespace

std::optional<CoverCanopy> GroundCover::canopy(const Vec3& corner, const CoverGround& ground) const {
    if (ground.elevation_m < kLowShoreM || params_.density <= 0.0) return std::nullopt;
    const double drawn = hash_of(derive_seed(params_.seed, 0x6703), corner);
    if (drawn >= kMostWood) return std::nullopt;
    const Woods woods = woods_at(corner, ground);
    // A column is under a crown if two of its four corners have one, or more.
    const double share = share_of_corners(woods.covered);
    if (drawn >= share) return std::nullopt;
    const Woods::Kind& k = woods.drawn(drawn / share);
    // Not two as high, as the pieces are.
    CoverCanopy out{k.crown.material,
                    k.crown.height_m * (0.78 + 0.44 * hash_of(derive_seed(params_.seed, 0x6708), corner))};
    if (k.spruce && hash_of(derive_seed(params_.seed, 0x6704), corner) < 0.4 * snowy_share(woods.mean_c)) {
        out.material = DeepMaterial::Snow;
    }
    return out;
}

DeepMaterial GroundCover::far_top(const Vec3& dir, const CoverGround& ground, DeepMaterial top) const {
    if (ground.elevation_m < kLowShoreM || params_.density <= 0.0) return top;
    // Where only woods grow on; on sand, by the water or the sea alone.
    if (top != DeepMaterial::Forest && top != DeepMaterial::Jungle && top != DeepMaterial::Taiga &&
        top != DeepMaterial::Grass && top != DeepMaterial::DryGrass && !(top == DeepMaterial::Sand && (ground.damp > 0.0 || ground.elevation_m < kShoreM))) {
        return top;
    }
    const Woods woods = woods_at(dir, ground);
    if (woods.covered < kFarShare + kFarSpread * hash_of(derive_seed(params_.seed, 0x6705), dir)) return top;
    // Of one of its kinds, each as often as it covers the ground: the woods
    // keep their mean colour from any distance.
    return woods.drawn(hash_of(derive_seed(params_.seed, 0x6707), dir)).crown.material;
}

std::string GroundCover::name() const {
    char text[96];
    std::snprintf(text, sizeof text, "biomes 10 %llu %a", static_cast<unsigned long long>(params_.seed), params_.density);
    std::string out = text;
    if (params_.leaf_gaps) out += " tufts";
    return pieces_.changes().empty() ? out : out + " with" + pieces_.changes();
}

}  // namespace sphorex::procgen
