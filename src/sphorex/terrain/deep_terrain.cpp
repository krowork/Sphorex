#include "sphorex/terrain/deep_terrain.hpp"
#include "../detail.hpp"
#include "cover_layer.hpp"
#include "ground_column.hpp"
#include "one_maker.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace sphorex::terrain {

namespace {

constexpr detail::Require require{"DeepTerrain"};
/// With more waters than this near a chunk, each place looks for its own in
/// their index: looking at them all for each took 40 times as long for the
/// chunks seen from orbit.
constexpr std::size_t kManyWaters = 1'000;

using detail::fine_triple;

using PlateValue = DeepRelief::PlateValue;
using VertexKey = DeepRelief::VertexKey;
using VertexValues = DeepRelief::VertexValues;
using DetailCells = DeepRelief::DetailCells;
using CaveLattice = DeepCaves::Lattice;
using Pieces = CoverLayer::Pieces;

}  // namespace

DeepTerrainParams deep_terrain_params(const TectonicParams& tectonics, const ColumnPlanet& planet) {
    DeepTerrainParams params;
    params.tectonics = tectonics;
    params.sea_level_m = planet.sea_level_km() * 1000.0;
    const ColumnTerrainParams& columns = planet.terrain().params();
    if (!columns.fit_elevation_range) {
        params.lowest_relief_m = columns.min_elevation_km * 1000.0;
        params.highest_relief_m = columns.max_elevation_km * 1000.0;
    }
    return params;
}

DeepTerrain::DeepTerrain(DeepBall ball, const DeepTerrainParams& params, std::shared_ptr<const DeepSurface> surface,
                         std::shared_ptr<const DeepWaters> waters, std::shared_ptr<const DeepCover> cover,
                         std::shared_ptr<const DeepValleys> valleys, std::shared_ptr<const SeaIce> sea_ice)
    : ball_(std::move(ball)),
      relief_(params, ball_.shell_thickness(), std::move(valleys)),
      caves_(params.caves, params.tectonics.seed, relief_.sea_radius(), ball_.shell_thickness()),
      sea_radius_(relief_.sea_radius()),
      surface_(std::move(surface)),
      max_under_(surface_ ? surface_->max_under_m() : 0.0),
      waters_(std::move(waters)),
      cover_(std::move(cover)),
      sea_ice_(std::move(sea_ice)) {
    if (params.geology) geology_.emplace(*params.geology, relief_);
    tiles_making_ = std::make_unique<OneMaker<ChunkKey, std::hash<ChunkKey>>>();
    require(max_under_ >= 0.0, "the surface's max_under_m must not be negative");
    require(ball_.radius() > sea_radius_, "the ball must reach over the sea level");
    WaterLine line{.sea_radius = sea_radius_, .finest_m = ball_.shell_thickness()};
    if (waters_) {
        for (const LakeArea& lake : waters_->lakes()) {
            const double level = sea_radius_ + lake.level_m;  // as ground_of()
            if (level > sea_radius_ && level < ball_.radius()) line.lake_levels.push_back(level);
        }
        std::ranges::sort(line.lake_levels);
    }
    water_line_ = std::make_unique<const WaterLine>(std::move(line));
    // The chunks' layers at the sea level are counted from the first shell
    // of its band.
    if (const std::optional<std::uint32_t> shell = ball_.shell_of(sea_radius_)) {
        layers_from_m_ = ball_.boundary(ball_.band(ball_.shell_depth(*shell)).first) - sea_radius_;
    }
    if (cover_) cover_layer_ = std::make_unique<const CoverLayer>(ball_, *cover_, *water_line_);
}

DeepTerrain::~DeepTerrain() = default;

/// The triangles along the last bisection path walked, from its base
/// triangle: walking a path near it bisects only where they part.
struct DeepTerrain::Walk {
    int base = -1;
    int depth = 0;
    std::uint64_t path = 0;
    std::vector<SphericalTri> tris;  ///< at each depth up to `depth`
    DetailCells cells;               ///< of the detail, at the last column
    DeepRelief::LieValues lies;
};

bool DeepTerrain::may_cave(GroundColumn& g) const {
    return caves_.may_hold(g.cave, g.dir, water_line_->dry(g));
}

bool DeepTerrain::in_cave(const Vec3& point, double depth_m, int level) const {
    if (level > caves_.level() || depth_m <= 0.0 || depth_m >= caves_.params().depth_m) return false;
    // The ground `depth_m` over the point, as its column's is over its
    // cells (the highest of its corners').
    const double radius = point.length();
    GroundColumn g;
    g.radius = radius + depth_m;
    g.dir = point / radius;
    g.water = std::max(sea_radius_, sea_radius_ + water_level(g.dir, level));
    return caves_.inside(g.cave, g.dir, water_line_->dry(g), radius, depth_m);
}

inline DeepMaterial DeepTerrain::at(double radius, GroundColumn& ground, double thick, bool caves) const {
    const DeepMaterial m = thawed(radius, ground, thick, caves);
    // The sea's topmost water, but where a river or a lake comes into it.
    if (m != DeepMaterial::Water || !sea_ice_ || radius >= sea_radius_ || radius + thick < sea_radius_ ||
        ground.water > sea_radius_) {
        return m;
    }
    if (!ground.frozen) ground.frozen = sea_ice_->frozen(ground.dir, sea_radius_, thick);
    return *ground.frozen ? DeepMaterial::SeaIce : m;
}

bool DeepTerrain::may_freeze(const ChunkKey& key) const {
    if (!sea_ice_) return false;
    const ChunkBounds b = ball_.bounds(key);
    // The next cells over and under it too: a cell is no thicker than it.
    const double margin = thickness(key.level);
    if (b.r_inner > sea_radius_ + margin || b.r_outer < sea_radius_ - margin) return false;
    // By its corners and points within: 1/16 of its width apart, or so.
    for (const Vec3& corner : {b.tri.a, b.tri.b, b.tri.c}) {
        if (sea_ice_->cover(corner) > 0.0) return true;
    }
    constexpr int kSplits = 6;
    return std::ranges::any_of(subdivide(b.tri, kSplits), [&](const SphericalTri& part) {
        return sea_ice_->cover((part.a + part.b + part.c).normalized()) > 0.0;
    });
}

inline DeepMaterial DeepTerrain::of_rock(DeepMaterial material, double radius, GroundColumn& ground,
                                         double thick) const {
    if (material != DeepMaterial::Rock || !geology_) return material;
    return geology_->rock(ground.rocks, ground.dir, radius, thick);
}

double DeepTerrain::fallen(GroundColumn& g, double thick) const {
    const bool dry = water_line_->dry(g);
    // Only the entrances come so near the top.
    if (!caves_.may_hold(g.cave, g.dir, dry) || g.cave.entrance <= 0.0) return 0.0;
    static const Matters matters = deep_material_matters();
    const Matter& top = matters[static_cast<std::size_t>(g.layers.top)];
    const Matter& under = matters[static_cast<std::size_t>(g.layers.under)];
    const double soil_m = thick + g.layers.under_m;
    const double finest = ball_.shell_thickness();
    for (double depth = 0.5 * finest; depth < soil_m; depth += 0.25 * finest) {
        if (!caves_.inside(g.cave, g.dir, dry, g.radius - depth, depth)) continue;
        // A beam as thick, held at both its ends, bent by its own weight.
        constexpr double kGravity = 9.81;
        const bool two = depth > thick;
        const double strength = two ? std::max(top.strength, under.strength) : top.strength;
        const double density = two ? std::max(top.density, under.density) : top.density;
        const double wide = g.cave.tunnel_m;
        const double bent = 0.5 * density * 1e-3 * kGravity * wide * wide / depth;  // MPa
        return bent > strength ? depth : 0.0;
    }
    return 0.0;
}

inline DeepMaterial DeepTerrain::thawed(double radius, GroundColumn& ground, double thick, bool caves) const {
    // The level of the sea, or in all the cells but the finest the lake's.
    const double level = water_line_->level(ground, thick);
    // Over a sea floor, the coarse cell under the sea level whose middle
    // is the highest is water, however little of it the sea fills (see
    // the top of this header).
    if (thick >= kSeaCellM && ground.radius < level && radius < level && radius + thick >= level) {
        return DeepMaterial::Water;
    }
    if (radius >= ground.radius) return water_line_->over(radius, ground, thick);
    const double depth = ground.radius - radius;
    if (caves && depth < caves_.params().depth_m &&
        caves_.inside(ground.cave, ground.dir, water_line_->dry(ground), radius, depth)) {
        return DeepMaterial::Air;
    }
    if (!surface_ || depth >= thick + max_under_) return of_rock(DeepMaterial::Rock, radius, ground, thick);
    if (!ground.known) {
        // Under water, how deep (the floor of the sea, a river or a lake).
        // A river's as it is, however deep a coarse cell makes it.
        const double under = ground.river < 0.0 ? ground.radius - ground.water
                                                : std::max(ground.radius - ground.water, -ground.river);
        ground.layers =
            surface_->layers(ground.dir, ground.radius < ground.water ? under : ground.radius - sea_radius_,
                              ground.normal);
        ground.known = true;
    }
    if (caves && depth < thick + ground.layers.under_m) {
        if (!ground.fallen_m) ground.fallen_m = fallen(ground, thick);
        if (depth < *ground.fallen_m) return DeepMaterial::Air;
    }
    if (depth < thick) {
        if (cover_ && thick > DeepCover::kCanopyM && ground.water <= ground.radius) {
            return of_rock(cover_->far_top(ground.dir, cover_ground(ground, sea_radius_), ground.layers.top), radius,
                           ground, thick);
        }
        return of_rock(ground.layers.top, radius, ground, thick);
    }
    return of_rock(depth < thick + ground.layers.under_m ? ground.layers.under : DeepMaterial::Rock, radius, ground,
                   thick);
}

GroundColumn DeepTerrain::corner_ground(const Vec3& dir, const PlateValue& plates, int level, int octaves,
                                        std::span<const std::uint32_t> near, DetailCells* cells,
                                        DeepWaters::WarpCells* warp_cells) const {
    return ground_of(dir, relief_.elevation(dir, plates, level, octaves, cells), level, near, warp_cells);
}

GroundColumn DeepTerrain::corner_ground(const Vec3& dir, int level, int octaves, VertexValues& values,
                                        std::span<const std::uint32_t> near, DetailCells* cells,
                                        DeepWaters::WarpCells* warp_cells) const {
    return corner_ground(dir, relief_.plates_at(dir, values), level, octaves, near, cells, warp_cells);
}

GroundColumn DeepTerrain::column_over(const SphericalTri& column, const std::array<double, 3>& radius,
                                      const std::array<double, 3>& water, const std::array<double, 3>& damp,
                                      const std::array<double, 3>& river) const {
    GroundColumn g;
    g.dir = (column.a + column.b + column.c).normalized();
    const Vec3 a = column.a * radius[0];
    const Vec3 across = cross(column.b * radius[1] - a, column.c * radius[2] - a);
    g.normal = across * ((dot(across, g.dir) < 0.0 ? -1.0 : 1.0) / across.length());
    g.corners = radius;
    g.radius = std::max({radius[0], radius[1], radius[2]});
    g.water = std::min({water[0], water[1], water[2]});
    g.waters = water;
    g.damps = damp;
    g.damp = (damp[0] + damp[1] + damp[2]) / 3.0;
    g.still = water_line_->still_over(water);
    g.river = std::max({river[0], river[1], river[2]});
    return g;
}

CellShape DeepTerrain::shape_at(double middle, double thick, const GroundColumn& ground, DeepMaterial holds) const {
    if (holds == DeepMaterial::Air || holds == DeepMaterial::Water || holds == DeepMaterial::SeaIce) return CellShape::Normal;
    unsigned low = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        if (!(ground.corners[k] > middle)) low |= 1u << k;
    }
    const CellShape shape = top_shape(low).value_or(CellShape::Normal);
    if (shape == CellShape::Normal) return shape;
    // At the water's edge: air over the cell, and water in its rest.
    const double over = middle + thick;
    if (over < ground.radius || water_line_->over(over, ground, thick) == DeepMaterial::Water) return shape;
    for (std::size_t k = 0; k < 3; ++k) {
        if ((low >> k & 1u) != 0 && water_line_->wets(middle, thick, ground.waters[k])) return wet_shape(shape);
    }
    return shape;
}

GroundColumn DeepTerrain::plain_ground(const Vec3& dir, int level) const {
    VertexValues values;
    return corner_ground(dir, level, detail_octaves(level), values, waters_near(dir, level));
}

double DeepTerrain::elevation(const Vec3& dir, int level) const {
    return plain_ground(dir, level).radius - sea_radius_;
}

double DeepTerrain::water_level(const Vec3& dir, int level) const {
    return plain_ground(dir, level).water - sea_radius_;
}

std::vector<std::uint32_t> DeepTerrain::waters_near(const Vec3& dir, int level) const {
    std::vector<std::uint32_t> near;
    if (waters_) waters_->near(dir, 0.0, thickness(level), near);
    return near;
}

GroundColumn DeepTerrain::ground_of(const Vec3& dir, double elevation_m, int level, std::span<const std::uint32_t> near,
                                    DeepWaters::WarpCells* warp_cells) const {
    GroundColumn g;
    g.radius = sea_radius_ + elevation_m;
    g.water = sea_radius_;
    g.dir = dir;
    // Under a chunk seen from orbit lie most of the rivers of a continent: of
    // them, those by the place, from the index. The shape is the same: none
    // of the others reaches it.
    std::vector<std::uint32_t> by_it;
    if (near.size() > kManyWaters) {
        by_it = waters_near(dir, level);
        near = by_it;
    }
    if (!near.empty()) {
        const DeepWaters::Shape shape =
            waters_->shape(dir, elevation_m, thickness(level), near, warp_cells, layers_from_m_);
        g.radius = sea_radius_ + shape.ground_m;
        g.water = std::max(sea_radius_, sea_radius_ + shape.water_m);
        g.damp = shape.damp;
        g.river = shape.river_m;
    }
    return g;
}

std::pair<double, double> DeepTerrain::elevation_range(const ChunkBounds& b) const {
    require(ball_.is_chunk(b.key), "elevation_range: not a chunk of the ball");
    auto [low, high] = relief_.range(b);
    // The waters: how low they cut, how high they raise the ground or stand.
    if (waters_) {
        const auto [centre, angle] = cone_of(b.tri);
        waters_->widen(centre, angle, thickness(b.key.level), low, high);
    }
    return {low, high};
}

std::optional<DeepMaterial> DeepTerrain::uniform_material(const ChunkBounds& b) const {
    const auto [low, high] = elevation_range(b);
    // What stands on the ground, over it.
    const bool covered = cover_layer_ && b.key.level <= cover_layer_->coarsest_level();
    const double over = covered ? cover_layer_->max_over_m(high) : 0.0;
    // A cell holds what is at its middle, which is within the chunk's radii;
    // under the layers at the top of the ground, rock.
    // (A cell is no thicker than its chunk: by the centre, where the bands
    // are thin, much less than its level's.)
    // Without them too: the water keeps the cell under its level over a floor
    // as high (at()).
    double layers = std::min(thickness(b.key.level), b.r_outer - b.r_inner) + max_under_;
    // The caves, in the levels and regions with them.
    if (b.key.level <= caves_.level() && b.r_outer > sea_radius_ + low - caves_.params().depth_m &&
        caves_may_reach(b.tri)) {
        layers = std::max(layers, caves_.params().depth_m);
    }
    if (b.r_outer <= sea_radius_ + low - layers) return DeepMaterial::Rock;
    if (b.r_inner >= sea_radius_ + high) {
        if (b.r_inner >= sea_radius_) {
            if (b.r_inner >= sea_radius_ + high + over) return DeepMaterial::Air;
            return std::nullopt;
        }
        // Not within a cell of the sea level: the chunk makes its top.
        if (b.r_outer + std::ldexp(ball_.shell_thickness(), b.key.level) <= sea_radius_) return DeepMaterial::Water;
    }
    return std::nullopt;
}

ChunkFill DeepTerrain::classify(const ChunkBounds& b) const {
    {
        const std::lock_guard<std::mutex> lock(classified_mutex_);
        const auto found = classified_.find(b.key);
        if (found != classified_.end()) return found->second;
    }
    const ChunkFill fill = uniform_material(b) ? ChunkFill::Uniform : ChunkFill::Mixed;
    const std::lock_guard<std::mutex> lock(classified_mutex_);
    classified_.emplace(b.key, fill);
    return fill;
}

ChunkClassifier DeepTerrain::classifier() const {
    return [this](const ChunkBounds& b) { return classify(b); };
}

void DeepTerrain::clear_classified() const {
    const std::lock_guard<std::mutex> lock(classified_mutex_);
    classified_.clear();
}

ChunkCells DeepTerrain::generate(const ChunkGeometry& g) const { return generate(g, nullptr); }

ChunkCells DeepTerrain::generate(const ChunkGeometry& g, ChunkHalo& halo) const { return generate(g, &halo); }

/// What the columns of a chunk share as generate() goes through them.
struct DeepTerrain::ChunkWork {
    ChunkWork(const DeepTerrain& terrain, const ChunkGeometry& geometry);

    const ChunkGeometry& g;
    int octaves = 0;
    bool caves = false;  ///< of a level with them
    VertexValues values;
    /// The triangles of tectonic_depth() the columns lie in (none: finer
    /// than the columns), and the plates' relief at their corners.
    std::vector<SphericalTri> outer;
    std::vector<std::array<PlateValue, 3>> corners;
    /// The waters near the chunk and the columns across its edges.
    std::vector<std::uint32_t> near;
    CaveLattice lattice;
    DeepGeology::Cache rocks;
    DetailCells detail_cells;
    DeepRelief::LieValues lies;
    DeepWaters::WarpCells warp_cells;
};

DeepTerrain::ChunkWork::ChunkWork(const DeepTerrain& terrain, const ChunkGeometry& geometry)
    : g(geometry),
      octaves(terrain.detail_octaves(geometry.key.level)),
      caves(geometry.key.level <= terrain.caves_.level()) {
    const ChunkKey& key = g.key;
    const int t = key.triangle_depth();
    const int tectonic = terrain.relief_.tectonic_depth();
    if (t >= tectonic) {
        outer.push_back(path_triangle(key.base, tectonic, key.path >> (t - tectonic)));
    } else if (key.cell_depth() >= tectonic) {
        outer = subdivide(g.tri, tectonic - t);
    }
    corners.resize(outer.size());
    for (std::size_t i = 0; i < outer.size(); ++i) {
        corners[i] = {terrain.relief_.plate_value(outer[i].a, values), terrain.relief_.plate_value(outer[i].b, values),
                      terrain.relief_.plate_value(outer[i].c, values)};
    }
    if (terrain.waters_) {
        const auto [centre, angle] = cone_of(g.tri);
        terrain.waters_->near(centre, 1.25 * angle, terrain.thickness(key.level), near);
    }
}

class DeepTerrain::Probe final : public CoverProbe {
public:
    Probe(const DeepTerrain& terrain, VertexValues& values) : terrain_(terrain), values_(values) {}

    CoverGround ground(const Vec3& dir, int level) override {
        const GroundColumn g = at(dir, level);
        return {g.radius - terrain_.sea_radius_, g.water - terrain_.sea_radius_, g.damp, {}};
    }
    CoverLie lie(const Vec3& dir) override { return terrain_.relief_.lie(dir, lies_); }
    bool hollow(const Vec3& dir) override {
        if (terrain_.caves_.level() < 0) return false;
        GroundColumn g = at(dir, 0);
        g.normal = g.dir;  // as if level, for its soil
        const double thick = terrain_.ball_.shell_thickness();
        return terrain_.at(g.radius - 0.6 * thick, g, thick, true) == DeepMaterial::Air;
    }

private:
    GroundColumn at(const Vec3& dir, int level) {
        return terrain_.corner_ground(dir, level, terrain_.detail_octaves(level), values_,
                                      terrain_.waters_near(dir, level), &cells_);
    }
    const DeepTerrain& terrain_;
    VertexValues& values_;
    DetailCells cells_;
    DeepRelief::LieValues lies_;
};

void DeepTerrain::column_cells(const ChunkGeometry& g, GroundColumn& ground, bool caves, std::uint8_t* out,
                               CellShape* shapes, std::size_t stride) const {
    const std::uint32_t layers = g.layers();
    for (std::uint32_t l = 0; l < layers; ++l) {
        const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
        const DeepMaterial m = at(middle, ground, g.radii[l + 1] - g.radii[l], caves);
        out[l * stride] = static_cast<std::uint8_t>(m);
        shapes[l * stride] = shape_at(middle, g.radii[l + 1] - g.radii[l], ground, m);
    }
}

void DeepTerrain::halo_across(ChunkWork& w, const ColumnTile& tile, const Pieces& pieces, ChunkHalo& halo) const {
    // Across the chunk's edges, each column as its own chunk has it.
    const ChunkGeometry& g = w.g;
    const std::uint32_t layers = g.layers();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    const HaloShells shells = halo_shells(ball_, g);
    halo.across.clear();
    halo.sides.resize(topology.borders.size() * layers);
    halo.side_shapes.assign(halo.sides.size(), CellShape::Normal);
    halo.side_rests.assign(halo.sides.size(), static_cast<std::uint8_t>(DeepMaterial::Air));
    // The ground at the chunk's corners on its edge, which the columns
    // across share, by their bits.
    std::unordered_map<VertexKey, std::array<double, 4>, DeepRelief::VertexHash> on_edge;
    for (const auto& [j, e] : topology.borders) {
        const std::array<Vec3, 3> at_corner{g.columns[j].a, g.columns[j].b, g.columns[j].c};
        for (const int k : {(e + 1) % 3, (e + 2) % 3}) {
            const std::uint32_t c = topology.corners[j][static_cast<std::size_t>(k)];
            on_edge.try_emplace(VertexKey::of(at_corner[static_cast<std::size_t>(k)]),
                                std::array{tile.corner_radius[c], tile.corner_water[c], tile.corner_damp[c],
                                           tile.corner_river[c]});
        }
    }
    const int octaves = detail_octaves(g.key.level);
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        const auto [j, e] = topology.borders[i];
        // As cell_across(): half as far past the edge as the column's middle
        // is inside it.
        const SphericalTri& own = g.columns[j];
        const auto [u, v] = own.edge(e);
        const Vec3 on = (u + v).normalized();
        const Vec3 point = (on + (on - own.vertex_centroid()) * 0.5).normalized();
        const auto [across, tri] = column_at(point, g.key, g.first_shell);
        std::array<double, 3> radius{}, water{}, damp{}, river{};
        const std::array<Vec3, 3> corners{tri.a, tri.b, tri.c};
        for (std::size_t k = 0; k < 3; ++k) {
            if (const auto found = on_edge.find(VertexKey::of(corners[k])); found != on_edge.end()) {
                const auto& [its_radius, its_water, its_damp, its_river] = found->second;
                radius[k] = its_radius;
                water[k] = its_water;
                damp[k] = its_damp;
                river[k] = its_river;
            } else {
                const GroundColumn c = corner_ground(corners[k], g.key.level, octaves, w.values, w.near,
                                                     &w.detail_cells, &w.warp_cells);
                radius[k] = c.radius;
                water[k] = c.water;
                damp[k] = c.damp;
                river[k] = c.river;
            }
        }
        GroundColumn ground = column_over(tri, radius, water, damp, river);
        if (tells_lie(g.key.level)) {
            for (std::size_t k = 0; k < 3; ++k) ground.lies[k] = relief_.lie(corners[k], w.lies);
        }
        ground.cave.lattice = &w.lattice;
        ground.rocks.cache = &w.rocks;
        const bool caves = w.caves && may_cave(ground);
        halo.across.push_back(across);
        column_cells(g, ground, caves, &halo.sides[i * layers], &halo.side_shapes[i * layers], 1);
        std::uint8_t over = static_cast<std::uint8_t>(DeepMaterial::Air);
        if (!shells.outside) over = static_cast<std::uint8_t>(at(shells.over, ground, shells.over_m, caves));
        if (cover_layer_ && g.key.level <= cover_layer_->coarsest_level()) {
            cover_layer_->lay_across(g, across, tri, ground, pieces, &halo.sides[i * layers],
                                     &halo.side_shapes[i * layers], shells.outside ? 0.0 : shells.over,
                                     shells.over_m, &over);
        }
        // What the rest of each holds: the cell over it, or of a bottom
        // shape (of the cover) the one under it.
        for (std::uint32_t l = 0; l + 1 < layers; ++l) halo.side_rests[i * layers + l] = halo.sides[i * layers + l + 1];
        halo.side_rests[i * layers + layers - 1] = over;
        for (std::uint32_t l = 0; l < layers; ++l) {
            if (!is_bottom_shape(halo.side_shapes[i * layers + l])) continue;
            if (l > 0) {
                halo.side_rests[i * layers + l] = halo.sides[i * layers + l - 1];
            } else if (g.key.group > 0) {
                ChunkCell under = across;
                --under.key.group;
                under.local += (kChunkLayers - 1) * under.key.columns();
                halo.side_rests[i * layers] = static_cast<std::uint8_t>(material(under));
            }
        }
    }
    // The rests are kept without shapes, for edits that give some.
    if (std::ranges::all_of(halo.side_shapes, [](CellShape c) { return c == CellShape::Normal; })) {
        halo.side_shapes.clear();
    }
}

double DeepTerrain::finest_top(double water) const {
    // The finest cells hold water where they are wholly under its level.
    return water > sea_radius_ ? ball_.boundary(*ball_.shell_of(water)) : sea_radius_;
}

void DeepTerrain::halo_still(const ChunkGeometry& g, const ColumnTile& tile, const ChunkCells& cells,
                             ChunkHalo& halo) const {
    halo.still.clear();
    if (!waters_ || !water_line_->levelled(thickness(g.key.level))) return;
    const auto wet = [](const std::vector<std::uint8_t>& of) {
        return std::ranges::find(of, static_cast<std::uint8_t>(DeepMaterial::Water)) != of.end();
    };
    if (!wet(cells.cells) && !wet(halo.sides) && !wet(halo.above) && !wet(halo.below)) return;
    // The top of a river's water in the cells of this level: those wholly
    // under it (WaterLine::over()).
    const double thick = g.radii[1] - g.radii[0];
    const auto top_of = [&](double water) {
        return g.radii[0] + std::floor((water - g.radii[0]) / thick + 1e-6) * thick;
    };
    // That of a column is as low as at the lowest of its corners: at each
    // corner, that of the lowest of the columns around it with any.
    std::vector<double> lowest;
    if (std::ranges::any_of(tile.corner_river, [](double m) { return m >= 0.0; })) {
        lowest = tile.corner_water;
        const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
        for (const std::array<std::uint32_t, 3>& corners : topology.corners) {
            const double least = std::min({tile.corner_water[corners[0]], tile.corner_water[corners[1]],
                                           tile.corner_water[corners[2]]});
            if (!(least > sea_radius_)) continue;
            for (const std::uint32_t c : corners) lowest[c] = std::min(lowest[c], least);
        }
    }
    for (std::size_t c = 0; c < tile.corner_water.size(); ++c) {
        const double water = tile.corner_water[c];
        if (!(water > sea_radius_)) continue;
        StillWater at{water, finest_top(water), {}};
        if (!std::ranges::binary_search(water_line_->lake_levels, water)) {
            if (tile.corner_river[c] < 0.0) continue;
            at.level = top_of(water);
            at.lowest = top_of(lowest[c]);
        }
        auto same = std::ranges::find_if(halo.still, [&](const StillWater& s) {
            return s.level == at.level && s.top == at.top && s.lowest == at.lowest;
        });
        if (same == halo.still.end()) same = halo.still.insert(same, std::move(at));
        same->corners.push_back(static_cast<std::uint16_t>(c));
    }
    if (halo.still.size() == 1 && halo.still[0].corners.size() == tile.corner_water.size()) {
        halo.still[0].corners = {};
    }
}

void DeepTerrain::halo_beds(const ChunkGeometry& g, const ColumnTile& tile, ChunkHalo& halo) const {
    halo.beds.clear();
    if (!water_line_->levelled(thickness(g.key.level))) return;
    const double thick = g.radii[1] - g.radii[0];
    for (std::size_t c = 0; c < tile.corner_river.size(); ++c) {
        if (tile.corner_river[c] < 0.0) continue;
        // Under the top its water is drawn at (halo_still()).
        const double bed = finest_top(tile.corner_water[c]) - tile.corner_river[c];
        const double lowest = tile.corner_radius[c] - 1.5 * thick;
        if (bed <= g.radii.front() || lowest >= g.radii.back()) continue;
        halo.beds.push_back({static_cast<std::uint16_t>(c), lowest, bed});
    }
}

ChunkCells DeepTerrain::generate(const ChunkGeometry& g, ChunkHalo* halo) const {
    require(ball_.is_chunk(g.key), "generate: not a chunk of the ball");
    ChunkCells out;
    out.key = g.key;
    if (halo == nullptr) {
        // Of rock, which may be of several kinds.
        const std::optional<DeepMaterial> known = uniform_material(ball_.bounds(g.key));
        if (known && (*known != DeepMaterial::Rock || !geology_ || thickness(g.key.level) > DeepGeology::kStrataM)) {
            out.uniform = static_cast<std::uint8_t>(*known);
            return out;
        }
    }
    ChunkWork w(*this, g);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    out.cells.resize(static_cast<std::size_t>(g.layers()) * columns);
    out.shapes.assign(out.cells.size(), CellShape::Normal);
    const HaloShells shells = halo ? halo_shells(ball_, g) : HaloShells{};
    if (halo != nullptr) {
        halo->above.assign(columns, static_cast<std::uint8_t>(DeepMaterial::Air));
        halo->below.assign(g.first_shell == 0 ? 0 : columns, 0);
        halo->above_shapes.assign(columns, CellShape::Normal);
        halo->below_shapes.assign(halo->below.size(), CellShape::Normal);
    }
    const std::shared_ptr<const ColumnTile> tile = column_tile(w);
    // The pieces near it, unless the chunk is all over them.
    Pieces pieces;
    if (!tile->places.empty() && (halo && !halo->below.empty() ? shells.under : g.radii[0]) < tile->cover_highest) {
        Probe probe(*this, w.values);
        pieces = cover_layer_->pieces_of(*tile, g.key.level, probe);
    }
    // The lowest cell's middle over every column's ground and water, and
    // over the sea: every cell air, as at() would find one by one, and the
    // cell under the chunk too if it is as high (cells over the ground are
    // never in caves).
    const double lowest = 0.5 * (g.radii[0] + g.radii[1]);
    const bool air_under = halo == nullptr || halo->below.empty() ||
                           (shells.under >= std::max(tile->highest, tile->cover_highest) && shells.under >= sea_radius_);
    if (lowest >= std::max(tile->highest, tile->cover_highest) && lowest >= sea_radius_ && air_under) {
        constexpr auto kAir = static_cast<std::uint8_t>(DeepMaterial::Air);
        if (halo != nullptr) {
            std::ranges::fill(halo->below, kAir);
            halo->above_shapes.clear();
            halo->below_shapes.clear();
            halo_across(w, *tile, pieces, *halo);
        }
        std::ranges::fill(out.cells, kAir);
        if (halo != nullptr) {
            halo_still(g, *tile, out, *halo);
            halo_beds(g, *tile, *halo);
            halo->flows = tile->flows;
        }
        out.compact();
        return out;
    }
    for (std::uint32_t j = 0; j < columns; ++j) {
        GroundColumn ground = tile_ground(*tile, topology, j, *water_line_);
        ground.cave.lattice = &w.lattice;
        ground.rocks.cache = &w.rocks;
        const bool caves = w.caves && may_cave(ground);
        // Up the column (a cube's fields are kept from one cell to the next).
        if (halo != nullptr && !halo->below.empty()) {
            const DeepMaterial m = at(shells.under, ground, shells.under_m, caves);
            halo->below[j] = static_cast<std::uint8_t>(m);
            halo->below_shapes[j] = shape_at(shells.under, shells.under_m, ground, m);
        }
        column_cells(g, ground, caves, &out.cells[j], &out.shapes[j], columns);
        if (halo != nullptr && !shells.outside) {
            const DeepMaterial m = at(shells.over, ground, shells.over_m, caves);
            halo->above[j] = static_cast<std::uint8_t>(m);
            halo->above_shapes[j] = shape_at(shells.over, shells.over_m, ground, m);
        }
    }
    if (tile->cover_highest > 0.0) cover_layer_->lay_over_chunk(g, *tile, pieces, out, halo);
    if (halo != nullptr) {
        for (std::vector<CellShape>* shapes : {&halo->above_shapes, &halo->below_shapes}) {
            if (std::ranges::all_of(*shapes, [](CellShape c) { return c == CellShape::Normal; })) shapes->clear();
        }
        halo_across(w, *tile, pieces, *halo);
        halo_still(g, *tile, out, *halo);
        halo_beds(g, *tile, *halo);
        halo->flows = tile->flows;
    }
    out.compact();
    return out;
}

int DeepTerrain::coarsest_piece_level() const noexcept {
    return cover_layer_ ? cover_layer_->coarsest_piece_level() : -1;
}

std::shared_ptr<const ColumnTile> DeepTerrain::column_tile(ChunkWork& w) const {
    ChunkKey footprint = w.g.key;
    footprint.group = 0;
    const std::uint64_t version = cover_layer_ ? cover_layer_->version() : 0;
    {
        std::unique_lock<std::mutex> lock(tiles_mutex_);
        const auto held = tiles_making_->find_or_begin(lock, footprint, [&]() -> std::shared_ptr<const ColumnTile> {
            const auto found = tiles_.find(footprint);
            return found != tiles_.end() && found->second->cover_version >= version ? found->second : nullptr;
        });
        if (held) return held;
    }
    // Made unlocked, by one worker: the others that want it wait.
    OneMaker<ChunkKey, std::hash<ChunkKey>>::Turn turn(*tiles_making_, tiles_mutex_, footprint);
    auto tile = std::make_shared<ColumnTile>();
    tile->cover_version = version;
    const ChunkGeometry& g = w.g;
    const std::size_t columns = g.columns.size();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    tile->radius.resize(columns);
    tile->water.resize(columns);
    tile->dir.resize(columns);
    tile->normal.resize(columns);
    // The ground at each corner once, then each column's from its corners.
    tile->corner_radius.resize(topology.corner_count);
    tile->corner_water.resize(topology.corner_count);
    tile->corner_damp.resize(topology.corner_count);
    tile->corner_river.resize(topology.corner_count);
    const bool lies = tells_lie(g.key.level);
    if (lies) tile->corner_lie.resize(topology.corner_count);
    std::vector<bool> known(topology.corner_count, false);
    const int octaves = detail_octaves(g.key.level);
    const int t = g.key.triangle_depth();
    const int cd = g.key.cell_depth();
    // The plates at a corner of column j: in the triangle of
    // tectonic_depth() the column lies in, where the corner is well within
    // it (plates_at() walks there from the base triangle), else walked to.
    const auto plates = [&](std::uint32_t j, const Vec3& dir) {
        if (!w.outer.empty()) {
            const std::size_t i = t >= relief_.tectonic_depth() ? 0 : j >> (cd - relief_.tectonic_depth());
            const SphericalTri& o = w.outer[i];
            const double margin = 1e-9 * (o.b - o.c).length_squared();
            if (fine_triple(o.b, o.c, dir) > margin && fine_triple(o.c, o.a, dir) > margin &&
                fine_triple(o.a, o.b, dir) > margin) {
                return DeepRelief::interpolate(o, w.corners[i], dir);
            }
        }
        return relief_.plates_at(dir, w.values);
    };
    double highest = -std::numeric_limits<double>::infinity();
    for (std::uint32_t j = 0; j < columns; ++j) {
        const SphericalTri& column = g.columns[j];
        const std::array<Vec3, 3> at_corner{column.a, column.b, column.c};
        std::array<double, 3> radius{}, water{}, damp{}, river{};
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t c = topology.corners[j][k];
            if (!known[c]) {
                const GroundColumn corner = corner_ground(at_corner[k], plates(j, at_corner[k]), g.key.level, octaves,
                                                          w.near, &w.detail_cells, &w.warp_cells);
                tile->corner_radius[c] = corner.radius;
                tile->corner_water[c] = corner.water;
                tile->corner_damp[c] = corner.damp;
                tile->corner_river[c] = corner.river;
                if (corner.river >= 0.0 && thickness(g.key.level) <= kFlowCellM) {
                    tile->flows.push_back({static_cast<std::uint16_t>(c),
                                           waters_->flow(at_corner[k], thickness(g.key.level), w.near)});
                }
                if (lies) tile->corner_lie[c] = relief_.lie(at_corner[k], w.lies);
                known[c] = true;
            }
            radius[k] = tile->corner_radius[c];
            water[k] = tile->corner_water[c];
            damp[k] = tile->corner_damp[c];
            river[k] = tile->corner_river[c];
        }
        const GroundColumn ground = column_over(column, radius, water, damp, river);
        tile->radius[j] = ground.radius;
        tile->water[j] = ground.water;
        tile->dir[j] = ground.dir;
        tile->normal[j] = ground.normal;
        highest = std::max({highest, ground.radius, ground.water});
    }
    tile->highest = highest;
    if (cover_layer_ && g.key.level <= cover_layer_->coarsest_level()) {
        Probe probe(*this, w.values);
        cover_layer_->stand_on(*tile, g, probe);
    }
    const std::lock_guard<std::mutex> lock(tiles_mutex_);
    turn.release();
    if (const auto old = tiles_.find(footprint); old != tiles_.end()) {
        old->second = tile;  // of another version of the cover: in its place
        return tile;
    }
    tiles_.emplace(footprint, tile);
    if (tile_order_.size() < kTiles) {
        tile_order_.push_back(footprint);
    } else {
        tiles_.erase(tile_order_[tile_next_]);
        tile_order_[tile_next_] = footprint;
        tile_next_ = (tile_next_ + 1) % kTiles;
    }
    return tile;
}

DeepMaterial DeepTerrain::material(const ChunkCell& cell) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    DeepGeology::Cache rocks;
    return value(cell, values, walk, lattice, rocks).first;
}

std::vector<DeepMaterial> DeepTerrain::materials(std::span<const ChunkCell> cells) const {
    std::vector<DeepMaterial> out;
    out.reserve(cells.size());
    for (const auto& [material, shape] : materials_and_shapes(cells)) out.push_back(material);
    return out;
}

std::vector<std::pair<DeepMaterial, CellShape>> DeepTerrain::materials_and_shapes(
    std::span<const ChunkCell> cells) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    DeepGeology::Cache rocks;
    std::vector<std::pair<DeepMaterial, CellShape>> out;
    out.reserve(cells.size());
    for (const ChunkCell& cell : cells) out.push_back(value(cell, values, walk, lattice, rocks));
    return out;
}

const SphericalTri& DeepTerrain::walk_to(Walk& w, int base, int depth, std::uint64_t path) {
    int kept = 0;  // depths shared with the last path
    if (w.base == base && !w.tris.empty()) {
        const int common = std::min(w.depth, depth);
        const std::uint64_t differ = (path >> (depth - common)) ^ (w.path >> (w.depth - common));
        kept = common - static_cast<int>(std::bit_width(differ));
    } else {
        w.tris.assign(1, base_triangle(base));
        w.base = base;
    }
    w.tris.resize(static_cast<std::size_t>(kept) + 1);
    for (int d = kept; d < depth; ++d) {
        // As path_triangle(): bit d of the path from the top picks the child.
        const auto [c0, c1] = w.tris.back().bisect();
        w.tris.push_back(((path >> (depth - 1 - d)) & 1u) != 0 ? c1 : c0);
    }
    w.depth = depth;
    w.path = path;
    return w.tris.back();
}

CellShape DeepTerrain::shape(const ChunkCell& cell) const { return material_and_shape(cell).second; }

std::pair<DeepMaterial, CellShape> DeepTerrain::material_and_shape(const ChunkCell& cell) const {
    VertexValues values;
    Walk walk;
    CaveLattice lattice;
    DeepGeology::Cache rocks;
    return value(cell, values, walk, lattice, rocks);
}

std::pair<DeepMaterial, CellShape> DeepTerrain::value(const ChunkCell& cell, VertexValues& values, Walk& walk,
                                                      CaveLattice& lattice, DeepGeology::Cache& rocks) const {
    GroundColumn surface = ground(cell, values, walk);
    surface.cave.lattice = &lattice;
    surface.rocks.cache = &rocks;
    const int level = cell.key.level;
    const auto [first, top] = ball_.cell_shells(cell);
    const double middle = 0.5 * (ball_.boundary(first) + ball_.boundary(top));
    const double thick = ball_.boundary(top) - ball_.boundary(first);
    const DeepMaterial holds = at(middle, surface, thick, level <= caves_.level());
    if (cover_layer_ && level <= cover_layer_->coarsest_level() && holds == DeepMaterial::Air) {
        Probe probe(*this, values);
        const SphericalTri column = walk.tris.back();
        return cover_layer_->in_cell(cell, middle, thick, column, surface, probe);
    }
    return {holds, shape_at(middle, thick, surface, holds)};
}

std::pair<ChunkCell, SphericalTri> DeepTerrain::column_at(const Vec3& dir, const ChunkKey& like,
                                                          std::uint32_t shell) const {
    const int cd = like.cell_depth();
    DeepCellId id;
    id.base = static_cast<std::uint8_t>(octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir));
    id.depth = like.depth;
    id.shell = shell;
    SphericalTri tri = base_triangle(id.base);
    for (int d = 0; d < cd; ++d) {
        const auto [c0, c1] = tri.bisect();
        const bool first = fine_triple(c0.a, tri.a, dir) >= 0.0;
        id.path = (id.path << 1) | (first ? 0u : 1u);
        tri = first ? c0 : c1;
    }
    id.path <<= like.depth - cd;
    return {ball_.cell_of(id, like.level), tri};
}

GroundColumn DeepTerrain::ground(const ChunkCell& cell, VertexValues& values, Walk& walk) const {
    require(ball_.is_chunk_cell(cell), "material: not a cell of a chunk of the ball");
    const ChunkKey& key = cell.key;
    const int cd = key.cell_depth();
    const DeepCellId first = ball_.first_cell(cell);
    const std::uint64_t path = first.path >> (key.depth - cd);
    // As generate(): the column's triangle, walked by the same bisections,
    // and the ground at its corners.
    const SphericalTri column = walk_to(walk, key.base, cd, path);
    const int octaves = detail_octaves(key.level);
    std::array<double, 3> radius{}, water{}, damp{}, river{};
    const std::array<Vec3, 3> corners{column.a, column.b, column.c};
    for (std::size_t k = 0; k < 3; ++k) {
        const GroundColumn c =
            corner_ground(corners[k], key.level, octaves, values, waters_near(corners[k], key.level), &walk.cells);
        radius[k] = c.radius;
        water[k] = c.water;
        damp[k] = c.damp;
        river[k] = c.river;
    }
    GroundColumn out = column_over(column, radius, water, damp, river);
    if (tells_lie(key.level)) {
        for (std::size_t k = 0; k < 3; ++k) out.lies[k] = relief_.lie(corners[k], walk.lies);
    }
    return out;
}

}  // namespace sphorex::terrain
