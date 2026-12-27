// Sphorex terrain — tectonic relief.
//
// The surface is split into random plates (a weighted, warped spherical
// Voronoi diagram). Plates do not move: each one is given a random rotation
// (an Euler pole with an angular speed) whose only purpose is to classify the
// boundary with each neighbouring plate as convergent, divergent or transform.
// The relief is then built from the crust type on both sides of the boundary:
//
//   boundary     crusts                  relief
//   ----------   ---------------------   ------------------------------------------------
//   convergent   continental–continental  collision range on both sides (Himalaya)
//   convergent   oceanic–continental      trench on the oceanic side, volcanic arc inland
//                                         on the continental side (Andes)
//   convergent   oceanic–oceanic          trench on the denser (subducting) plate, island
//                                         arc on the other one (Marianas, Japan)
//   divergent    continental–continental  rift valley with raised shoulders (East Africa)
//   divergent    any oceanic side         mid-ocean ridge on the oceanic side(s)
//   transform    any                      a low, narrow ridge
//
// Away from boundaries the elevation is the base level of the crust
// (continents high, ocean floor low), blended across continent/ocean
// boundaries over a margin. Large-scale undulations of that base level
// (lowlands and plateaus, shallow and deep basins) keep the elevations spread
// out, so every sea level floods a different share of the surface. A little
// small-scale noise is added on top.
//
// Hotspots, fixed under the plates, raise volcanoes through the oceanic ones.
// The rotation of its plate carries each volcano away from its hotspot, which
// leaves a chain of them along a circle round the plate's pole: the youngest
// stands over the hotspot, and the older ones have sunk, islands first and
// seamounts further on (Hawaii). A slow plate leaves them on top of each
// other, a larger island. Under a continent a hotspot raises nothing.
//
// Every distance and height is in kilometres; angular distances are converted
// with TectonicParams::planet_radius_km. All values are parameters.
#pragma once

#include "sphorex/terrain/noise.hpp"
#include "sphorex/types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::terrain {

enum class CrustType : std::uint8_t { Oceanic, Continental };
enum class BoundaryType : std::uint8_t { Convergent, Divergent, Transform };

[[nodiscard]] const char* to_string(CrustType crust);
[[nodiscard]] const char* to_string(BoundaryType boundary);

/// Shape of every relief feature (heights and depths are positive numbers;
/// offsets and widths are distances from the plate boundary).
struct ReliefParams {
    // Base levels, far from any boundary.
    double continental_elevation_km = 0.8;
    double oceanic_elevation_km = -4.5;
    /// Width over which the base level blends between a continental and an
    /// oceanic plate (a continental shelf and slope), on each side.
    double margin_width_km = 250.0;
    /// Peak amplitude of the large-scale undulation of each base level.
    double continental_variation_km = 1.5;
    double oceanic_variation_km = 2.5;
    /// Frequency of that undulation (higher = smaller basins and plateaus).
    double base_variation_frequency = 1.8;
    int base_variation_octaves = 4;

    // Convergent boundaries.
    double collision_height_km = 5.5;  ///< continent–continent
    double collision_width_km = 350.0;
    double trench_depth_km = 5.5;  ///< on the subducting oceanic plate
    double trench_offset_km = 60.0;
    double trench_width_km = 100.0;
    double volcanic_arc_height_km = 4.0;  ///< continental side of an ocean–continent boundary
    double volcanic_arc_offset_km = 250.0;
    double volcanic_arc_width_km = 160.0;
    double island_arc_height_km = 5.0;  ///< overriding plate of an ocean–ocean boundary
    double island_arc_offset_km = 200.0;
    double island_arc_width_km = 110.0;

    // Divergent boundaries.
    double ridge_height_km = 2.0;  ///< mid-ocean ridge; decays as sqrt(distance)
    double ridge_width_km = 1200.0;
    double rift_depth_km = 2.0;  ///< continent–continent
    double rift_width_km = 100.0;
    double rift_shoulder_height_km = 1.0;
    double rift_shoulder_offset_km = 150.0;

    // Transform boundaries.
    double transform_height_km = 0.4;
    double transform_width_km = 60.0;

    friend bool operator==(const ReliefParams&, const ReliefParams&) = default;
};

/// The volcanoes of the hotspots (HotspotParams::count = 0: none).
struct HotspotParams {
    int count = 40;  ///< over the whole planet, 0 .. 1000; those under oceanic plates raise volcanoes
    /// The top of the strongest volcanoes when new, over the ocean floor's
    /// base level (ReliefParams::oceanic_elevation_km).
    double height_km = 8.0;
    /// The weakest hotspots reach this share of it (0..1).
    double weakest = 0.6;
    /// How wide a volcano is: the distance at which 1/e of its height is left.
    double width_km = 55.0;
    /// How far a relative speed of 1 carries a volcano in a million years.
    double speed_km_per_myr = 100.0;
    /// Time between a volcano and the next, and age of the oldest left.
    double interval_myr = 1.0;
    double oldest_myr = 40.0;
    /// How much a volcano has sunk after 10 million years; it goes as the
    /// square root of its age.
    double sinking_km = 2.5;

    friend bool operator==(const HotspotParams&, const HotspotParams&) = default;
};

struct TectonicParams {
    std::uint64_t seed = 1;
    int plate_count = 12;  ///< 2 .. 255
    /// Target fraction (0..1) of the surface, by area, covered by continental
    /// plates. Whole plates are chosen, so the result is the closest reachable value.
    double continental_fraction = 0.35;
    /// Physical radius, used to convert angles to kilometres.
    double planet_radius_km = 6371.0;

    /// 0 = plates of similar size; 1 = very different sizes.
    double plate_size_variation = 0.5;
    /// Candidates tried for each plate centre, keeping the one farthest from
    /// the others: 1 = purely random centres, higher = more evenly spread.
    int plate_center_candidates = 8;
    /// Range of the (fictitious) angular speed of each plate. Only relative
    /// speeds matter: they classify boundaries and, with speed_influence,
    /// scale the relief: a relative speed of 1 gives full relief (faster
    /// boundaries are capped).
    double min_plate_speed = 0.2;
    double max_plate_speed = 1.0;
    /// Irregularity of the boundaries (displacement of the lookup point, in
    /// units of the sphere radius; 0 = geodesic boundaries).
    double boundary_warp = 0.15;
    double boundary_warp_frequency = 2.5;
    int boundary_warp_octaves = 3;

    /// A boundary is a transform fault when the normal (closing / opening)
    /// component of the relative motion is smaller than this ratio times the
    /// tangential (shear) component.
    double transform_ratio = 0.5;
    /// 0 = every boundary gets full relief; 1 = relief proportional to the
    /// relative speed of the plates.
    double speed_influence = 0.6;
    /// Random modulation (0..1) of the features along each boundary, so ranges
    /// and trenches are not uniform.
    double feature_variability = 0.45;
    double feature_frequency = 4.0;
    int feature_octaves = 3;
    /// Amplitude (km) and frequency of the small-scale noise added everywhere.
    double roughness_km = 0.25;
    double roughness_frequency = 8.0;
    int roughness_octaves = 4;

    ReliefParams relief;
    HotspotParams hotspots;

    friend bool operator==(const TectonicParams&, const TectonicParams&) = default;
};

struct Plate {
    Vec3 center;    ///< unit seed direction
    Vec3 rotation;  ///< angular velocity ω (axis × speed); only classifies boundaries
    double weight = 0.0;   ///< additive weight (radians): larger values give larger plates
    double density = 0.0;  ///< relative density: the denser oceanic plate subducts
    CrustType crust = CrustType::Oceanic;
    double area_fraction = 0.0;  ///< estimated fraction of the sphere

    /// Tangential velocity the rotation would give at unit direction `dir`.
    [[nodiscard]] Vec3 motion_at(const Vec3& dir) const { return cross(rotation, dir); }
};

/// A volcano that a hotspot has raised.
struct Volcano {
    Vec3 center;            ///< unit direction
    double top_km = 0.0;    ///< elevation of its top, sunk as it is
    double width_km = 0.0;  ///< distance at which 1/e of its height is left
    double age_myr = 0.0;
    int hotspot = 0;  ///< those of one hotspot are a chain, from the youngest on
    int plate = 0;    ///< the plate that carries it
};

/// What the generator knows about one point of the surface.
struct TerrainSample {
    int plate = 0;           ///< plate containing the point
    int neighbor_plate = 0;  ///< plate across the nearest boundary
    CrustType crust = CrustType::Oceanic;
    CrustType neighbor_crust = CrustType::Oceanic;
    BoundaryType boundary = BoundaryType::Transform;  ///< type of that boundary
    double boundary_distance_km = 0.0;
    /// Normal component of the relative motion: > 0 closing, < 0 opening.
    double closing_rate = 0.0;
    /// Tangential (shear) component of the relative motion, ≥ 0.
    double shear_rate = 0.0;
    /// What a convergent boundary raises here (km, ≥ 0): its collision range,
    /// volcanic arc or island arc, as it adds to elevation_km. 0 elsewhere.
    double uplift_km = 0.0;
    /// What the volcanoes of a hotspot raise here (km, ≥ 0), as it adds to
    /// elevation_km.
    double volcano_km = 0.0;
    double elevation_km = 0.0;
};

class TectonicPlanet {
public:
    /// Generates the plates. Throws std::invalid_argument for invalid parameters.
    explicit TectonicPlanet(const TectonicParams& params);

    [[nodiscard]] const TectonicParams& params() const noexcept { return params_; }
    [[nodiscard]] const std::vector<Plate>& plates() const noexcept { return plates_; }
    /// The volcanoes of the hotspots, chain by chain.
    [[nodiscard]] const std::vector<Volcano>& volcanoes() const noexcept { return volcanoes_; }
    /// Estimated fraction of the sphere covered by continental plates.
    [[nodiscard]] double continental_area_fraction() const noexcept { return continental_area_; }

    /// Plate, boundary and elevation at direction `dir` (need not be unit length).
    [[nodiscard]] TerrainSample sample(const Vec3& dir) const;

private:
    struct Nearest {
        int first = 0;
        int second = 0;
        double gap = 0.0;  ///< (d_second − d_first), radians
    };
    [[nodiscard]] Vec3 warp(const Vec3& dir) const;
    [[nodiscard]] Nearest nearest_plates(const Vec3& warped) const;
    /// What the nearest boundary adds to the base level there (km).
    [[nodiscard]] double boundary_relief(const TerrainSample& s, const Vec3& dir, double base_km) const;
    void raise_volcanoes();
    /// What the volcanoes add there to an elevation (km).
    [[nodiscard]] double volcano_relief(const Vec3& dir, double elevation_km) const;

    /// A chain of volcanoes, and a cap that holds all they raise.
    struct Chain {
        Vec3 middle;
        double cos_reach = 1.0;
        std::size_t first = 0;
        std::size_t last = 0;  ///< one past
    };

    TectonicParams params_;
    std::vector<Plate> plates_;
    std::vector<Volcano> volcanoes_;
    std::vector<Chain> chains_;
    double continental_area_ = 0.0;
    GradientNoise warp_x_, warp_y_, warp_z_;
    GradientNoise variability_;
    GradientNoise roughness_;
    GradientNoise base_variation_;
    GradientNoise volcano_shape_;
};

}  // namespace sphorex::terrain
