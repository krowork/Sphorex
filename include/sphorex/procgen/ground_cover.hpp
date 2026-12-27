// Sphorex procgen — the pieces of each biome (piece_catalogue.hpp) over a whole
// planet: which stands where, from a seed, the climate, the slope of the
// ground and the waters.
//
// The sphere is parted into triangles of about kSmallPlaceM2, each with at
// most one tree, bush or stone, somewhere in it; and into others 16 times as
// large, each with at most one of the great pieces (giant trees, baobabs,
// arches...), which keeps the small ones off. In a place:
//   * a draw picks a kind, or none, by how often each stands in the place's
//     biome; near a border, in both by their shares (biome_weights()).
//   * within a biome, the wetter its climate the more grows: a savanna is
//     all but bare next to the desert, and wooded next to the rain forest.
//   * by a river or a lake (CoverGround::damp) the ground is as damp as under
//     more rain, so along the banks grow the plants of a wetter biome: strips
//     of jungle through the savanna, of acacias through the desert. They are
//     uneven, by noise: wide here, narrow or broken off there.
//   * woods have clearings and the trees of open lands stand in groves: a
//     field of noise some hundreds of metres long. The species of a wood
//     keep together in stands, by a field of each: here more pines, there
//     more beeches, as many trees in all.
//   * besides those scattered about, bushes grow in thickets: patches some
//     tens of metres wide, by a field of their own; in the forests in the
//     clearings and at the edges, in open lands anywhere, but more around the
//     groves and along the banks.
//   * wild hedges stand in rows: along the lines where another field is 0,
//     broken off here and there, each turned to its line.
//   * some keep to a site, where they take the places of others: willows by
//     the rivers and lakes, mangroves by warm seas, mountain pines at the
//     tree line, and olives where a grassland is warm.
//   * it stays bare on the beach (but for the mangroves), where any of the ground around is under
//     water, over the mouth of a cave, and on slopes too steep for the kind.
// All is asked of the finest ground, so that a piece is there or not at
// every level alike.
//
// From where a cell is as large as a tree (DeepCover), the woods' crowns
// stand at the corners of the cells in the share of the ground they cover,
// and from farther they colour the ground.
#pragma once

#include "sphorex/procgen/deep_climate.hpp"
#include "sphorex/procgen/ground_pieces.hpp"
#include "sphorex/procgen/piece_catalogue.hpp"
#include "sphorex/terrain/deep_cover.hpp"
#include "sphorex/terrain/noise.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::procgen {

struct GroundCoverParams {
    std::uint64_t seed = 0;
    double planet_radius_m = 6'371'000.0;
    /// How often anything stands, over what it does by its biome. ≥ 0.
    double density = 1.0;
};

class GroundCover : public terrain::DeepCover {
public:
    static constexpr double kSmallPlaceM2 = 38.0;
    /// Nothing but mangroves stands lower than this over the sea (m), and
    /// nothing at all lower than the other.
    static constexpr double kShoreM = 2.5;
    static constexpr double kLowShoreM = 0.5;

    /// Throws std::invalid_argument for a null climate, a density under 0 or
    /// a radius not over 0.
    GroundCover(std::shared_ptr<const DeepClimate> climate, const GroundCoverParams& params,
                PieceCatalogue pieces = {});

    [[nodiscard]] double max_over_m(double highest_m) const override;
    [[nodiscard]] double reach_m() const override;
    void places(const Vec3& centre, double angle, std::vector<terrain::CoverPlace>& out) const override;
    [[nodiscard]] std::vector<terrain::CoverCell> grow(const DeepBall& ball, double sea_radius,
                                                       const terrain::CoverPlace& place, int level,
                                                       terrain::CoverProbe& probe) const override;
    [[nodiscard]] std::optional<terrain::CoverCanopy> canopy(const Vec3& corner, double elevation_m,
                                                              double damp) const override;
    [[nodiscard]] terrain::DeepMaterial far_top(const Vec3& dir, double elevation_m, double damp,
                                                terrain::DeepMaterial top) const override;
    [[nodiscard]] std::string name() const override;

    /// What stands at a place, if anything.
    [[nodiscard]] std::optional<PieceKind> kind_at(const terrain::CoverPlace& place, terrain::CoverProbe& probe) const;
    [[nodiscard]] const GroundCoverParams& params() const noexcept { return params_; }
    [[nodiscard]] const PieceCatalogue& pieces() const noexcept { return pieces_; }

private:
    [[nodiscard]] std::uint64_t seed_of(const terrain::CoverPlace& place) const;
    [[nodiscard]] terrain::CoverPlace place_of(std::uint8_t base, int depth, std::uint64_t path,
                                               const SphericalTri& tri) const;
    /// How much of a thicket and of a row of hedges a direction is in, each in
    /// [0, 1], whatever its ground.
    struct Bushes {
        double thicket = 0.0;
        double row = 0.0;
    };
    [[nodiscard]] Bushes bushes_at(const Vec3& dir) const;
    /// The field whose zeros the rows of hedges follow, and how it changes
    /// there to the east and to the north (/m).
    struct HedgeLine {
        double value = 0.0, east = 0.0, north = 0.0;
    };
    [[nodiscard]] HedgeLine hedge_line(const Vec3& dir) const;
    /// May a place have anything, by its draw alone?
    [[nodiscard]] bool may_have(const terrain::CoverPlace& place, double drawn, const Bushes& bushes) const;
    /// kind_at(), and whether it is one of a row.
    [[nodiscard]] std::optional<PieceKind> kind_at(const terrain::CoverPlace& place, terrain::CoverProbe& probe,
                                                   bool& row) const;
    /// The kind drawn at a place, before looking at the slope and the waters.
    [[nodiscard]] std::optional<PieceKind> drawn_at(const terrain::CoverPlace& place, double elevation_m, double damp,
                                                    const Bushes& bushes, bool& row) const;
    /// How much the water near helps what grows, in [0, 1]: by how damp it
    /// keeps the ground, unevenly along the banks and away from them.
    [[nodiscard]] double bank_at(const Vec3& dir, double damp) const;
    /// The climate the plants of a place have, with the water of its banks
    /// (bank_at()).
    [[nodiscard]] surface::BiomeClimate climate_of(const Vec3& dir, double elevation_m, double bank) const;
    /// The noise of the clearings and the groves, about [-1, 1]; higher by the
    /// water, where clearings are few.
    [[nodiscard]] double grove(const Vec3& dir, double bank) const;
    /// How well a species does in the stand there, about 1.
    [[nodiscard]] double stand(const Vec3& dir, PieceKind kind) const;
    /// The share of the ground under each kind of crown.
    struct Woods;
    [[nodiscard]] Woods woods_at(const Vec3& dir, double elevation_m, double damp) const;

    /// The most of a biome's chances at a place, of all: over them, a draw is
    /// none. Those of the thickets and the rows count as much as a place is in
    /// one.
    struct MostChances {
        double anywhere = 0.0, thicket = 0.0, row = 0.0;
    };

    std::shared_ptr<const DeepClimate> climate_;
    GroundCoverParams params_;
    PieceCatalogue pieces_;
    std::array<MostChances, 2> most_;  ///< of the small places and the great ones
    std::size_t crowned_ = 0;          ///< the growths of trees, of all the biomes
    /// Bounds of the pieces that are not the library's (m).
    double reach_m_ = 0.0;
    double most_over_m_ = 0.0;
    terrain::GradientNoise noise_;
    int small_depth_ = 0;
    int great_depth_ = 0;
};

}  // namespace sphorex::procgen
