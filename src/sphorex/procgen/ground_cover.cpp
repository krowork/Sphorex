#include "sphorex/procgen/ground_cover.hpp"

#include "sphorex/random.hpp"
#include "triangles_near.hpp"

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

/// The great places are this many bisections over the small ones.
constexpr int kGreatDepths = 4;
/// The farthest any piece reaches from its place's foot (m), with what its
/// foot moves to a corner of the cells.
constexpr double kReachM = 14.0 + 4.0;
/// The most anything stands over the ground around it (m).
constexpr double kMostOverM = 48.0;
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

/// How a kind spreads: anywhere, in woods with clearings, in groves, in the
/// thickets of a forest (in its clearings and at its edges) or of open land
/// (more around its groves), or in rows.
enum class Habit : std::uint8_t { Anywhere, Wood, Grove, Clearing, Scrub, Row };
constexpr std::size_t kHabits = 6;

/// Where in its biome a kind grows: all over, or only by the water, low by the
/// sea, where it is warm, or on mountains near the tree line.
enum class Site : std::uint8_t { All, Bank, Shore, Warm, TreeLine };

struct Growth {
    PieceKind kind;
    double chance;  ///< at a place
    Habit habit = Habit::Anywhere;
    Site site = Site::All;
};

struct BiomeGrowth {
    std::span<const Growth> small, great;
};

BiomeGrowth growth_of(Biome biome) {
    using K = PieceKind;
    using enum Habit;
    // Those of a site go after the others, which keep their places, and the
    // thickets and the hedges last: where all does not fit, they give way.
    static constexpr std::array kIce{Growth{K::SnowyBoulder, 0.004}};
    static constexpr std::array kIceGreat{Growth{K::IceBlocks, 0.03}};
    static constexpr std::array kTundra{Growth{K::DwarfShrub, 0.13}, Growth{K::MossyBoulder, 0.006},
                                        Growth{K::SnowyBoulder, 0.004},
                                        Growth{K::MountainPine, 0.12, Anywhere, Site::TreeLine},
                                        Growth{K::DwarfShrub, 0.35, Scrub}};
    static constexpr std::array kSteppe{Growth{K::DryBush, 0.08}, Growth{K::Boulder, 0.005}, Growth{K::DryBush, 0.35, Scrub}};
    static constexpr std::array kSteppeGreat{Growth{K::StandingStones, 0.02}};
    static constexpr std::array kTaiga{Growth{K::Spruce, 0.24, Wood}, Growth{K::Pine, 0.08, Wood},
                                       Growth{K::Larch, 0.06, Wood},  Growth{K::Birch, 0.04, Wood},
                                       Growth{K::Log, 0.012, Wood},   Growth{K::MossyBoulder, 0.010},
                                       Growth{K::MountainPine, 0.18, Anywhere, Site::TreeLine},
                                       Growth{K::DwarfShrub, 0.05}, Growth{K::DwarfShrub, 0.40, Clearing}};
    static constexpr std::array kColdDesert{Growth{K::DryBush, 0.02}, Growth{K::DryBush, 0.12, Scrub}};
    static constexpr std::array kColdDesertGreat{Growth{K::SandstoneSpire, 0.025}, Growth{K::StandingStones, 0.03}};
    static constexpr std::array kGrassland{Growth{K::Oak, 0.08, Grove}, Growth{K::Poplar, 0.02, Grove}, Growth{K::Bush, 0.045},
                                           Growth{K::Boulder, 0.004}, Growth{K::Olive, 0.09, Grove, Site::Warm},
                                           Growth{K::Willow, 0.10, Anywhere, Site::Bank}, Growth{K::Hedge, 0.60, Row},
                                           Growth{K::Bush, 0.45, Scrub}};
    static constexpr std::array kTemperate{Growth{K::Oak, 0.15, Wood},   Growth{K::Beech, 0.09, Wood},
                                           Growth{K::Birch, 0.07, Wood}, Growth{K::Pine, 0.045, Wood},
                                           Growth{K::Poplar, 0.025, Wood}, Growth{K::Bush, 0.09},
                                           Growth{K::Log, 0.012, Wood},  Growth{K::MossyBoulder, 0.010},
                                           Growth{K::Willow, 0.15, Anywhere, Site::Bank}, Growth{K::Hedge, 0.70, Row},
                                           Growth{K::Bush, 0.50, Clearing}};
    static constexpr std::array kDesert{Growth{K::Saguaro, 0.014}, Growth{K::BarrelCactus, 0.014}, Growth{K::DryBush, 0.012},
                                        Growth{K::DryBush, 0.10, Scrub}};
    static constexpr std::array kDesertGreat{Growth{K::SandstoneArch, 0.012}, Growth{K::SandstoneSpire, 0.022}};
    static constexpr std::array kSavanna{Growth{K::Acacia, 0.02}, Growth{K::Acacia, 0.06, Grove},
                                         Growth{K::TermiteMound, 0.006}, Growth{K::DryBush, 0.06},
                                         Growth{K::Mangrove, 0.20, Anywhere, Site::Shore}, Growth{K::DryBush, 0.35, Scrub}};
    static constexpr std::array kSavannaGreat{Growth{K::Baobab, 0.05}};
    static constexpr std::array kTropical{Growth{K::JungleTree, 0.215, Wood}, Growth{K::Banyan, 0.035, Wood},
                                          Growth{K::FloweringTree, 0.010, Wood}, Growth{K::Cecropia, 0.05, Wood},
                                          Growth{K::Palm, 0.06}, Growth{K::TreeFern, 0.05}, Growth{K::Bush, 0.13},
                                          Growth{K::Mangrove, 0.30, Anywhere, Site::Shore}, Growth{K::Bush, 0.45, Clearing}};
    static constexpr std::array kTropicalGreat{Growth{K::GiantTree, 0.35, Wood}};
    switch (biome) {
        case Biome::Sea: break;
        case Biome::Ice: return {kIce, kIceGreat};
        case Biome::Tundra: return {kTundra, {}};
        case Biome::ColdSteppe: return {kSteppe, kSteppeGreat};
        case Biome::Taiga: return {kTaiga, {}};
        case Biome::ColdDesert: return {kColdDesert, kColdDesertGreat};
        case Biome::Grassland: return {kGrassland, {}};
        case Biome::TemperateForest: return {kTemperate, {}};
        case Biome::Desert: return {kDesert, kDesertGreat};
        case Biome::Savanna: return {kSavanna, kSavannaGreat};
        case Biome::TropicalForest: return {kTropical, kTropicalGreat};
    }
    return {};
}

/// Of a place, what the sites go by.
struct Spot {
    double elevation_m = 0.0;
    double damp = 0.0;  ///< CoverGround::damp
    double mean_c = 0.0, warmest_c = 0.0;
};

/// How much of a site a place is, in [0, 1].
double site_at(Site site, const Spot& at) {
    switch (site) {
        case Site::All: return 1.0;
        case Site::Bank: return ramp(0.55, 0.85, at.damp);
        case Site::Shore: return 1.0 - ramp(4.0, 9.0, at.elevation_m);
        case Site::Warm: return ramp(10.0, 14.0, at.mean_c);
        case Site::TreeLine: {
            constexpr double kLine = surface::Biomes::kTreeLineWarmestC;
            return ramp(250.0, 700.0, at.elevation_m) * ramp(kLine - 2.5, kLine - 0.5, at.warmest_c) *
                   (1.0 - ramp(kLine + 0.5, kLine + 3.5, at.warmest_c));
        }
    }
    return 0.0;
}
/// How much of the other plants' places those of a site take there.
double taken_by(Site site) {
    switch (site) {
        case Site::Bank: return 0.5;
        case Site::Shore: return 0.9;
        case Site::TreeLine: return 0.7;
        default: return 0.0;
    }
}

/// Is it a plant, which grows by how wet it is?
bool is_plant(PieceKind kind) {
    using K = PieceKind;
    switch (kind) {
        case K::Boulder:
        case K::MossyBoulder:
        case K::SnowyBoulder:
        case K::StandingStones:
        case K::SandstoneArch:
        case K::SandstoneSpire:
        case K::IceBlocks:
        case K::TermiteMound: return false;
        default: return true;
    }
}

/// How the plants of a biome grow with the moisture: from `least` times as
/// often as growth_of() says, at `dry` or less, to `most` times, at `wet` or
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

/// The most growths a biome has, small or great.
constexpr std::size_t kMostGrowths = 12;

/// The most of a biome's chances at a place, of all: over them, a draw is
/// none. Those of the thickets and the rows count as much as a place is in one.
struct MostChances {
    double anywhere = 0.0, thicket = 0.0, row = 0.0;
};
MostChances most_chances(bool great) {
    MostChances most;
    for (std::size_t b = 0; b < surface::kBiomeCount; ++b) {
        const auto biome = static_cast<Biome>(b);
        const BiomeGrowth of = growth_of(biome);
        if (std::max(of.small.size(), of.great.size()) > kMostGrowths) {
            throw std::logic_error("GroundCover: a biome with more growths than kMostGrowths");
        }
        MostChances sum;
        for (const Growth& g : great ? of.great : of.small) {
            const double chance = g.chance * (is_plant(g.kind) ? std::max(1.0, lushness_of(biome).most) : 1.0);
            const bool thicket = g.habit == Habit::Clearing || g.habit == Habit::Scrub;
            (thicket ? sum.thicket : g.habit == Habit::Row ? sum.row : sum.anywhere) += chance;
        }
        most.anywhere = std::max(most.anywhere, sum.anywhere);
        most.thicket = std::max(most.thicket, sum.thicket);
        most.row = std::max(most.row, sum.row);
    }
    return most;
}

/// Of a place, what the habits go by.
struct Fields {
    double grove = 0.0;    ///< the noise of the groves
    double thicket = 0.0;  ///< GroundCover::Bushes
    double row = 0.0;
};

/// A chance where the plants of the biome grow `lush` times as often.
double chance_at(const Growth& g, const Fields& at, double lush) {
    const double chance = is_plant(g.kind) ? g.chance * lush : g.chance;
    switch (g.habit) {
        case Habit::Anywhere: return chance;
        case Habit::Wood: return chance * (0.06 + 0.94 * ramp(-0.42, -0.12, at.grove));
        case Habit::Grove: return chance * ramp(0.18, 0.42, at.grove);
        // Little light comes down between the trees.
        case Habit::Clearing: return chance * at.thicket * (1.0 - 0.8 * ramp(-0.15, 0.15, at.grove));
        case Habit::Scrub: return chance * at.thicket * (0.5 + 0.5 * ramp(-0.05, 0.2, at.grove));
        case Habit::Row: return chance * at.row;
    }
    return 0.0;
}

/// A tree's crown seen from over it (m²), its colour and its height (m);
/// 0 for what is not a tree.
struct Crown {
    double area_m2 = 0.0;
    double height_m = 0.0;
    DeepMaterial material = DeepMaterial::Leaves;
};
Crown crown_of(PieceKind kind) {
    switch (kind) {
        case PieceKind::GiantTree: return {380.0, 30.0, DeepMaterial::GiantLeaves};
        case PieceKind::JungleTree: return {95.0, 18.0, DeepMaterial::JungleLeaves};
        case PieceKind::Palm: return {45.0, 13.0, DeepMaterial::PalmLeaves};
        case PieceKind::Oak: return {110.0, 12.0, DeepMaterial::Leaves};
        case PieceKind::Birch: return {30.0, 13.0, DeepMaterial::BirchLeaves};
        case PieceKind::Spruce: return {70.0, 17.0, DeepMaterial::Needles};
        case PieceKind::Acacia: return {130.0, 9.0, DeepMaterial::DryLeaves};
        case PieceKind::Baobab: return {120.0, 12.0, DeepMaterial::BaobabLeaves};
        case PieceKind::Banyan: return {190.0, 13.0, DeepMaterial::BanyanLeaves};
        case PieceKind::FloweringTree: return {75.0, 17.0, DeepMaterial::Blossom};
        case PieceKind::Cecropia: return {55.0, 12.0, DeepMaterial::CecropiaLeaves};
        case PieceKind::Beech: return {85.0, 15.0, DeepMaterial::BeechLeaves};
        case PieceKind::Poplar: return {16.0, 17.0, DeepMaterial::PoplarLeaves};
        case PieceKind::Pine: return {50.0, 16.0, DeepMaterial::PineNeedles};
        case PieceKind::Olive: return {40.0, 6.0, DeepMaterial::OliveLeaves};
        case PieceKind::Willow: return {95.0, 10.0, DeepMaterial::WillowLeaves};
        case PieceKind::Mangrove: return {55.0, 8.5, DeepMaterial::MangroveLeaves};
        case PieceKind::Larch: return {30.0, 15.0, DeepMaterial::LarchNeedles};
        default: return {};
    }
}

/// The chances of a biome's growths there: its trees by chance_at(), but
/// shared out anew between those of a habit by how each does in the place's
/// stand (stand(kind), about 1), as many trees in all. Lower than kShoreM only
/// what grows by the sea.
template <class Stand>
std::array<double, kMostGrowths> chances_of(std::span<const Growth> growths, const Fields& fields, double lush, const Spot& at,
                                            Stand&& stand) {
    std::array<double, kMostGrowths> out{};
    double left = 1.0;  // to what grows all over
    for (const Growth& g : growths) {
        if (taken_by(g.site) > 0.0) left *= 1.0 - taken_by(g.site) * site_at(g.site, at);
    }
    std::array<double, kHabits> before{}, after{};  // by habit
    const auto stands = [](const Growth& g) { return g.habit != Habit::Anywhere && crown_of(g.kind).area_m2 > 0.0; };
    for (std::size_t i = 0; i < growths.size(); ++i) {
        const Growth& g = growths[i];
        out[i] = chance_at(g, fields, lush) * site_at(g.site, at);
        if (g.site != Site::Shore && at.elevation_m < GroundCover::kShoreM) out[i] = 0.0;
        if (g.site == Site::All && is_plant(g.kind)) out[i] *= left;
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

/// The steepest ground a kind stands on (m up per m across).
double steepest(PieceKind kind) {
    using K = PieceKind;
    switch (kind) {
        case K::GiantTree:
        case K::Baobab:
        case K::SandstoneArch:
        case K::SandstoneSpire:
        case K::StandingStones:
        case K::IceBlocks:
        case K::Log: return 0.35;
        case K::Hedge: return 0.45;  // as long as it is
        case K::Boulder:
        case K::MossyBoulder:
        case K::SnowyBoulder:
        case K::Bush:
        case K::DryBush:
        case K::DwarfShrub:
        case K::MountainPine: return 0.9;
        default: return 0.6;
    }
}

/// Around a great piece, how far the small ones keep off (m).
double clear_of(PieceKind kind) {
    switch (kind) {
        case PieceKind::GiantTree: return 7.0;
        case PieceKind::SandstoneArch: return 11.0;
        default: return 8.0;
    }
}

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
        Crown crown;
        double share = 0.0;
        bool spruce = false;
    };
    std::array<Kind, 24> kinds;
    std::size_t count = 0;
    double covered = 0.0;  ///< by all of them
    double mean_c = 0.0;

    /// One of the kinds (there must be some), each by its share, from a
    /// number in [0, 1).
    [[nodiscard]] const Kind& drawn(double unit) const {
        double sum = 0.0;
        for (std::size_t i = 0; i < count; ++i) sum += kinds[i].share;
        double left = unit * sum;
        for (std::size_t i = 0; i + 1 < count; ++i) {
            left -= kinds[i].share;
            if (left < 0.0) return kinds[i];
        }
        return kinds[count - 1];
    }
};

GroundCover::GroundCover(std::shared_ptr<const DeepClimate> climate, const GroundCoverParams& params)
    : climate_(std::move(climate)), params_(params), noise_(derive_seed(params.seed, 0x6702)) {
    if (!climate_) throw std::invalid_argument("GroundCover: no climate");
    if (!(params.density >= 0.0) || !std::isfinite(params.density)) {
        throw std::invalid_argument("GroundCover: the density must be >= 0");
    }
    if (!(params.planet_radius_m > 0.0) || !std::isfinite(params.planet_radius_m)) {
        throw std::invalid_argument("GroundCover: the planet's radius must be > 0");
    }
    const double base_m2 =
        4.0 * std::numbers::pi * params.planet_radius_m * params.planet_radius_m / CellId::kNumBaseTriangles;
    small_depth_ = std::clamp(static_cast<int>(std::lround(std::log2(base_m2 / kSmallPlaceM2))), kGreatDepths, 60);
    great_depth_ = small_depth_ - kGreatDepths;
}

double GroundCover::max_over_m(double highest_m) const {
    return params_.density > 0.0 && highest_m > kLowestM ? kMostOverM : 0.0;
}

double GroundCover::reach_m() const { return kReachM; }

std::uint64_t GroundCover::seed_of(const CoverPlace& place) const {
    return derive_seed(derive_seed(derive_seed(params_.seed, 0x6701), place.path),
                       std::uint64_t{place.depth} << 8 | place.base);
}

CoverPlace GroundCover::place_of(std::uint8_t base, int depth, std::uint64_t path, const SphericalTri& tri) const {
    CoverPlace out{path, base, static_cast<std::uint8_t>(depth), {}};
    // Evenly in the triangle, drawn in towards its middle: the great ones
    // more, whose clearing must not reach far out of it.
    Random random(derive_seed(seed_of(out), 1));
    double u = random.unit(), v = random.unit();
    if (u + v > 1.0) {
        u = 1.0 - u;
        v = 1.0 - v;
    }
    const Vec3 middle = (tri.a + tri.b + tri.c) * (1.0 / 3.0);
    const Vec3 any = tri.a + (tri.b - tri.a) * u + (tri.c - tri.a) * v;
    out.foot = (middle + (any - middle) * (depth == great_depth_ ? 0.25 : 0.85)).normalized();
    return out;
}

void GroundCover::places(const Vec3& centre, double angle, std::vector<CoverPlace>& out) const {
    const double reach = angle + kReachM / params_.planet_radius_m;
    for (const int depth : {great_depth_, small_depth_}) {
        for (const detail::PathTriangle& t : detail::triangles_near(centre, reach, depth)) {
            const CoverPlace place = place_of(t.base, depth, t.path, t.tri);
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

surface::BiomeClimate GroundCover::climate_of(const Vec3& dir, double elevation_m, double bank) const {
    surface::BiomeClimate out = climate_->climate_at(dir, elevation_m);
    out.precipitation_mm_day += kBankMoisture * bank * out.evaporation_mm_day;
    return out;
}

double GroundCover::grove(const Vec3& dir, double bank) const {
    return kBankGrove * bank + 0.6 * noise_(dir * (params_.planet_radius_m / kGroveM)) +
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
    static const MostChances kSmall = most_chances(false);
    static const MostChances kGreat = most_chances(true);
    const MostChances& most = place.depth == great_depth_ ? kGreat : kSmall;
    return drawn < params_.density * (most.anywhere + most.thicket * bushes.thicket + most.row * bushes.row);
}

std::optional<PieceKind> GroundCover::drawn_at(const CoverPlace& place, double elevation_m, double damp,
                                               const Bushes& bushes) const {
    const bool great = place.depth == great_depth_;
    Random random(derive_seed(seed_of(place), 2));
    double drawn = random.unit();
    const double bank = bank_at(place.foot, damp);
    const surface::BiomeClimate climate = climate_of(place.foot, elevation_m, bank);
    const surface::BiomeWeights weights = surface::biome_weights(climate);
    const Fields fields{grove(place.foot, bank), bushes.thicket, bushes.row};
    const double moisture = climate.moisture();
    const Spot spot{elevation_m, damp, climate.mean_c, climate.warmest_c};
    for (std::size_t b = 0; b < weights.size(); ++b) {
        if (weights[b] <= 0.0) continue;
        const BiomeGrowth of = growth_of(static_cast<Biome>(b));
        const double lush = lushness_at(static_cast<Biome>(b), moisture);
        const std::span<const Growth> growths = great ? of.great : of.small;
        const auto chances =
            chances_of(growths, fields, lush, spot, [&](PieceKind kind) { return stand(place.foot, kind); });
        for (std::size_t i = 0; i < growths.size(); ++i) {
            const Growth& g = growths[i];
            drawn -= params_.density * weights[b] * chances[i];
            if (drawn >= 0.0) continue;
            if (g.kind == PieceKind::Spruce && random.unit() < snowy_share(climate.mean_c)) return PieceKind::SnowySpruce;
            // The tundra blends into milder ground, where no snow lies.
            if (g.kind == PieceKind::SnowyBoulder && static_cast<Biome>(b) == Biome::Tundra &&
                random.unit() >= snowy_share(climate.mean_c)) {
                return PieceKind::MossyBoulder;
            }
            return g.kind;
        }
    }
    return std::nullopt;
}

std::optional<PieceKind> GroundCover::kind_at(const CoverPlace& place, terrain::CoverProbe& probe) const {
    // Most places have none by the draw alone, whatever their ground.
    const bool great = place.depth == great_depth_;
    const Bushes bushes = great ? Bushes{} : bushes_at(place.foot);
    if (!may_have(place, Random(derive_seed(seed_of(place), 2)).unit(), bushes)) return std::nullopt;
    const CoverGround ground = probe.ground(place.foot, 0);
    if (ground.elevation_m < kLowShoreM || ground.water_m > ground.elevation_m - kDryM) return std::nullopt;
    const std::optional<PieceKind> kind = drawn_at(place, ground.elevation_m, ground.damp, bushes);
    if (!kind) return std::nullopt;
    const Vec3& up = place.foot;
    const Vec3 east = cross(std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, up).normalized();
    const Vec3 north = cross(up, east);
    const double steep = steepest(*kind) * kAroundM;
    for (int i = 0; i < 3; ++i) {
        const double a = 2.0 * std::numbers::pi * i / 3.0;
        const Vec3 beside =
            (up + (east * std::cos(a) + north * std::sin(a)) * (kAroundM / params_.planet_radius_m)).normalized();
        const CoverGround there = probe.ground(beside, 0);
        if (there.water_m > there.elevation_m - kDryM || std::abs(there.elevation_m - ground.elevation_m) > steep) {
            return std::nullopt;
        }
    }
    if (probe.hollow(place.foot)) return std::nullopt;
    if (!great) {
        // Off the great piece of the great place around, if it has one.
        const std::uint64_t path = place.path >> kGreatDepths;
        const CoverPlace over = place_of(place.base, great_depth_, path, path_triangle(place.base, great_depth_, path));
        const double far = (over.foot - place.foot).length() * params_.planet_radius_m;
        if (far < 11.0) {
            const std::optional<PieceKind> it = kind_at(over, probe);
            if (it && far < clear_of(*it)) return std::nullopt;
        }
    }
    return kind;
}

std::vector<CoverCell> GroundCover::grow(const DeepBall& ball, double sea_radius, const CoverPlace& place, int level,
                                         terrain::CoverProbe& probe) const {
    const std::optional<PieceKind> kind = kind_at(place, probe);
    if (!kind) return {};
    const Vec3 foot = place.foot * (sea_radius + probe.ground(place.foot, level).elevation_m);
    std::optional<double> heading;
    if (*kind == PieceKind::Hedge) {  // along its row, across the way its field rises
        const HedgeLine line = hedge_line(place.foot);
        heading = std::atan2(line.east, -line.north);
    }
    std::vector<CoverCell> out;
    const std::vector<PieceCell> cells = piece_cells(ball, *kind, foot, seed_of(place), level, heading);
    out.reserve(cells.size());
    for (const PieceCell& c : cells) {
        out.push_back({c.id.path >> (2 * level), c.id.shell, c.id.base, c.material, c.shape});
    }
    return out;
}

GroundCover::Woods GroundCover::woods_at(const Vec3& dir, double elevation_m, double damp) const {
    Woods out;
    const double bank = bank_at(dir, damp);
    const surface::BiomeClimate climate = climate_of(dir, elevation_m, bank);
    const double moisture = climate.moisture();
    const surface::BiomeWeights weights = surface::biome_weights(climate);
    out.mean_c = climate.mean_c;
    const Spot spot{elevation_m, damp, climate.mean_c, climate.warmest_c};
    Fields fields;  // no crowns in the thickets and the rows
    bool known = false;
    double open = 1.0;
    for (std::size_t b = 0; b < weights.size(); ++b) {
        if (weights[b] <= 0.0) continue;
        const BiomeGrowth of = growth_of(static_cast<Biome>(b));
        const double lush = lushness_at(static_cast<Biome>(b), moisture);
        for (const bool great : {true, false}) {
            const std::span<const Growth> growths = great ? of.great : of.small;
            if (std::ranges::none_of(growths, [](const Growth& g) { return crown_of(g.kind).area_m2 > 0.0; })) continue;
            if (!known) {
                fields.grove = grove(dir, bank);
                known = true;
            }
            const auto chances = chances_of(growths, fields, lush, spot, [&](PieceKind kind) { return stand(dir, kind); });
            for (std::size_t i = 0; i < growths.size(); ++i) {
                const Growth& g = growths[i];
                const Crown crown = crown_of(g.kind);
                if (crown.area_m2 == 0.0 || out.count == out.kinds.size()) continue;
                const double place = great ? kSmallPlaceM2 * (1 << kGreatDepths) : kSmallPlaceM2;
                const double share =
                    1.0 - std::exp(-params_.density * weights[b] * chances[i] * crown.area_m2 / place);
                open *= 1.0 - share;
                out.kinds[out.count++] = {crown, share, g.kind == PieceKind::Spruce};
            }
        }
    }
    out.covered = std::min(kMostWood, 1.0 - open);
    return out;
}

std::optional<CoverCanopy> GroundCover::canopy(const Vec3& corner, double elevation_m, double damp) const {
    if (elevation_m < kLowShoreM || params_.density <= 0.0) return std::nullopt;
    const double drawn = hash_of(derive_seed(params_.seed, 0x6703), corner);
    if (drawn >= kMostWood) return std::nullopt;
    const Woods woods = woods_at(corner, elevation_m, damp);
    // A crown slopes down to the corners around: a column is under one if any
    // of its three has it.
    const double share = 1.0 - std::cbrt(1.0 - woods.covered);
    if (drawn >= share) return std::nullopt;
    const Woods::Kind& k = woods.drawn(drawn / share);
    // Of many ages, as the pieces are.
    CoverCanopy out{k.crown.material,
                    k.crown.height_m * (0.78 + 0.44 * hash_of(derive_seed(params_.seed, 0x6708), corner))};
    if (k.spruce && hash_of(derive_seed(params_.seed, 0x6704), corner) < 0.4 * snowy_share(woods.mean_c)) {
        out.material = DeepMaterial::Snow;
    }
    return out;
}

DeepMaterial GroundCover::far_top(const Vec3& dir, double elevation_m, double damp, DeepMaterial top) const {
    if (elevation_m < kLowShoreM || params_.density <= 0.0) return top;
    // Where only woods grow on; on sand, by the water or the sea alone.
    if (top != DeepMaterial::Forest && top != DeepMaterial::Jungle && top != DeepMaterial::Taiga &&
        top != DeepMaterial::Grass && top != DeepMaterial::DryGrass && !(top == DeepMaterial::Sand && (damp > 0.0 || elevation_m < kShoreM))) {
        return top;
    }
    const Woods woods = woods_at(dir, elevation_m, damp);
    if (woods.covered < kFarShare + kFarSpread * hash_of(derive_seed(params_.seed, 0x6705), dir)) return top;
    // Of one of its kinds, each as often as it covers the ground: the woods
    // keep their mean colour from any distance.
    return woods.drawn(hash_of(derive_seed(params_.seed, 0x6707), dir)).crown.material;
}

std::string GroundCover::name() const {
    char text[96];
    std::snprintf(text, sizeof text, "biomes 7 %llu %a", static_cast<unsigned long long>(params_.seed), params_.density);
    return text;
}

}  // namespace sphorex::procgen
