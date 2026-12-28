// Sphorex terrain — what the rock under a DeepTerrain is, place by place.
//
// The plates say what a place is made of (Province), from their crust and the
// boundary near it, taken at the vertices of the triangles the relief takes
// them at and interpolated within:
//
//   province    where                              cover            basement
//   ---------   --------------------------------   --------------   -----------------------
//   ocean       oceanic plates                     shale,           basalt, gabbro under it
//                                                  limestone
//   volcano     what a hotspot has raised          basalt, tuff     the same
//   arc         volcanic arcs, on land or islands  andesite, tuff,  granite, andesite
//                                                  basalt, shale
//   collision   between two continents             limestone,       schist, slate, gneiss,
//                                                  slate, folded    marble, granite
//   rift        where a continent opens            basalt,          gneiss, schist, granite
//                                                  sandstone, salt
//   interior    the rest of the continents         sandstone,       gneiss, schist, granite
//                                                  shale, limestone
//
// The cover is of strata that lie nearly level, but folded where continents
// collide; the basement's are steep, and broken by plutons of granite,
// intrusions of gabbro and dykes. Where continents collide, slices of the mantle
// (peridotite) are caught among them. Between both is a contact, some depth under the plates' relief: deep
// under plains, less under hills, and over the ground in the old massifs,
// whose basement is bare. Far under it all is gabbro, and then peridotite.
//
// In it are seams of coal under some shales, beds of salt and gypsum, veins of
// quartz, and bodies of ore some metres wide, of what goes with the rock around
// them: tin, tungsten and lithium by granite, lead and zinc in limestone, nickel,
// chromium and platinum in gabbro and peridotite, rare earths in rifts... They go
// by districts: a few of them abound in one, and others in the next.
//
// Everything is a function of the place alone, not of the ground over it nor
// of what was asked before: so a valley's two walls show the same strata, and
// what is dug is what was there. But cells thicker than the strata cannot
// show them: over kThinM there are no seams nor ores, and over kStrataM all
// is plain Rock.
#pragma once

#include "sphorex/terrain/deep_material.hpp"
#include "sphorex/terrain/deep_relief.hpp"
#include "sphorex/terrain/deep_terrain_params.hpp"
#include "sphorex/terrain/noise.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>

namespace sphorex::terrain {

class DeepGeology {
public:
    enum class Province : std::uint8_t { Ocean, Volcano, Arc, Collision, Rift, Interior };

    /// In cells thicker than these (m), no seams, veins nor ores; and plain Rock.
    static constexpr double kThinM = 2.5;
    static constexpr double kStrataM = 32.0;
    /// The ores lie in the cubes of a lattice this wide (m), one in each at
    /// most and whole within it.
    static constexpr double kOreCubeM = 24.0;

    /// The relief must outlive it. Throws std::invalid_argument for invalid
    /// parameters.
    DeepGeology(const DeepGeologyParams& params, const DeepRelief& relief);

    [[nodiscard]] const DeepGeologyParams& params() const noexcept { return params_; }

    /// What the plates say at a vertex of the triangles of
    /// DeepRelief::tectonic_depth(): shares of 0 to 1, and heights (m).
    struct PlateRocks {
        double oceanic = 0.0;
        double volcano = 0.0;
        double arc = 0.0;
        double collision = 0.0;
        double rift = 0.0;
        double relief_m = 0.0;
        double cover_m = 0.0;  ///< under 0: worn away, and more
        std::uint64_t plate = 0;
    };
    /// A cube of the lattice of the ores, and the body in it.
    struct OreCube {
        std::array<std::int64_t, 3> at{std::numeric_limits<std::int64_t>::max(), 0, 0};
        std::uint64_t body = 0;  ///< its hash; 0: none
        double kind = 0.0;       ///< in [0, 1): which of the ores that its rock may have
        Vec3 middle, half;       ///< of the body (m)
    };
    /// What the columns near each other share. What comes out is the same, to
    /// the bit, with one or without. For one thread at a time.
    struct Cache {
        std::unordered_map<DeepRelief::VertexKey, PlateRocks, DeepRelief::VertexHash> vertices;
        DeepRelief::VertexValues relief;
        std::optional<SphericalTri> last;  ///< the triangle of the last column
        std::array<PlateRocks, 3> at_last{};
        /// The last cubes of ores looked into, by their hash.
        std::array<OreCube, 64> cubes{};
        NoiseCells noise;  ///< of the waves of look(), a lane each
    };
    /// What the cells of a column share, found as the first is asked for.
    struct Column {
        Cache* cache = nullptr;
        bool known = false;
        Province province = Province::Interior;
        std::uint64_t strata = 0;  ///< the seed of its strata: of its plate
        double contact_m = 0.0;    ///< the elevation of the top of the basement
        double cover_fold_m = 0.0, basement_fold_m = 0.0;  ///< how far up they are folded
        bool pluton = false, mafic = false, dyke = false;
        // The radii between which the last rock is the same, in cells as thick:
        // most are as the one next to them.
        double run_low = 0.0, run_high = -1.0, run_thick = 0.0;
        DeepMaterial run = DeepMaterial::Rock;
        // The last stratum asked for: where it is, among those of the cover
        // or the basement, its rock, and up to where a seam or a vein is at its foot.
        double stratum_low = 0.0, stratum_high = -1.0, thin_until = 0.0;
        bool of_cover = false;
        DeepMaterial stratum = DeepMaterial::Rock, seam = DeepMaterial::Rock;
        // The last cube of ores, and the radii between which the column is in it.
        OreCube cube;
        double cube_low = 0.0, cube_high = -1.0;
        double body_low = 0.0, body_high = 0.0;  ///< and in its body: none if not under
    };

    /// The rock at a radius (m) towards a unit direction, the column's, in
    /// cells `thick` thick (m).
    [[nodiscard]] DeepMaterial rock(Column& column, const Vec3& dir, double radius, double thick) const {
        if (radius > column.run_low && radius < column.run_high && thick == column.run_thick) return column.run;
        return find_rock(column, dir, radius, thick);
    }
    /// The province of a place, and the elevation of the top of its basement (m).
    [[nodiscard]] Province province(const Vec3& dir) const;
    [[nodiscard]] double contact_m(const Vec3& dir) const;

private:
    [[nodiscard]] DeepMaterial find_rock(Column& column, const Vec3& dir, double radius, double thick) const;
    void look(Column& column, const Vec3& dir) const;
    [[nodiscard]] PlateRocks plate_rocks(const Vec3& vertex, Cache& cache) const;
    /// Finds the stratum at a height among them (m), of the cover or of the
    /// basement, for the column.
    void enter_stratum(Column& column, bool cover, double height_m) const;
    /// Finds the cube of ores the column is in at a radius.
    void enter_cube(Column& column, const Vec3& dir, double radius) const;
    [[nodiscard]] OreCube ore_cube(const std::array<std::int64_t, 3>& at) const;
    /// The mineral of a body of ore at a radius in this rock, or the rock.
    [[nodiscard]] DeepMaterial with_ore(Column& column, const Vec3& dir, double radius, DeepMaterial rock) const;

    DeepGeologyParams params_;
    const DeepRelief& relief_;
    std::uint64_t seed_;
    GradientNoise noise_;
};

[[nodiscard]] const char* to_string(DeepGeology::Province province);

}  // namespace sphorex::terrain
