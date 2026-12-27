// The clouds of a deep planet as blocks: see deep_clouds.hpp.
#include "scene/deep_clouds.hpp"

#include "scene/latest_only.hpp"

#include <sphorex/math_geo.hpp>
#include <sphorex/view.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <thread>
#include <unordered_set>
#include <utility>

#ifdef __linux__
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace sphorex::viewer {

namespace {

ContentKinds make_sky_kinds() {
    ContentKinds kinds{};
    kinds.fill(ContentKind::Empty);
    for (int g = 1; g < clouds::kCloudGenusCount; ++g) {
        kinds[cloud_contents(static_cast<clouds::CloudGenus>(g))] = ContentKind::Translucent;
    }
    return kinds;
}

/// The octaves of the clouds' noise for the cells of a level: the finest
/// ones are lost in cells as large as they are.
int detail_of(int level) { return std::max(1, CloudShape::kOctaves - level); }

/// Octaves of the far clouds' pattern: they are seen from far.
constexpr int kFarOctaves = 2;
/// The far clouds behind the ball this far under the sea level are hidden
/// (m): under the deepest sea.
constexpr double kHidingDepthM = 12'000.0;

/// The direction of the middle of a cell of a level, as its own chunk has
/// it (the centroid of its column's triangle).
Vec3 cell_direction(const DeepBall& ball, const ChunkCell& cell) {
    const DeepCellId first = ball.first_cell(cell);
    const int depth = cell.key.cell_depth();
    const std::uint64_t path = first.path >> (int{first.depth} - depth);
    return path_triangle(first.base, depth, path).vertex_centroid();
}

/// The radii of the middles of the cells over and under a chunk, in its
/// band, as thick as its own (as the terrain's halo has them); NaN for none.
std::pair<double, double> over_and_under(const DeepBall& ball, const ChunkGeometry& g) {
    const std::uint64_t thick = std::uint64_t{1} << g.key.level;
    double over = std::numeric_limits<double>::quiet_NaN();
    if (g.end_shell < ball.num_shells()) {
        const std::uint32_t band_end = ball.band(g.key.depth).second;
        const auto over_end = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            g.end_shell + thick, g.end_shell < band_end ? std::uint64_t{band_end} : std::uint64_t{ball.num_shells()}));
        over = 0.5 * (ball.boundary(g.end_shell) + ball.boundary(over_end));
    }
    double under = std::numeric_limits<double>::quiet_NaN();
    if (g.first_shell > 0) {
        const std::uint32_t under_first = g.first_shell > thick ? g.first_shell - static_cast<std::uint32_t>(thick) : 0;
        under = 0.5 * (ball.boundary(under_first) + ball.boundary(g.first_shell));
    }
    return {over, under};
}

/// What a cell of the weather is as a block: cloud of its genus if it is
/// dense enough, else air.
std::uint8_t block_of(const SkyCell& cell) {
    if (cell.density < DeepClouds::kSolid || cell.kind < 1 || cell.kind >= clouds::kCloudGenusCount) return 0;
    return cloud_contents(static_cast<clouds::CloudGenus>(cell.kind));
}

/// The chunks of a selection, to say which next to one of them lie at
/// another level (OtherLevel), and at which (DrawnLevel).
class Levels {
public:
    Levels(const DeepBall& ball, const std::vector<ChunkKey>& keys)
        : ball_(ball), picked_(keys.begin(), keys.end()) {
        // Those with finer ones picked under them.
        for (const ChunkKey& key : keys) {
            for (ChunkKey k = key; k.level < kMaxChunkLevel;) {
                k = ball_.parent_chunk(k);
                if (!split_.insert(k).second) break;
            }
        }
    }
    [[nodiscard]] bool other(const ChunkKey& key) const {
        if (picked_.contains(key)) return false;
        if (split_.contains(key)) return true;
        for (ChunkKey k = key; k.level < kMaxChunkLevel;) {
            k = ball_.parent_chunk(k);
            if (picked_.contains(k)) return true;
        }
        return false;
    }
    [[nodiscard]] std::optional<int> drawn(const DeepCellId& id) const {
        for (int level = 0; level <= kMaxChunkLevel; ++level) {
            if (picked_.contains(ball_.chunk_of(id, level))) return level;
        }
        return std::nullopt;
    }

private:
    const DeepBall& ball_;
    std::unordered_set<ChunkKey> picked_;
    std::unordered_set<ChunkKey> split_;
};

/// What a far cloud's column holds (see deep_clouds.hpp), its cells
/// `cell_m` across.
std::uint8_t far_block(const CloudShape& shape, const clouds::CloudField::Frame& frame, const Vec3& dir,
                       double sea_radius_m, double weather_days, double cell_m) {
    const clouds::CloudField& field = shape.clouds();
    const clouds::CloudField::Sample s = field.sample(field.probe(field_place(dir, sea_radius_m)), frame);
    // Of the single clouds' pattern, at least a few cells across.
    const double scale = std::max(CloudShape::kSystemM, DeepClouds::kFarCellsPerCloud * cell_m);
    // The genera of the air there, as the map has them.
    clouds::CloudSample air = s;
    air.cover = 1.0;
    air.puff = 1.0;
    air.base_shift = 0.0;
    air.high_cover = s.high_cell_cover > 0.0 ? 1.0 : 0.0;
    air.high_puff = 1.0;
    if (s.cell_cover > 0.0 && s.cover >= CloudShape::kMinCover &&
        shape.system(dir, sea_radius_m, weather_days, s.wind, 0, kFarOctaves, scale) > shape.threshold(s.cover)) {
        const clouds::CloudGenus genus = field.genera().genus(air);
        if (genus != clouds::CloudGenus::None) return cloud_contents(genus);
    }
    if (s.high_cell_cover > 0.0 && s.high_cover >= CloudShape::kMinCover &&
        shape.system(dir, sea_radius_m, weather_days, s.wind, 1, kFarOctaves, scale) > shape.threshold(s.high_cover)) {
        const clouds::CloudGenus genus = field.genera().high_genus(air);
        if (genus != clouds::CloudGenus::None) return cloud_contents(genus);
    }
    return 0;
}

/// The shape of a cell of cloud, layer l of a column whose blocks are
/// `column` (layers + 2 of them: under, the layers, over), with those of the
/// columns through its corners a, b, c: under air, its top lowered at the
/// corners where, at its middle, it is air; over air but under cloud, its
/// bottom raised there. Normal elsewhere, or where all its corners or none
/// are air. So its rest is air, as a shape's rest holds what is over or
/// under it.
CellShape cloud_shape(std::span<const std::uint8_t> column, std::uint32_t l,
                      const std::array<std::span<const std::uint8_t>, 3>& corners) {
    if (column[l + 1] == 0) return CellShape::Normal;
    const bool top = column[l + 2] == 0;
    if (!top && column[l] != 0) return CellShape::Normal;
    unsigned air = 0;
    for (unsigned k = 0; k < 3; ++k) {
        if (corners[k][l + 1] == 0) air |= 1u << k;
    }
    return shape_collapsing(air, top).value_or(CellShape::Normal);
}

/// Might the cell of layer l of a column be shaped (cloud_shape()), before
/// its corners are known?
bool may_be_shaped(std::span<const std::uint8_t> column, std::uint32_t l) {
    return column[l + 1] != 0 && (column[l + 2] == 0 || column[l] == 0);
}

}  // namespace

const ContentKinds& sky_kinds() {
    static const ContentKinds kinds = make_sky_kinds();
    return kinds;
}

ChunkMesh sky_chunk_mesh(const DeepBall& ball, const ChunkKey& key, const CloudShape& shape, const WeatherMap& map,
                         double sea_radius_m, double weather_days, const DrawnLevel& drawn_level, int* finest) {
    const ChunkGeometry g = ball.geometry(key);
    if (finest != nullptr) *finest = key.level;
    const int detail = detail_of(key.level);
    const double time = DeepClouds::weather_time(weather_days, key.level);
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::uint32_t layers = g.layers();
    const double cell_m = g.radii[1] - g.radii[0];
    const auto [over, under] = over_and_under(ball, g);
    // The heaps around it, seen in its cells, as far as the columns across
    // its edges.
    const Cone cone = cone_of(g.tri);
    const Heaps heaps =
        shape.heaps_near(map, cone.axis, cone.angle * sea_radius_m + 4.0 * cell_m, sea_radius_m, time, cell_m);

    // The blocks of a column at the middles of its layers, the one under
    // them and the one over them (none: under the sea, so air).
    std::vector<Vec3> points(layers + 2);
    std::vector<SkyCell> weather(layers + 2);
    std::vector<std::uint8_t> blocks(layers + 2);
    const auto column_of = [&](const Vec3& dir) {
        points[0] = std::isnan(under) ? Vec3{} : dir * under;
        for (std::uint32_t l = 0; l < layers; ++l) points[l + 1] = dir * (0.5 * (g.radii[l] + g.radii[l + 1]));
        points[layers + 1] = std::isnan(over) ? Vec3{} : dir * over;
        shape.cells(map, dir, sea_radius_m, time, detail, heaps, cell_m, points, weather);
        bool any = false;
        for (std::size_t i = 0; i < blocks.size(); ++i) {
            blocks[i] = block_of(weather[i]);
            any = any || (blocks[i] != 0 && i >= 1 && i <= layers);
        }
        return any;
    };

    ChunkCells cells;
    cells.key = key;
    cells.cells.assign(static_cast<std::size_t>(layers) * columns, 0);
    ChunkHalo halo;
    if (!std::isnan(over)) halo.above.resize(columns);
    if (!std::isnan(under)) halo.below.resize(columns);
    // Each column's own blocks, kept for the sides of those of another level,
    // and with those under and over them for the shapes.
    std::vector<std::uint8_t> own(static_cast<std::size_t>(columns) * layers);
    std::vector<std::uint8_t> full(static_cast<std::size_t>(columns) * (layers + 2));
    bool any = false;
    for (std::uint32_t j = 0; j < columns; ++j) {
        any = column_of(g.columns[j].vertex_centroid()) || any;
        std::copy(blocks.begin(), blocks.end(), &full[static_cast<std::size_t>(j) * (layers + 2)]);
        for (std::uint32_t l = 0; l < layers; ++l) {
            cells.cells[static_cast<std::size_t>(l) * columns + j] = blocks[l + 1];
            own[static_cast<std::size_t>(j) * layers + l] = blocks[l + 1];
        }
        if (!halo.below.empty()) halo.below[j] = blocks[0];
        if (!halo.above.empty()) halo.above[j] = blocks[layers + 1];
    }
    if (!any) {
        ChunkMesh empty;
        empty.key = key;
        empty.origin = g.origin;
        return empty;
    }

    // Next to a chunk of another level, its cells as that level has them,
    // as its chunk is made: their middles, size, detail, weather time and
    // heaps. Nullopt where no chunk is drawn.
    std::map<int, Heaps> level_heaps;
    std::map<ChunkCell, std::uint8_t> level_blocks;
    const auto block_drawn = [&](const Vec3& dir, double r) -> std::optional<std::uint8_t> {
        const std::optional<DeepCellId> id = ball.locate(dir * r);
        if (!id) return std::nullopt;
        const std::optional<int> level = drawn_level(*id);
        if (!level) return std::nullopt;
        const ChunkCell cell = ball.cell_of(*id, *level);
        if (finest != nullptr) *finest = std::min(*finest, *level);
        if (const auto found = level_blocks.find(cell); found != level_blocks.end()) return found->second;
        const auto [first, end] = ball.cell_shells(cell);
        const double inner = ball.boundary(first);
        const double outer = ball.boundary(end);
        const double their_m = outer - inner;
        const double their_time = DeepClouds::weather_time(weather_days, *level);
        auto heaps_there = level_heaps.find(*level);
        if (heaps_there == level_heaps.end()) {
            heaps_there = level_heaps
                              .emplace(*level, shape.heaps_near(map, cone.axis,
                                                                cone.angle * sea_radius_m +
                                                                    4.0 * std::max(cell_m, their_m),
                                                                sea_radius_m, their_time, their_m))
                              .first;
        }
        const Vec3 at = cell_direction(ball, cell);
        const std::array<Vec3, 1> middle{at * (0.5 * (inner + outer))};
        std::array<SkyCell, 1> there{};
        shape.cells(map, at, sea_radius_m, their_time, detail_of(*level), heaps_there->second, their_m, middle,
                    there);
        return level_blocks[cell] = block_of(there[0]);
    };

    // The shapes, from the blocks at the corners, made only at the layers
    // of the cells that may be shaped: those of each corner at once.
    const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.triangle_depth());
    const auto column_at = [&](std::uint32_t j) {
        return std::span<const std::uint8_t>(&full[static_cast<std::size_t>(j) * (layers + 2)], layers + 2);
    };
    constexpr std::uint8_t kUnknown = 0xFF;
    const auto middle_of = [&](std::uint32_t l) { return 0.5 * (g.radii[l] + g.radii[l + 1]); };
    // The blocks at some layers of a column through `dir`, into `out`
    // (layers + 2, as a column's).
    const auto blocks_at = [&](const Vec3& dir, std::span<const std::uint32_t> wanted, std::uint8_t* out) {
        std::vector<Vec3> at(wanted.size());
        std::vector<SkyCell> there(wanted.size());
        for (std::size_t w = 0; w < wanted.size(); ++w) at[w] = dir * middle_of(wanted[w]);
        shape.cells(map, dir, sea_radius_m, time, detail, heaps, cell_m, at, there);
        for (std::size_t w = 0; w < wanted.size(); ++w) out[wanted[w] + 1] = block_of(there[w]);
    };
    std::vector<std::vector<std::uint8_t>> corner_blocks(topology.corner_count);
    std::vector<Vec3> corner_dirs(topology.corner_count);
    std::vector<std::vector<std::uint32_t>> corner_needs(topology.corner_count);
    for (std::uint32_t j = 0; j < columns; ++j) {
        const std::span<const std::uint8_t> column = column_at(j);
        const SphericalTri& t = g.columns[j];
        const std::array<Vec3, 3> at{t.a, t.b, t.c};
        for (std::uint32_t l = 0; l < layers; ++l) {
            if (!may_be_shaped(column, l)) continue;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t c = topology.corners[j][k];
                corner_dirs[c] = at[k];
                corner_needs[c].push_back(l);
            }
        }
    }
    for (std::uint32_t c = 0; c < topology.corner_count; ++c) {
        std::vector<std::uint32_t>& needs = corner_needs[c];
        if (needs.empty()) continue;
        std::sort(needs.begin(), needs.end());
        needs.erase(std::unique(needs.begin(), needs.end()), needs.end());
        corner_blocks[c].assign(layers + 2, kUnknown);
        blocks_at(corner_dirs[c], needs, corner_blocks[c].data());
    }
    // A corner's blocks, with layer l made if it is not yet.
    const auto corner_column = [&](std::uint32_t c, const Vec3& dir, std::uint32_t l) {
        if (corner_blocks[c].empty()) corner_blocks[c].assign(layers + 2, kUnknown);
        if (corner_blocks[c][l + 1] == kUnknown) blocks_at(dir, std::span<const std::uint32_t>(&l, 1), corner_blocks[c].data());
        return std::span<const std::uint8_t>(corner_blocks[c]);
    };
    for (std::uint32_t j = 0; j < columns; ++j) {
        const std::span<const std::uint8_t> column = column_at(j);
        for (std::uint32_t l = 0; l < layers; ++l) {
            if (!may_be_shaped(column, l)) continue;
            std::array<std::span<const std::uint8_t>, 3> corners;
            for (std::size_t k = 0; k < 3; ++k) corners[k] = corner_blocks[topology.corners[j][k]];
            const CellShape cell_shape = cloud_shape(column, l, corners);
            if (cell_shape == CellShape::Normal) continue;
            if (cells.shapes.empty()) cells.shapes.assign(cells.cells.size(), CellShape::Normal);
            cells.shapes[static_cast<std::size_t>(l) * columns + j] = cell_shape;
        }
    }

    halo.sides.resize(topology.borders.size() * layers);
    halo.across.reserve(topology.borders.size());
    std::vector<CellShape> side_shapes(halo.sides.size(), CellShape::Normal);
    bool any_side_shape = false;
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        const auto [j, e] = topology.borders[i];
        const ChunkCell across = cell_across(ball, g, j, e);
        halo.across.push_back(across);
        std::uint8_t* side = &halo.sides[i * layers];
        const std::optional<int> level = drawn_level ? drawn_level(ball.first_cell(across)) : std::nullopt;
        if (!level || *level == int{key.level}) {
            column_of(cell_direction(ball, across));
            std::copy_n(&blocks[1], layers, side);
            // Its shapes, as its own chunk makes them: the corners it shares
            // with this column are this column's.
            const std::vector<std::uint8_t> there = blocks;
            std::optional<std::array<Vec3, 3>> at;
            std::array<std::optional<std::size_t>, 3> shared;  // the corner of this column it is
            std::vector<std::uint8_t> third(layers + 2, kUnknown);  // the corner it does not share
            for (std::uint32_t l = 0; l < layers; ++l) {
                if (!may_be_shaped(there, l)) continue;
                if (!at) {
                    const SphericalTri t = ball.triangle(ball.first_cell(across));
                    const SphericalTri& mine = g.columns[j];
                    const std::array<Vec3, 3> ours{mine.a, mine.b, mine.c};
                    at = std::array<Vec3, 3>{t.a, t.b, t.c};
                    for (std::size_t k = 0; k < 3; ++k) {
                        for (std::size_t m = 0; m < 3; ++m) {
                            if (((*at)[k] - ours[m]).length() < 1e-12) shared[k] = m;
                        }
                    }
                }
                std::array<std::span<const std::uint8_t>, 3> corners;
                for (std::size_t k = 0; k < 3; ++k) {
                    if (shared[k]) {
                        const SphericalTri& mine = g.columns[j];
                        const std::array<Vec3, 3> ours{mine.a, mine.b, mine.c};
                        corners[k] = corner_column(topology.corners[j][*shared[k]], ours[*shared[k]], l);
                    } else {
                        if (third[l + 1] == kUnknown) blocks_at((*at)[k], std::span<const std::uint32_t>(&l, 1), third.data());
                        corners[k] = third;
                    }
                }
                const CellShape across_shape = cloud_shape(there, l, corners);
                side_shapes[i * layers + l] = across_shape;
                any_side_shape = any_side_shape || across_shape != CellShape::Normal;
            }
            continue;
        }
        // Of another level: its cells and these are not alike, and a face
        // between two clouds would stand within one, seen through it; but
        // where its cells are air, the step between them is a crack in the
        // cloud, but for a face (only those towards the eye are drawn). So
        // each of these cells that is cloud has one where any of the cells
        // across is air, as points just across the edge find them: in each
        // of the finer cells along it and up it, two levels finer. Where a
        // cell across is cloud but in part, the face stands within that
        // cloud: a little more opaque there, not a crack.
        const std::uint8_t* mine = &own[static_cast<std::size_t>(j) * layers];
        std::copy_n(mine, layers, side);
        const SphericalTri& tri = g.columns[j];
        const Vec3 there = cell_direction(ball, across);
        // The column's corners on the edge: all but the one farthest from
        // the cell across.
        std::array<Vec3, 3> corners{tri.a, tri.b, tri.c};
        std::sort(corners.begin(), corners.end(),
                  [&](const Vec3& p, const Vec3& q) { return (p - there).length() < (q - there).length(); });
        const Vec3 mid_edge = 0.5 * (corners[0] + corners[1]);
        const Vec3 inward = 0.05 * (there - mid_edge);
        std::array<Vec3, 4> probes;
        for (std::size_t k = 0; k < probes.size(); ++k) {
            const double along = (static_cast<double>(k) + 0.5) / static_cast<double>(probes.size());
            probes[k] = (corners[0] + along * (corners[1] - corners[0]) + inward).normalized();
        }
        // A coarser cell across holds all of the edge of each of these: one
        // point finds it.
        const bool coarser = *level > int{key.level};
        const std::span<const Vec3> points_across = coarser ? std::span<const Vec3>(&probes[1], 1) : probes;
        static constexpr std::array<double, 4> kUp{0.125, 0.375, 0.625, 0.875};
        static constexpr std::array<double, 1> kMiddle{0.5};
        const std::span<const double> heights = coarser ? std::span<const double>(kMiddle) : kUp;
        bool cloud_across = false;
        for (std::uint32_t l = 0; l < layers; ++l) {
            if (mine[l] == 0) continue;
            bool air = false;
            bool cloud = false;
            for (const double up : heights) {
                const double r = g.radii[l] + up * (g.radii[l + 1] - g.radii[l]);
                for (const Vec3& probe : points_across) {
                    const std::optional<std::uint8_t> block = block_drawn(probe, r);
                    air = air || block == std::uint8_t{0};
                    cloud = cloud || (block && *block != 0);
                }
            }
            if (air) side[l] = 0;
            cloud_across = cloud_across || cloud;
        }
        // Where the cloud goes on across, over or under, its faces on the
        // edge are a step between the levels' clouds: lit as their tops.
        if (cloud_across) {
            if (halo.steps.empty()) halo.steps.resize(halo.sides.size());
            std::fill_n(&halo.steps[i * layers], layers, std::uint8_t{1});
        }
    }
    // The rests across are air, as are all of a cloud's.
    if (any_side_shape) {
        halo.side_shapes = std::move(side_shapes);
        halo.side_rests.assign(halo.sides.size(), 0);
    }
    return build_chunk_mesh(g, cells, halo, sky_kinds(), ChunkMeshOptions{.skirt_cells = 0});
}

ChunkMesh far_chunk_mesh(const DeepBall& ball, const ChunkKey& key, const CloudShape& shape,
                         const clouds::CloudField::Frame& frame, double sea_radius_m, double weather_days,
                         const WeatherMap* drawn, const OtherLevel& other_level) {
    ChunkGeometry g = ball.geometry(key);
    const double cell_m = g.radii[1] - g.radii[0];
    // One layer, of the far clouds' heights.
    g.radii = {sea_radius_m + DeepClouds::kFarBaseM, sea_radius_m + DeepClouds::kFarTopM};
    g.end_shell = g.first_shell + g.cell_shells;
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const auto block_at = [&](const Vec3& dir) -> std::uint8_t {
        if (drawn != nullptr && drawn->covers(dir)) return 0;
        return far_block(shape, frame, dir, sea_radius_m, weather_days, cell_m);
    };

    ChunkCells cells;
    cells.key = key;
    cells.cells.resize(columns);
    bool any = false;
    for (std::uint32_t j = 0; j < columns; ++j) {
        cells.cells[j] = block_at(g.columns[j].vertex_centroid());
        any = any || cells.cells[j] != 0;
    }
    if (!any) {
        ChunkMesh empty;
        empty.key = key;
        empty.origin = g.origin;
        return empty;
    }
    ChunkHalo halo;
    halo.above.assign(columns, 0);
    halo.below.assign(columns, 0);
    const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.triangle_depth());
    halo.sides.resize(topology.borders.size());
    halo.across.reserve(topology.borders.size());
    for (std::size_t i = 0; i < topology.borders.size(); ++i) {
        const auto [j, e] = topology.borders[i];
        const ChunkCell across = cell_across(ball, g, j, e);
        halo.across.push_back(across);
        // As its own next to another level: no face.
        halo.sides[i] = other_level && other_level(across.key) ? cells.cells[j]
                                                               : block_at(cell_direction(ball, across));
    }
    return build_chunk_mesh(g, cells, halo, sky_kinds(), ChunkMeshOptions{.skirt_cells = 0});
}

// ---------------------------------------------------------------- DeepClouds

DeepClouds::DeepClouds(std::shared_ptr<const clouds::CloudField> clouds, std::uint64_t seed,
                       const DeepBall& world_ball, double sea_radius_m, const DeepCloudsOptions& options)
    : clouds_(std::move(clouds)),
      shape_(std::make_shared<const CloudShape>(clouds_, seed, options.falling, options.heaps)),
      ball_(DeepBallConfig{.radius = world_ball.radius(),
                           .depth = std::max(0, world_ball.depth() - 2 * kCloudLevel)}),
      sea_radius_m_(sea_radius_m),
      options_(options) {
    // Chunks that hold no weather: under the sea level, over the highest
    // clouds, or off the map being made.
    const double ceiling = shape_->ceiling_m() + CloudShape::kCondensingM;
    selection_ = std::make_unique<ChunkSelection>(ball_, [this, ceiling](const ChunkBounds& b) {
        if (far_only_ || b.r_outer <= sea_radius_m_ || b.r_inner >= sea_radius_m_ + ceiling) return ChunkFill::Uniform;
        if (building_map_) {
            const Cone cone = cone_of(b.tri);
            const double off = std::acos(std::clamp(dot(cone.axis, building_map_->centre()), -1.0, 1.0));
            if (off - cone.angle > building_map_->reach()) return ChunkFill::Uniform;
        }
        return ChunkFill::Mixed;
    });
    // The far clouds: the chunks around their middle, but those wholly on
    // the map while its cells are drawn.
    const double far_middle = sea_radius_m_ + 0.5 * (kFarBaseM + kFarTopM);
    far_selection_ = std::make_unique<ChunkSelection>(ball_, [this, far_middle](const ChunkBounds& b) {
        if (b.r_inner > far_middle || b.r_outer <= far_middle) return ChunkFill::Uniform;
        if (!far_only_ && building_map_) {
            const Cone cone = cone_of(b.tri);
            const double off = std::acos(std::clamp(dot(cone.axis, building_map_->centre()), -1.0, 1.0));
            if (off + cone.angle < building_map_->reach()) return ChunkFill::Uniform;
        }
        return ChunkFill::Mixed;
    });
    if (options_.in_background) {
        builder_ = std::make_unique<LatestOnly<Ask, Sky>>([this](const Ask& ask) { return make(ask); });
    }
}

DeepClouds::~DeepClouds() = default;

double DeepClouds::map_pixels_share(double height_m) {
    const double t = std::clamp(std::log(std::max(height_m, kNearPixelsM) / kNearPixelsM) /
                                    std::log(kFarOnlyM / kNearPixelsM),
                                0.0, 1.0);
    return 1.0 + t * (kFarPixelsShare - 1.0);
}

double DeepClouds::weather_time(double weather_days, int level) {
    const double step = std::ldexp(kStepDays, std::max(0, level));
    return std::floor(weather_days / step) * step;
}

void DeepClouds::renew_map(const Ask& ask) {
    const Vec3 dir = ask.eye.normalized();
    if (!building_map_ ||
        std::acos(std::clamp(dot(dir, building_map_->centre()), -1.0, 1.0)) * sea_radius_m_ > kMapMoveM ||
        std::abs(ask.t_days - building_map_->t_days()) > kMapAgeDays ||
        std::abs(ask.weather_days - building_map_->weather_days()) > kMapAgeDays) {
        building_map_ = std::make_shared<const WeatherMap>(*clouds_, dir, sea_radius_m_, ask.t_days, ask.weather_days,
                                                           options_.daylight ? &*options_.daylight : nullptr);
        far_frame_ = std::make_shared<const clouds::CloudField::Frame>(clouds_->frame(ask.t_days, ask.weather_days));
    }
}

void DeepClouds::pick_chunks(const Ask& ask) {
    // Which chunks lie next to others of another level changes with them;
    // and all change as the map's cells come and go.
    const double height_m = ask.eye.length() - sea_radius_m_;
    const bool far_only = height_m > kFarOnlyM;
    if (far_only != far_only_) {
        far_only_ = far_only;
        made_.clear();
        far_made_.clear();
    }
    const ChunkChanges changes = selection_->update(
        ask.eye,
        LodSettings{.pixels_per_radian = ask.pixels_per_radian, .pixels = ask.pixels * map_pixels_share(height_m)});
    if (!changes.added.empty() || !changes.removed.empty()) made_.clear();
    // The far ones all around, the horizon hiding what is behind it.
    const std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    View around(ask.eye, identity, sea_radius_m_ - kHidingDepthM);
    around.sides = {};  // every point inside each
    const ChunkChanges far_changes = far_selection_->update(
        ask.eye,
        LodSettings{.pixels_per_radian = ask.pixels_per_radian, .pixels = ask.pixels * kFarPixelsShare},
        &around);
    if (!far_changes.added.empty() || !far_changes.removed.empty()) far_made_.clear();
}

DeepClouds::MadeChunks DeepClouds::keep_made(const std::vector<ChunkKey>& picked, bool far, double weather_days,
                                             const MadeChunks& before, std::vector<Job>& to_make) const {
    const WeatherMap& map = *building_map_;
    const auto time = [&](int level) { return far ? map.weather_days() : weather_time(weather_days, level); };
    MadeChunks now;
    now.reserve(picked.size());
    for (const ChunkKey& key : picked) {
        const auto found = before.find(key);
        if (found != before.end() && found->second.map == &map &&
            found->second.weather_days == time(found->second.time_level)) {
            now.emplace(key, found->second);
        } else {
            now.emplace(key, Made{key.level, time(key.level), &map, nullptr});
            to_make.push_back({key, far});
        }
    }
    return now;
}

std::vector<DeepClouds::Meshed> DeepClouds::mesh_chunks(const std::vector<Job>& to_make, double weather_days) const {
    const WeatherMap& map = *building_map_;
    const WeatherMap* drawn = far_only_ ? nullptr : &map;
    const Levels levels(ball_, selection_->chunks());
    const DrawnLevel drawn_level = [&](const DeepCellId& id) { return levels.drawn(id); };
    const Levels far_levels(ball_, far_selection_->chunks());
    const OtherLevel far_other_level = [&](const ChunkKey& key) { return far_levels.other(key); };
    std::vector<Meshed> out(to_make.size());
    share_out(to_make.size(), [&](std::size_t i) {
        const auto& [key, far] = to_make[i];
        out[i].mesh = far ? far_chunk_mesh(ball_, key, *shape_, *far_frame_, sea_radius_m_, map.weather_days(), drawn,
                                           far_other_level)
                          : sky_chunk_mesh(ball_, key, *shape_, map, sea_radius_m_, weather_days, drawn_level,
                                           &out[i].finest);
    });
    return out;
}

void DeepClouds::share_out(std::size_t count, const std::function<void(std::size_t)>& make) const {
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i = next++; i < count; i = next++) make(i);
    };
    if (options_.pool != nullptr) {
        // This thread makes them, and the pool's help it when they have
        // nothing more urgent: the sky is made however busy they are, and
        // never takes them from the chunks of the world.
        const WorkPool::Id helping = options_.pool->add(options_.priority, [&] {
            const std::size_t i = next++;
            if (i >= count) return false;
            make(i);
            return true;
        });
        work();
        options_.pool->remove(helping);  // once those it is making are made
        return;
    }
    const std::size_t threads = options_.threads > 0
                                    ? options_.threads
                                    : std::max<std::size_t>(1, std::thread::hardware_concurrency() - 1);
    std::vector<std::jthread> helpers;
    for (std::size_t t = 1; t < std::min(threads, count); ++t) {
        helpers.emplace_back([&] {
#ifdef __linux__
            // Behind the frames, as the chunks' workers (a thread's own
            // nice value on Linux).
            (void)setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
#endif
            work();
        });
    }
    work();
}

DeepClouds::Sky DeepClouds::make(const Ask& ask) {
    const auto started = std::chrono::steady_clock::now();
    renew_map(ask);
    pick_chunks(ask);
    const std::vector<ChunkKey>& keys = selection_->chunks();
    const std::vector<ChunkKey>& far_keys = far_selection_->chunks();

    Sky sky;
    sky.map = building_map_;
    sky.weather_days = ask.weather_days;
    sky.eye = ask.eye;
    sky.chunks = keys.size() + far_keys.size();
    sky.heaps = std::make_shared<const Heaps>(shape_->heaps_near(
        *building_map_, ask.eye.normalized(), kSunReachM, sea_radius_m_, weather_time(ask.weather_days, 0)));

    std::vector<Job> to_make;
    MadeChunks made = keep_made(keys, false, ask.weather_days, made_, to_make);
    MadeChunks far_made = keep_made(far_keys, true, ask.weather_days, far_made_, to_make);
    std::vector<Meshed> meshed = mesh_chunks(to_make, ask.weather_days);
    for (std::size_t i = 0; i < to_make.size(); ++i) {
        const auto& [key, far] = to_make[i];
        Made& m = (far ? far_made : made)[key];
        if (!far && meshed[i].finest < m.time_level) {
            m.time_level = meshed[i].finest;
            m.weather_days = weather_time(ask.weather_days, m.time_level);
        }
        if (!meshed[i].mesh.empty()) m.mesh = std::make_shared<const ChunkMesh>(std::move(meshed[i].mesh));
    }
    sky.made = to_make.size();
    for (const ChunkKey& key : keys) {
        if (const auto& mesh = made[key].mesh) sky.meshes.push_back(mesh);
    }
    for (const ChunkKey& key : far_keys) {
        if (const auto& mesh = far_made[key].mesh) sky.meshes.push_back(mesh);
    }
    far_made_ = std::move(far_made);
    made_ = std::move(made);
    sky.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return sky;
}

void DeepClouds::update(const Vec3& eye, double pixels_per_radian, double t_days, double weather_days, bool force) {
    if (making() && !force) return;
    if (!force && last_) {
        const bool moved = (eye - last_->eye).length() > kMoveM;
        const bool later = std::abs(weather_days - last_->weather_days) >= kStepDays ||
                           std::abs(t_days - last_->t_days) >= kMapAgeDays;
        const bool resized = std::abs(pixels_per_radian / last_->pixels_per_radian - 1.0) > 0.1 ||
                             options_.pixels != last_->pixels;
        if (!moved && !later && !resized) return;
    }
    const Ask ask{eye, pixels_per_radian, t_days, weather_days, options_.pixels};
    last_ = ask;
    ++asked_;
    if (builder_) {
        builder_->ask(asked_, ask);
    } else {
        ready_ = make(ask);
        ready_->number = asked_;
    }
}

std::optional<DeepClouds::Sky> DeepClouds::take() {
    std::optional<Sky> out;
    if (builder_) {
        if (auto done = builder_->take(taken_)) {
            out = std::move(done->result);
            out->number = done->number;
        }
    } else if (ready_) {
        out = std::move(ready_);
        ready_.reset();
    }
    if (!out) return out;
    taken_ = out->number;
    map_ = out->map;
    heaps_ = out->heaps;
    weather_days_ = out->weather_days;
    return out;
}

WeatherPoint DeepClouds::weather_at(const Vec3& point) const { return map_ ? map_->at(point) : WeatherPoint{}; }

SkyColumn DeepClouds::column_at(const Vec3& point) const {
    if (!map_) return {};
    return shape_->column(*map_, point.normalized(), sea_radius_m_, weather_time(weather_days_, 0), CloudShape::kOctaves,
                          heaps_.get());
}

std::uint8_t DeepClouds::contents_at(const Vec3& point) const {
    return column_at(point).at(point.length() - sea_radius_m_);
}

double DeepClouds::cloud_around(const Vec3& point) const {
    if (!map_) return 0.0;
    const std::optional<DeepCellId> id = ball_.locate(point);
    if (!id) return 0.0;
    const double time = weather_time(weather_days_, 0);
    const ChunkCell cell = ball_.cell_of(*id, 0);
    const DeepCellId first = ball_.first_cell(cell);
    if (around_cell_ && around_cell_->first == first && around_cell_->second == time) return around_;
    around_cell_ = {first, time};
    // Each cell as sky_chunk_mesh() makes it: the weather at its middle,
    // with the heaps around seen in its cells.
    const auto [inner_shell, end_shell] = ball_.cell_shells(cell);
    const double cell_m = ball_.boundary(end_shell) - ball_.boundary(inner_shell);
    const Heaps heaps =
        shape_->heaps_near(*map_, cell_direction(ball_, cell), 8.0 * cell_m, sea_radius_m_, time, cell_m);
    const auto cloud = [&](const ChunkCell& c) {
        const auto [first_shell, end] = ball_.cell_shells(c);
        const double inner = ball_.boundary(first_shell);
        const double outer = ball_.boundary(end);
        const Vec3 dir = cell_direction(ball_, c);
        const std::array<Vec3, 1> middle{dir * (0.5 * (inner + outer))};
        std::array<SkyCell, 1> out{};
        shape_->cells(*map_, dir, sea_radius_m_, time, detail_of(0), heaps, outer - inner, middle, out);
        return block_of(out[0]) != 0;
    };
    if (cloud(cell)) return around_ = 1.0;
    // The cells next to it, weighing 2, and those next to them, 1.
    std::map<ChunkCell, double> weights;
    const std::vector<ChunkCell> next = neighbour_cells(ball_, cell);
    for (const ChunkCell& n : next) {
        for (const ChunkCell& m : neighbour_cells(ball_, n)) {
            if (m != cell) weights.try_emplace(m, 1.0);
        }
    }
    for (const ChunkCell& n : next) weights[n] = 2.0;
    double sum = 0.0, all = 0.0;
    for (const auto& [c, w] : weights) {
        all += w;
        if (cloud(c)) sum += w;
    }
    return around_ = all > 0.0 ? kNearShare * sum / all : 0.0;
}

double DeepClouds::sunlight(const Vec3& point, const Vec3& sun) const {
    if (!map_) return 1.0;
    const double ceiling = sea_radius_m_ + shape_->ceiling_m();
    const double time = weather_time(weather_days_, 0);
    double through = 1.0;
    for (double way = 0.5 * kSunStepM; way < kSunReachM; way += kSunStepM) {
        const Vec3 at = point + sun * way;
        const double r = at.length();
        if (r > ceiling) break;
        const Vec3 dir = at / r;
        if (heaps_ && !heaps_->holds(dir)) break;  // as far as the heaps around are known
        const std::uint8_t contents =
            shape_->column(*map_, dir, sea_radius_m_, time, CloudShape::kOctaves, heaps_.get()).at(r - sea_radius_m_);
        if (!is_cloud(contents)) continue;
        // Thin ice lets most of the light through; the others little.
        const auto genus = static_cast<clouds::CloudGenus>(contents - static_cast<std::uint8_t>(SkyContents::Cloud));
        const bool ice = genus == clouds::CloudGenus::Cirrus || genus == clouds::CloudGenus::Cirrocumulus ||
                         genus == clouds::CloudGenus::Cirrostratus;
        through *= std::exp(-kSunStepM / (ice ? 3000.0 : 150.0));
        if (through < 1e-3) break;
    }
    return kLeastSunlight + (1.0 - kLeastSunlight) * through;
}

}  // namespace sphorex::viewer
