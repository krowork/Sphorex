#include "sphorex/deep_mesh.hpp"

#include "detail.hpp"
#include "sphorex/grid.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace sphorex {

namespace {

using detail::require;

/// The cell of a level holding the point a little across the middle of an
/// edge of a triangle, at radius r.
ChunkCell across(const DeepBall& ball, const SphericalTri& tri, int edge, double r, int level) {
    const auto [u, v] = tri.edge(edge);
    const Vec3 middle = (u + v).normalized();
    const Vec3 centre = tri.vertex_centroid();
    // Half as far past the edge as the triangle's middle is inside it.
    const Vec3 point = (middle + (middle - centre) * 0.5).normalized() * r;
    const std::optional<DeepCellId> id = ball.locate(point);
    require(id.has_value(), "cell_across", "no cell across the edge");
    return ball.cell_of(*id, level);
}

using VertexKey = std::array<std::uint64_t, 3>;

VertexKey key_of(const Vec3& v) {
    return {std::bit_cast<std::uint64_t>(v.x), std::bit_cast<std::uint64_t>(v.y), std::bit_cast<std::uint64_t>(v.z)};
}

ChunkTopology make_topology(int column_depths) {
    // The same bisections on any triangle meet the same way: those of a base
    // triangle tell, by their shared corners (bit for bit, as midpoints are).
    const std::vector<SphericalTri> columns = subdivide(base_triangle(0), column_depths);
    std::map<std::pair<VertexKey, VertexKey>, std::pair<std::uint32_t, int>> open;
    ChunkTopology out;
    out.neighbours.assign(columns.size(), {-1, -1, -1});
    for (std::uint32_t j = 0; j < columns.size(); ++j) {
        for (int e = 0; e < 3; ++e) {
            const auto [u, v] = columns[j].edge(e);
            VertexKey a = key_of(u);
            VertexKey b = key_of(v);
            if (b < a) std::swap(a, b);
            const auto [it, added] = open.try_emplace({a, b}, j, e);
            if (added) continue;
            const auto [other, other_edge] = it->second;
            out.neighbours[j][static_cast<std::size_t>(e)] = static_cast<std::int32_t>(other);
            out.neighbours[other][static_cast<std::size_t>(other_edge)] = static_cast<std::int32_t>(j);
            open.erase(it);
        }
    }
    std::map<VertexKey, std::uint32_t> corner_of;
    out.corners.resize(columns.size());
    for (std::uint32_t j = 0; j < columns.size(); ++j) {
        const std::array<Vec3, 3> at{columns[j].a, columns[j].b, columns[j].c};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto [it, added] = corner_of.try_emplace(key_of(at[k]), out.corner_count);
            if (added) ++out.corner_count;
            out.corners[j][k] = it->second;
        }
    }
    for (std::uint32_t j = 0; j < columns.size(); ++j) {
        for (int e = 0; e < 3; ++e) {
            const std::int32_t n = out.neighbours[j][static_cast<std::size_t>(e)];
            if (n < 0) {
                out.borders.emplace_back(j, static_cast<std::uint8_t>(e));
            } else if (static_cast<std::uint32_t>(n) > j) {
                out.inner.emplace_back(j, static_cast<std::uint8_t>(e), static_cast<std::uint32_t>(n));
            }
        }
    }
    return out;
}

/// A face between a cell of the chunk and another.
struct Face {
    std::uint8_t contents;  ///< the stronger cell's, which it carries
    bool forward;           ///< it faces from the chunk's cell to the other
};

/// Adds the faces to a mesh.
class FaceWriter {
public:
    /// `up` and `ahead` (unit, at right angles): the chunk's up and the way
    /// a family of its walls face, about, around which they are grouped.
    FaceWriter(ChunkMesh& mesh, const ContentKinds& kinds, const Vec3& up, const Vec3& ahead)
        : mesh_(mesh), kinds_(kinds), ahead_(ahead), side_(cross(up, ahead)) {}

    /// The face between a cell of the chunk (`ours`) and another, if there is
    /// one and this chunk makes it.
    [[nodiscard]] std::optional<Face> between(std::uint8_t ours, std::uint8_t other, bool border) const {
        if (ours == other) return std::nullopt;
        const ContentKind a = kinds_[ours];
        const ContentKind b = kinds_[other];
        // Nothing shows between two empty cells, nor two cutout or two opaque ones.
        if (a == b && a != ContentKind::Translucent) return std::nullopt;
        if (a > b || (a == b && ours > other)) return Face{ours, true};
        // Within the chunk the other is its own too; across its edge, only
        // an opaque face is made from both sides.
        if (!border || is_solid(b)) return Face{other, false};
        return std::nullopt;
    }

    /// The triangle of a column at boundary `layer` (radius r), facing up or
    /// down, its corners shared with the others there facing the same way.
    /// Those over the cells go into the list as they come, those under
    /// them after them all (end_caps()).
    void cap(const SphericalTri& t, std::uint32_t layer, double r, bool up, std::uint8_t contents) {
        const std::uint32_t a = corner(t.a, layer, r, up, contents);
        const std::uint32_t b = corner(t.b, layer, r, up, contents);
        const std::uint32_t c = corner(t.c, layer, r, up, contents);
        const bool translucent = kinds_[contents] == ContentKind::Translucent;
        std::vector<std::uint32_t>& list = up ? list_of(contents) : under_[translucent ? 1 : 0];
        // The corners run counter-clockwise from outside.
        list.insert(list.end(), {a, up ? b : c, up ? c : b});
        // How much its plane leans from the sphere at its corners (the same
        // at each: they are as far from its middle).
        const Vec3 plane = cross(t.b - t.a, t.c - t.a).normalized();
        ChunkMesh::Caps& caps = translucent ? mesh_.translucent_caps : mesh_.opaque_caps;
        caps.tilt = std::max(caps.tilt, cross(plane, t.a.normalized()).length());
    }
    /// Puts the caps under the cells after those over them, and counts both.
    void end_caps() {
        for (const bool translucent : {false, true}) {
            std::vector<std::uint32_t>& list = translucent ? mesh_.translucent : mesh_.opaque;
            ChunkMesh::Caps& caps = translucent ? mesh_.translucent_caps : mesh_.opaque_caps;
            std::vector<std::uint32_t>& under = under_[translucent ? 1 : 0];
            caps.over = list.size();
            caps.under = under.size();
            list.insert(list.end(), under.begin(), under.end());
            under.clear();
        }
    }

    /// A wall through 4 points, facing `towards` (unit).
    void wall(const std::array<Vec3, 4>& points, const Vec3& towards, std::uint8_t contents) {
        wall(points, 4, towards, contents, {towards, towards, towards, towards});
    }
    /// A flat face through the first n (3 or 4) points, in order around it,
    /// facing `towards` (unit): a part of a wall, or a slope. Among the walls.
    void polygon(const std::array<Vec3, 4>& points, std::size_t n, const Vec3& towards, std::uint8_t contents) {
        wall(points, n, towards, contents, {towards, towards, towards, towards});
    }
    /// A skirt's wall through the first n (3 or 4) points, lit and coloured
    /// as the top of the ground over it, at each of them as high as `tops`
    /// (radii): its normals straight up, as long as ChunkVertex says.
    void skirt(const std::array<Vec3, 4>& points, std::size_t n, const Vec3& towards, std::uint8_t contents,
               const std::array<double, 4>& tops, double cell) {
        std::array<Vec3, 4> normals{};
        for (std::size_t i = 0; i < n; ++i) {
            const double r = points[i].length();
            normals[i] = points[i] / r / (1.0 + std::max(0.0, std::round((tops[i] - r) / cell)));
        }
        wall(points, n, towards, contents, normals);
    }
    /// A step's wall, lit as a top: its normals straight up, of unit length.
    void step(const std::array<Vec3, 4>& points, const Vec3& towards, std::uint8_t contents) {
        wall(points, 4, towards, contents,
             {points[0].normalized(), points[1].normalized(), points[2].normalized(), points[3].normalized()});
    }

    /// Puts the opaque walls after the caps, group by group, and tells of
    /// each where its walls face.
    void end_walls() {
        for (std::size_t k = 0; k < ChunkMesh::kWallGroups; ++k) {
            ChunkMesh::WallGroup& group = mesh_.opaque_walls[k];
            group.count = static_cast<std::uint32_t>(wall_lists_[k].size());
            if (group.count == 0) continue;
            Vec3 sum;
            for (const Vec3& t : wall_facings_[k]) sum = sum + t;
            const Vec3 axis_of = sum.length_squared() > 0.0 ? sum.normalized() : wall_facings_[k].front();
            group.axis = {static_cast<float>(axis_of.x), static_cast<float>(axis_of.y), static_cast<float>(axis_of.z)};
            // From the axis as it is kept.
            const Vec3 axis{group.axis[0], group.axis[1], group.axis[2]};
            double spread = 0.0;
            for (const Vec3& t : wall_facings_[k]) {
                spread = std::max(spread, std::atan2(cross(axis, t).length(), dot(axis, t)));
            }
            group.cos_spread = static_cast<float>(std::cos(spread));
            group.sin_spread = static_cast<float>(std::sin(spread));
            mesh_.opaque.insert(mesh_.opaque.end(), wall_lists_[k].begin(), wall_lists_[k].end());
            wall_lists_[k].clear();
            wall_facings_[k].clear();
        }
    }

private:
    void wall(const std::array<Vec3, 4>& points, std::size_t n, const Vec3& towards, std::uint8_t contents,
              const std::array<Vec3, 4>& normals) {
        // A corner the same to the bit as one of another wall's (the next
        // along the edge, or over or under it) is that one: the GPU shades
        // it once.
        std::array<std::uint32_t, 4> at{};
        for (std::size_t i = 0; i < n; ++i) {
            const ChunkVertex v{position(points[i]), ChunkVertex::pack(normals[i], contents)};
            const auto [it, added] =
                wall_corners_.try_emplace(v, static_cast<std::uint32_t>(mesh_.vertices.size()));
            if (added) mesh_.vertices.push_back(v);
            at[i] = it->second;
        }
        // Counter-clockwise as seen from the front.
        const bool flip = dot(cross(points[1] - points[0], points[2] - points[0]), towards) < 0.0;
        std::vector<std::uint32_t>* list = &list_of(contents);
        if (is_solid(kinds_[contents])) {
            // In the group of an eighth of the turn around the up nearest to
            // its facing, from `ahead_`.
            const double turn = std::atan2(dot(towards, side_), dot(towards, ahead_));
            constexpr auto groups = static_cast<long>(ChunkMesh::kWallGroups);
            const long nearest = std::lround(turn / (2.0 * std::numbers::pi / static_cast<double>(groups)));
            const auto k = static_cast<std::size_t>((nearest + groups) % groups);
            list = &wall_lists_[k];
            wall_facings_[k].push_back(towards);
        }
        for (std::size_t k = 1; k + 1 < n; ++k) {
            list->insert(list->end(), {at[0], at[flip ? k + 1 : k], at[flip ? k : k + 1]});
        }
    }

    struct VertexHash {
        std::size_t operator()(const ChunkVertex& v) const noexcept {
            std::uint64_t h = v.packed;
            for (const float f : v.position) {
                h = (h ^ std::bit_cast<std::uint32_t>(f)) * 0x9E3779B97F4A7C15ull;
                h ^= h >> 29;
            }
            return static_cast<std::size_t>(h);
        }
    };
    struct VertexSame {
        bool operator()(const ChunkVertex& a, const ChunkVertex& b) const noexcept {
            // To the bit: -0 and 0 apart, as the GPU would have them.
            return a.packed == b.packed && std::bit_cast<std::array<std::uint32_t, 3>>(a.position) ==
                                               std::bit_cast<std::array<std::uint32_t, 3>>(b.position);
        }
    };

    struct CornerKey {
        VertexKey dir;
        std::uint32_t layer;
        std::uint16_t contents;
        bool up;
        bool operator==(const CornerKey&) const = default;
    };
    struct CornerHash {
        std::size_t operator()(const CornerKey& k) const noexcept {
            std::uint64_t h = k.dir[0] * 0x9E3779B97F4A7C15ull;
            h ^= (k.dir[1] + 0x632BE59BD9B4E019ull + (h << 6) + (h >> 2));
            h ^= (k.dir[2] + 0x85EBCA77C2B2AE63ull + (h << 6) + (h >> 2));
            h ^= (std::uint64_t{k.layer} << 17) ^ (std::uint64_t{k.contents} << 1) ^ (k.up ? 1u : 0u);
            return static_cast<std::size_t>(h * 0xFF51AFD7ED558CCDull);
        }
    };

    std::array<float, 3> position(const Vec3& p) const {
        const Vec3 local = p - mesh_.origin;
        return {static_cast<float>(local.x), static_cast<float>(local.y), static_cast<float>(local.z)};
    }

    std::uint32_t corner(const Vec3& dir, std::uint32_t layer, double r, bool up, std::uint8_t contents) {
        const auto [it, added] =
            corners_.try_emplace(CornerKey{key_of(dir), layer, contents, up}, static_cast<std::uint32_t>(0));
        if (added) {
            it->second = static_cast<std::uint32_t>(mesh_.vertices.size());
            mesh_.vertices.push_back({position(dir * r), ChunkVertex::pack(up ? dir : -dir, contents)});
        }
        return it->second;
    }

    std::vector<std::uint32_t>& list_of(std::uint8_t contents) {
        return kinds_[contents] == ContentKind::Translucent ? mesh_.translucent : mesh_.opaque;
    }

    ChunkMesh& mesh_;
    const ContentKinds& kinds_;
    std::unordered_map<CornerKey, std::uint32_t, CornerHash> corners_;
    std::unordered_map<ChunkVertex, std::uint32_t, VertexHash, VertexSame> wall_corners_;
    Vec3 ahead_, side_;
    std::array<std::vector<std::uint32_t>, ChunkMesh::kWallGroups> wall_lists_;
    std::array<std::vector<Vec3>, ChunkMesh::kWallGroups> wall_facings_;
    std::array<std::vector<std::uint32_t>, 2> under_;  ///< the caps under the cells: opaque, translucent
};

/// Unit normal of the plane through the origin and an edge, away from the
/// triangle (whose corners run counter-clockwise from outside).
Vec3 outward(const Vec3& u, const Vec3& v) { return -cross(u, v - u).normalized(); }

/// The wall on an edge (u, v) between radii ri and ro.
std::array<Vec3, 4> wall_points(const Vec3& u, const Vec3& v, double ri, double ro) {
    return {u * ri, v * ri, v * ro, u * ro};
}

/// A cell as the faces see it: its contents, its shape (Normal where the
/// rest would hold the same, or there is no cell to take it from) and what
/// its rest holds.
struct ShapedCell {
    std::uint8_t contents = 0;
    CellShape shape = CellShape::Normal;
    std::uint8_t rest = 0;

    [[nodiscard]] bool normal() const noexcept { return shape == CellShape::Normal; }
    /// What holds the whole of its top, and of its bottom.
    [[nodiscard]] std::uint8_t top() const noexcept { return is_top_shape(shape) ? rest : contents; }
    [[nodiscard]] std::uint8_t bottom() const noexcept { return is_bottom_shape(shape) ? rest : contents; }
};

/// What fills the rest of a wet shape under an empty cell.
struct WetRests {
    const ContentKinds& kinds;
    std::uint8_t water = 0;
};

ShapedCell make_shaped(std::uint8_t contents, CellShape shape, std::optional<std::uint8_t> rest_holds,
                       const WetRests& wet) {
    if (shape == CellShape::Normal || !rest_holds) return {contents};
    if (is_wet_shape(shape) && wet.kinds[*rest_holds] == ContentKind::Empty) rest_holds = wet.water;
    if (*rest_holds == contents) return {contents};
    return {contents, shape, *rest_holds};
}

/// A part of a cell holding one content: the room between two planes.
struct Piece {
    std::uint8_t contents = 0;
    CellHeights heights;
};

/// The parts of a cell: itself, or its shape and its rest.
std::pair<std::array<Piece, 2>, std::size_t> pieces(const ShapedCell& c) {
    if (c.normal()) return {{Piece{c.contents, {}}, Piece{}}, 1};
    return {{Piece{c.contents, cell_heights(c.shape)}, Piece{c.rest, cell_heights(*rest(c.shape))}}, 2};
}

/// What build_chunk_mesh() meshes, checked: a chunk's geometry, cells and
/// halo, and which of its layers are all one content.
struct MeshInput {
    const ChunkGeometry& g;
    const ChunkCells& cells;
    const ChunkHalo& halo;
    const ChunkTopology& topology;
    std::uint32_t columns;
    std::uint32_t layers;
    std::vector<bool> flat;    ///< per layer: all one content and Normal, so no faces within it
    std::vector<bool> shaped;  ///< per layer: a shape not Normal
    WetRests wet;
    std::span<const std::int32_t> sheltered;  ///< ChunkMeshOptions::sheltered

    /// The contents of a face looking up of the cell at a layer (-1: the one
    /// under the chunk) of a column, marked if it is sheltered.
    [[nodiscard]] std::uint8_t marked(std::uint8_t contents, std::int64_t layer, std::uint32_t column) const {
        const bool mark = !sheltered.empty() && layer < sheltered[column] && contents < kShelteredContents &&
                          is_solid(wet.kinds[contents]);
        return mark ? static_cast<std::uint8_t>(contents + kShelteredMark) : contents;
    }

    [[nodiscard]] std::uint8_t at(std::uint32_t layer, std::uint32_t column) const {
        return cells.at(layer * columns + column);
    }
    [[nodiscard]] const std::uint8_t* row(std::uint32_t layer) const {
        return cells.cells.data() + std::size_t{layer} * columns;
    }

    /// The cells over and under a column of the chunk.
    [[nodiscard]] CellFill over(std::uint32_t j) const {
        return {halo.above[j], halo.above_shapes.empty() ? CellShape::Normal : halo.above_shapes[j],
                halo.above_rests.empty() ? kRestAsBeside : halo.above_rests[j]};
    }
    [[nodiscard]] CellFill under(std::uint32_t j) const {
        return {halo.below[j], halo.below_shapes.empty() ? CellShape::Normal : halo.below_shapes[j],
                halo.below_rests.empty() ? kRestAsBeside : halo.below_rests[j]};
    }

    /// A cell of the chunk with its shape.
    [[nodiscard]] ShapedCell cell(std::uint32_t l, std::uint32_t j) const {
        const CellFill fill = cells.fill_at(l * columns + j);
        const CellShape shape = fill.shape;
        if (fill.own_rest()) return make_shaped(fill.contents, dry_shape(shape), fill.rest, wet);
        std::optional<std::uint8_t> rest_holds;
        if (is_top_shape(shape)) {
            if (l + 1 < layers) {
                rest_holds = cells.fill_at((l + 1) * columns + j).at_bottom();
            } else if (!halo.above.empty()) {
                rest_holds = over(j).at_bottom();
            }
        } else if (is_bottom_shape(shape)) {
            if (l > 0) {
                rest_holds = cells.fill_at((l - 1) * columns + j).at_top();
            } else if (!halo.below.empty()) {
                rest_holds = under(j).at_top();
            }
        }
        return make_shaped(at(l, j), shape, rest_holds, wet);
    }
    /// What holds the whole top of a cell of the chunk, and its bottom.
    [[nodiscard]] std::uint8_t top(std::uint32_t l, std::uint32_t j) const {
        return shaped[l] ? cell(l, j).top() : at(l, j);
    }
    [[nodiscard]] std::uint8_t bottom(std::uint32_t l, std::uint32_t j) const {
        return shaped[l] ? cell(l, j).bottom() : at(l, j);
    }
    /// What holds the bottom of the cell over a column (whose rest, under a
    /// bottom shape, holds the chunk's cell under it), and the top of the
    /// one under it.
    [[nodiscard]] std::uint8_t bottom_over(std::uint32_t j) const {
        const CellFill its = over(j);
        if (!is_bottom_shape(its.shape) || its.own_rest()) return its.at_bottom();
        return make_shaped(its.contents, its.shape, cells.fill_at((layers - 1) * columns + j).at_top(), wet).bottom();
    }
    [[nodiscard]] std::uint8_t top_under(std::uint32_t j) const {
        const CellFill its = under(j);
        if (!is_top_shape(its.shape) || its.own_rest()) return its.at_top();
        return make_shaped(its.contents, its.shape, cells.fill_at(j).at_bottom(), wet).top();
    }
    /// A cell across the chunk's edge (border i, layer l) with its shape.
    [[nodiscard]] ShapedCell side(std::size_t i, std::uint32_t l) const {
        const std::size_t k = i * layers + l;
        if (halo.side_shapes.empty()) return {halo.sides[k]};
        return make_shaped(halo.sides[k], halo.side_shapes[k], halo.side_rests[k], wet);
    }
};

/// Layers all of one content and Normal, which are most, and those with
/// shapes.
std::pair<std::vector<bool>, std::vector<bool>> flat_layers(const ChunkCells& cells, std::uint32_t columns,
                                                            std::uint32_t layers) {
    std::vector<bool> flat(layers, true);
    std::vector<bool> shaped(layers, false);
    if (cells.has_shapes()) {
        for (std::uint32_t l = 0; l < layers; ++l) {
            const CellShape* row = cells.shapes.data() + std::size_t{l} * columns;
            shaped[l] = std::any_of(row, row + columns, [](CellShape s) { return s != CellShape::Normal; });
            flat[l] = !shaped[l];
        }
    }
    if (cells.is_uniform()) return {flat, shaped};
    for (std::uint32_t l = 0; l < layers; ++l) {
        const std::uint8_t* row = cells.cells.data() + std::size_t{l} * columns;
        flat[l] = flat[l] && std::all_of(row, row + columns, [&](std::uint8_t c) { return c == row[0]; });
    }
    return {flat, shaped};
}

/// The contents that would be taken for marked ones (kShelteredMark), as they
/// are meshed: see Shelter at the top of the header.
struct Unmarked {
    std::array<std::uint8_t, 256> to{};

    explicit Unmarked(const ContentKinds& kinds) {
        for (std::size_t c = 0; c < to.size(); ++c) {
            to[c] = static_cast<std::uint8_t>(c);
            if (c < kShelteredMark) continue;
            to[c] = kShelteredMark - 1;
            for (std::size_t like = kShelteredMark; like-- > kShelteredContents;) {
                if (kinds[like] != kinds[c]) continue;
                to[c] = static_cast<std::uint8_t>(like);
                break;
            }
        }
    }
    [[nodiscard]] static bool needed(const std::vector<std::uint8_t>& contents) {
        return std::ranges::any_of(contents, [](std::uint8_t c) { return c >= kShelteredMark; });
    }
    void apply(std::vector<std::uint8_t>& contents) const {
        for (std::uint8_t& c : contents) c = to[c];
    }
};

bool any_shape(const std::vector<CellShape>& shapes) {
    return std::any_of(shapes.begin(), shapes.end(), [](CellShape s) { return s != CellShape::Normal; });
}

/// Is the chunk all one, and so around it, with nothing to show?
bool all_one(const ChunkCells& cells, const ChunkHalo& halo) {
    if (!cells.is_uniform() || any_shape(cells.shapes) || any_shape(halo.side_shapes) ||
        any_shape(halo.above_shapes) || any_shape(halo.below_shapes)) {
        return false;
    }
    const auto same = [&](const std::vector<std::uint8_t>& v) {
        return std::all_of(v.begin(), v.end(), [&](std::uint8_t c) { return c == cells.uniform; });
    };
    return same(halo.above) && same(halo.below) && same(halo.sides);
}

/// A wall's point a share s of the way along its edge (u, v) and h of the
/// way up from ri to ro: its corners exactly as wall_points() has them.
Vec3 wall_point(const Vec3& u, const Vec3& v, double ri, double ro, double s, double h) {
    const auto along = [&](double r) { return s == 0.0 ? u * r : s == 1.0 ? v * r : u * (r * (1.0 - s)) + v * (r * s); };
    if (h == 0.0) return along(ri);
    if (h == 1.0) return along(ro);
    return along(ri) * (1.0 - h) + along(ro) * h;
}

/// The heights of a piece's planes at the corners of an edge: bottom and top
/// at u, then at v.
struct EdgeProfile {
    double bu, tu, bv, tv;
};

EdgeProfile profile(const Piece& p, std::size_t iu, std::size_t iv) {
    const auto h = [](std::uint8_t v) { return static_cast<double>(v); };
    return {h(p.heights.bottom[iu]), h(p.heights.top[iu]), h(p.heights.bottom[iv]), h(p.heights.top[iv])};
}

/// Where two pieces meet on the wall of an edge (u, v): the room over both
/// bottoms and under both tops, in flat parts of 3 or 4 points.
void meeting(const EdgeProfile& p, const EdgeProfile& q, const Vec3& u, const Vec3& v, double ri, double ro,
             const std::function<void(const std::array<Vec3, 4>&, std::size_t)>& emit) {
    constexpr double kEps = 1e-12;
    // Between the points where two of the four lines cross, the highest
    // bottom and the lowest top are lines.
    const std::array<std::pair<double, double>, 4> lines{
        std::pair{p.bu, p.bv}, std::pair{q.bu, q.bv}, std::pair{p.tu, p.tv}, std::pair{q.tu, q.tv}};
    // 0, the crossings within (0, 1) of the 6 pairs, and 1, in order.
    std::array<double, 8> cuts{};
    std::size_t n_cuts = 0;
    const auto add_cut = [&](double c) {
        std::size_t k = n_cuts++;
        for (; k > 0 && cuts[k - 1] > c; --k) cuts[k] = cuts[k - 1];
        cuts[k] = c;
    };
    add_cut(0.0);
    for (std::size_t a = 0; a < 4; ++a) {
        for (std::size_t b = a + 1; b < 4; ++b) {
            const double d0 = lines[a].first - lines[b].first;
            const double d1 = lines[a].second - lines[b].second;
            if (d0 * d1 < 0.0) add_cut(d0 / (d0 - d1));
        }
    }
    add_cut(1.0);
    const auto at = [](const std::pair<double, double>& line, double s) {
        return s == 0.0 ? line.first : s == 1.0 ? line.second : line.first + (line.second - line.first) * s;
    };
    const auto low = [&](double s) { return std::max(at(lines[0], s), at(lines[1], s)); };
    const auto high = [&](double s) { return std::min(at(lines[2], s), at(lines[3], s)); };
    for (std::size_t k = 0; k + 1 < n_cuts; ++k) {
        const double s0 = cuts[k];
        const double s1 = cuts[k + 1];
        if (s1 - s0 < kEps) continue;
        const double l0 = low(s0), l1 = low(s1), h0 = high(s0), h1 = high(s1);
        if (h0 - l0 < kEps && h1 - l1 < kEps) continue;
        if (h0 < l0 - kEps || h1 < l1 - kEps) continue;
        std::array<Vec3, 4> points;
        std::size_t n = 0;
        points[n++] = wall_point(u, v, ri, ro, s0, l0);
        points[n++] = wall_point(u, v, ri, ro, s1, l1);
        if (h1 - l1 >= kEps) points[n++] = wall_point(u, v, ri, ro, s1, h1);
        if (h0 - l0 >= kEps) points[n++] = wall_point(u, v, ri, ro, s0, h0);
        emit(points, n);
    }
}

/// The faces on the wall of an edge (u, v) of a cell of the chunk, between
/// its parts and those of the cell across: its corners u and v are `ours`
/// corners ou and ov, and the other's tu and tv.
void shaped_wall(FaceWriter& writer, const ShapedCell& ours, std::size_t ou, std::size_t ov, const ShapedCell& theirs,
                 std::size_t tu, std::size_t tv, const Vec3& u, const Vec3& v, double ri, double ro, const Vec3& out,
                 bool border) {
    const auto [ps, np] = pieces(ours);
    const auto [qs, nq] = pieces(theirs);
    for (std::size_t a = 0; a < np; ++a) {
        for (std::size_t b = 0; b < nq; ++b) {
            const std::optional<Face> f = writer.between(ps[a].contents, qs[b].contents, border);
            if (!f) continue;
            meeting(profile(ps[a], ou, ov), profile(qs[b], tu, tv), u, v, ri, ro,
                    [&](const std::array<Vec3, 4>& points, std::size_t n) {
                        writer.polygon(points, n, f->forward ? out : -out, f->contents);
                    });
        }
    }
}

/// The corners of a triangle nearest to two points (unit).
std::pair<std::size_t, std::size_t> corners_at(const SphericalTri& t, const Vec3& u, const Vec3& v) {
    const std::array<Vec3, 3> c{t.a, t.b, t.c};
    const auto nearest = [&](const Vec3& p) {
        std::size_t best = 0;
        for (std::size_t k = 1; k < 3; ++k) {
            // By their distances: the dot products of corners 1e-8 rad apart
            // are the same double.
            if ((c[k] - p).length_squared() < (c[best] - p).length_squared()) best = k;
        }
        return best;
    };
    return {nearest(u), nearest(v)};
}

/// The corners of edge e: those it joins, as SphericalTri::edge().
std::pair<std::size_t, std::size_t> edge_corners(int e) {
    return {static_cast<std::size_t>((e + 1) % 3), static_cast<std::size_t>((e + 2) % 3)};
}

/// Under and over the cells: caps, layer by layer (as the cells lie).
void add_caps(const MeshInput& in, FaceWriter& writer) {
    for (std::uint32_t l = 0; l <= in.layers; ++l) {
        if (l > 0 && l < in.layers &&
            (in.cells.is_uniform() || (in.flat[l - 1] && in.flat[l] && in.at(l - 1, 0) == in.at(l, 0)))) {
            continue;
        }
        const double r = in.g.radii[l];
        for (std::uint32_t j = 0; j < in.columns; ++j) {
            // From the cell under the boundary to the one over it.
            std::optional<Face> f;
            if (l == 0) {
                if (in.halo.below.empty()) continue;
                f = writer.between(in.bottom(0, j), in.top_under(j), true);
                if (f) f->forward = !f->forward;  // ours is over it
            } else if (l == in.layers) {
                if (in.halo.above.empty()) continue;
                f = writer.between(in.top(l - 1, j), in.bottom_over(j), true);
            } else {
                f = writer.between(in.top(l - 1, j), in.bottom(l, j), false);
            }
            if (!f) continue;
            const std::uint8_t contents = f->forward ? in.marked(f->contents, std::int64_t{l} - 1, j) : f->contents;
            writer.cap(in.g.columns[j], l, r, f->forward, contents);
        }
    }
}

/// Walls between the columns of the chunk, each once, layer by layer.
void add_inner_walls(const MeshInput& in, FaceWriter& writer) {
    std::vector<Vec3> outs;
    outs.reserve(in.topology.inner.size());
    for (const auto& [j, e, n] : in.topology.inner) {
        const auto [u, v] = in.g.columns[j].edge(e);
        outs.push_back(outward(u, v));
    }
    for (std::uint32_t l = 0; l < in.layers; ++l) {
        if (in.flat[l]) continue;
        const std::uint8_t* row = in.row(l);
        for (std::size_t i = 0; i < in.topology.inner.size(); ++i) {
            const auto [j, e, n] = in.topology.inner[i];
            if (in.shaped[l]) {
                const ShapedCell ours = in.cell(l, j);
                const ShapedCell theirs = in.cell(l, n);
                if (!ours.normal() || !theirs.normal()) {
                    const auto [u, v] = in.g.columns[j].edge(e);
                    const auto [ou, ov] = edge_corners(e);
                    const auto [tu, tv] = corners_at(in.g.columns[n], u, v);
                    shaped_wall(writer, ours, ou, ov, theirs, tu, tv, u, v, in.g.radii[l], in.g.radii[l + 1], outs[i],
                                false);
                    continue;
                }
            }
            if (row[j] == row[n]) continue;
            if (const auto f = writer.between(row[j], row[n], false)) {
                const auto [u, v] = in.g.columns[j].edge(e);
                writer.wall(wall_points(u, v, in.g.radii[l], in.g.radii[l + 1]), f->forward ? outs[i] : -outs[i],
                            f->contents);
            }
        }
    }
}

/// Walls on the chunk's edge and, `skirt_cells` down from the top of the
/// ground, the skirts, border by border.
void add_borders(const MeshInput& in, FaceWriter& writer, const ContentKinds& kinds, int skirt_cells) {
    const auto opaque = [&](std::uint8_t c) { return is_solid(kinds[c]); };
    const std::uint32_t layers = in.layers;
    for (std::size_t i = 0; i < in.topology.borders.size(); ++i) {
        const auto [j, e] = in.topology.borders[i];
        const auto [u, v] = in.g.columns[j].edge(e);
        const Vec3 out = outward(u, v);
        const auto side = [&](std::uint32_t l) { return in.halo.sides[i * layers + l]; };
        const auto wall = [&](std::uint32_t l) { return wall_points(u, v, in.g.radii[l], in.g.radii[l + 1]); };
        std::optional<std::pair<std::size_t, std::size_t>> across_corners;  // of the cell across, when shaped
        for (std::uint32_t l = 0; l < layers; ++l) {
            if (in.shaped[l] || !in.halo.side_shapes.empty()) {
                const ShapedCell ours = in.cell(l, j);
                const ShapedCell theirs = in.side(i, l);
                if (!ours.normal() || !theirs.normal()) {
                    // A Normal cell across is the same at every corner.
                    std::pair<std::size_t, std::size_t> corners{0, 1};
                    if (!theirs.normal()) {
                        if (!across_corners) {
                            const ChunkCell& a = in.halo.across[i];
                            const int cd = a.key.cell_depth();
                            const std::uint64_t path =
                                (a.key.path << (cd - a.key.triangle_depth())) | (a.local % a.key.columns());
                            across_corners = corners_at(path_triangle(a.key.base, cd, path), u, v);
                        }
                        corners = *across_corners;
                    }
                    const auto [ou, ov] = edge_corners(e);
                    shaped_wall(writer, ours, ou, ov, theirs, corners.first, corners.second, u, v,
                                in.g.radii[l], in.g.radii[l + 1], out, true);
                    continue;
                }
            }
            if (const auto f = writer.between(in.at(l, j), side(l), true)) {
                if (!in.halo.steps.empty() && in.halo.steps[i * layers + l] != 0) {
                    writer.step(wall(l), f->forward ? out : -out, f->contents);
                } else {
                    writer.wall(wall(l), f->forward ? out : -out, f->contents);
                }
            }
        }
        if (skirt_cells == 0) continue;
        for (std::uint32_t l = 0; l < layers; ++l) {
            const std::uint8_t over =
                l + 1 < layers ? in.at(l + 1, j) : (in.halo.above.empty() ? in.at(l, j) : in.halo.above[j]);
            if (!opaque(in.at(l, j)) || opaque(over)) continue;  // not the top of the ground
            // From the top of the ground down skirt_cells cells, at most to
            // the first layer.
            // A skirt looks as the top of the ground it hangs from: seen
            // aslant (from orbit, kilometres high) it is that ground a little
            // wider, not a dark wall along the chunk's edge.
            const std::int64_t lowest = std::max<std::int64_t>(0, std::int64_t{l} + 1 - skirt_cells);
            // Where the cell slopes down to its bottom at an end of the edge,
            // the ground's top is there: no wall stands out over the slope.
            CellHeights heights;
            if (in.shaped[l]) {
                if (const ShapedCell c = in.cell(l, j); !c.normal()) heights = cell_heights(c.shape);
            }
            const auto [iu, iv] = edge_corners(e);
            const std::uint8_t contents = in.marked(in.at(l, j), l, j);
            const bool full_u = heights.top[iu] != 0, full_v = heights.top[iv] != 0;
            const double top_u = in.g.radii[l + (full_u ? 1 : 0)], top_v = in.g.radii[l + (full_v ? 1 : 0)];
            for (std::int64_t k = l; k >= lowest; --k) {
                const auto layer = static_cast<std::uint32_t>(k);
                // Where the cell across is not opaque there is a wall already.
                if (!opaque(in.at(layer, j)) || !opaque(side(layer))) break;
                const double cell = in.g.radii[1] - in.g.radii[0];
                if (layer < l || (full_u && full_v)) {
                    writer.skirt(wall(layer), 4, out, contents, {top_u, top_v, top_v, top_u}, cell);
                } else if (full_u || full_v) {
                    const double low = in.g.radii[l], high = in.g.radii[l + 1];
                    writer.skirt({u * low, v * low, full_u ? u * high : v * high}, 3, out, contents,
                                 {top_u, top_v, high}, cell);
                }
            }
        }
    }
}

/// The slopes within the cells, between their shapes and their rests.
void add_slopes(const MeshInput& in, FaceWriter& writer) {
    for (std::uint32_t l = 0; l < in.layers; ++l) {
        if (!in.shaped[l]) continue;
        const double ri = in.g.radii[l];
        const double ro = in.g.radii[l + 1];
        for (std::uint32_t j = 0; j < in.columns; ++j) {
            const ShapedCell c = in.cell(l, j);
            if (c.normal()) continue;
            const std::optional<Face> f = writer.between(c.contents, c.rest, false);
            if (!f) continue;
            // The shape's top, or its bottom: its plane meets the rest.
            const bool top = is_top_shape(c.shape);
            const CellHeights h = cell_heights(c.shape);
            const std::array<std::uint8_t, 3>& at = top ? h.top : h.bottom;
            const SphericalTri& t = in.g.columns[j];
            const std::array<Vec3, 3> dirs{t.a, t.b, t.c};
            std::array<Vec3, 4> points;
            for (std::size_t k = 0; k < 3; ++k) points[k] = dirs[k] * (at[k] == 0 ? ri : ro);
            Vec3 n = cross(points[1] - points[0], points[2] - points[0]).normalized();
            // Towards the rest: up from a top shape, down from a bottom one.
            const Vec3 up = (t.a + t.b + t.c).normalized();
            if ((dot(n, up) > 0.0) != top) n = -n;
            const bool looks_up = f->forward == top;
            writer.polygon(points, 3, f->forward ? n : -n, looks_up ? in.marked(f->contents, l, j) : f->contents);
        }
    }
}

/// Finds which of some corners of a chunk's columns a direction is at: what
/// is given for each (null for none).
template <class T>
class CornerFinder {
public:
    /// `of`: by the corners of the chunk's topology.
    CornerFinder(const ChunkGeometry& g, const ChunkTopology& topology, std::vector<const T*> of) {
        // Along an edge of the chunk, in order, each once.
        along_ = (g.tri.b - g.tri.a).normalized();
        for (std::size_t j = 0; j < g.columns.size(); ++j) {
            const std::array<Vec3, 3> dirs{g.columns[j].a, g.columns[j].b, g.columns[j].c};
            for (std::size_t k = 0; k < 3; ++k) {
                const T*& given = of[topology.corners[j][k]];
                if (given != nullptr) corners_.push_back({dot(dirs[k], along_), dirs[k], given});
                given = nullptr;
            }
        }
        std::ranges::sort(corners_, {}, &Corner::x);
        // The vertices are floats: at a corner, those nearer it than any other.
        apart_ = 0.1 * (g.columns[0].a - g.columns[0].b).length();
    }

    [[nodiscard]] const T* at(const Vec3& dir) const {
        const double x = dot(dir, along_);
        for (auto c = std::ranges::lower_bound(corners_, x - apart_, {}, &Corner::x);
             c != corners_.end() && c->x <= x + apart_; ++c) {
            if ((c->dir - dir).length_squared() < apart_ * apart_) return c->given;
        }
        return nullptr;
    }

private:
    struct Corner {
        double x;
        Vec3 dir;
        const T* given;
    };
    Vec3 along_;
    double apart_ = 0.0;
    std::vector<Corner> corners_;
};

/// Raises the opaque faces of the rivers' beds to where they are drawn (see
/// the top of deep_mesh.hpp).
void raise_beds(const ChunkGeometry& g, const ChunkTopology& topology, const std::vector<RiverBed>& beds,
                const ContentKinds& kinds, ChunkMesh& mesh) {
    if (beds.empty() || mesh.opaque.empty()) return;
    std::vector<const RiverBed*> of(topology.corner_count, nullptr);
    for (const RiverBed& bed : beds) of[bed.corner] = &bed;
    const CornerFinder<RiverBed> finder(g, topology, std::move(of));
    bool moved = false;
    for (ChunkVertex& v : mesh.vertices) {
        if (!is_solid(kinds[v.contents()])) continue;
        if (v.normal().length_squared() < 0.64) continue;  // a skirt's, under its top
        const Vec3 at = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
        const double r = at.length();
        const Vec3 up = at / r;
        const RiverBed* bed = finder.at(up);
        if (bed == nullptr || r >= bed->bed || r < bed->lowest) continue;
        const Vec3 to = up * bed->bed - g.origin;
        v.position = {static_cast<float>(to.x), static_cast<float>(to.y), static_cast<float>(to.z)};
        v.packed = ChunkVertex::pack(up, v.contents());
        moved = true;
    }
    if (!moved) return;
    // They face otherwise than the cells' faces did.
    mesh.opaque_caps.tilt = 1.0;
    for (ChunkMesh::WallGroup& group : mesh.opaque_walls) {
        group.cos_spread = -1.0f;
        group.sin_spread = 0.0f;
    }
}

/// Moves the vertices of the translucent faces, and of the sea's ice, within half a cell of the
/// level of a lake or a river, at its corners, or of the sea's radius onto its top (see
/// the top of deep_mesh.hpp).
void level_waters(const ChunkGeometry& g, const ChunkTopology& topology, const std::vector<StillWater>& still,
                  const ContentKinds& kinds, const ChunkMeshOptions& options, ChunkMesh& mesh) {
    const double cell = g.radii[1] - g.radii[0];
    const bool sea = options.sea_radius > 0.0 && cell >= options.sea_cell_m;
    const auto is_ice = [&](std::uint8_t c) {
        return options.sea_ice != 0 && (c == options.sea_ice || c == options.sea_ice + kShelteredMark);
    };
    if (!sea && still.empty()) return;
    if (mesh.translucent.empty() &&
        std::ranges::none_of(mesh.vertices, [&](const ChunkVertex& v) { return is_ice(v.contents()); })) {
        return;
    }
    const double reach = 0.5 * cell;
    const double sea_top = options.sea_top > 0.0 ? options.sea_top : options.sea_radius;
    // Of one lake at all the corners there is nothing to find.
    const StillWater* everywhere = still.size() == 1 && still[0].corners.empty() ? &still[0] : nullptr;
    std::optional<CornerFinder<StillWater>> lakes;
    if (everywhere == nullptr && !still.empty()) {
        std::vector<const StillWater*> of(topology.corner_count, nullptr);
        for (const StillWater& water : still) {
            for (const std::uint16_t c : water.corners) of[c] = &water;
        }
        lakes.emplace(g, topology, std::move(of));
    }
    for (ChunkVertex& v : mesh.vertices) {
        const bool ice = is_ice(v.contents());
        if (!ice && kinds[v.contents()] != ContentKind::Translucent) continue;
        const Vec3 at = g.origin + Vec3{v.position[0], v.position[1], v.position[2]};
        const double r = at.length();
        const StillWater* lake = lakes ? lakes->at(at / r) : everywhere;
        if (lake == nullptr && !sea) continue;
        const double highest = lake ? lake->level : options.sea_radius;
        const double lowest = lake && lake->lowest > 0.0 ? lake->lowest : highest;
        if (r <= lowest - reach || r >= highest + reach) continue;
        const Vec3 moved = at * ((lake ? lake->top : sea_top) / r) - g.origin;
        v.position = {static_cast<float>(moved.x), static_cast<float>(moved.y), static_cast<float>(moved.z)};
        (ice ? mesh.opaque_caps : mesh.translucent_caps).tilt = 1.0;  // its caps may lean any way
    }
}

/// Leans the normals of the tops of the rivers' water down them (see the top
/// of deep_mesh.hpp).
void lean_rivers(const ChunkGeometry& g, const ChunkTopology& topology, const std::vector<RiverFlow>& flows,
                 std::uint8_t water, ChunkMesh& mesh) {
    if (flows.empty() || mesh.translucent.empty()) return;
    std::vector<const RiverFlow*> of(topology.corner_count, nullptr);
    for (const RiverFlow& flow : flows) of[flow.corner] = &flow;
    const CornerFinder<RiverFlow> finder(g, topology, std::move(of));
    for (ChunkVertex& v : mesh.vertices) {
        if (v.contents() != water) continue;
        const Vec3 up = (g.origin + Vec3{v.position[0], v.position[1], v.position[2]}).normalized();
        if (dot(v.normal(), up) < 0.9) continue;  // a wall's, or one under the water
        if (const RiverFlow* at = finder.at(up)) {
            v.packed = ChunkVertex::pack((up + at->flow * kFlowLean).normalized(), water);
        }
    }
}

/// The mesh's reach_m, lowest_m and highest_m, from its vertices.
void measure(ChunkMesh& mesh) {
    if (mesh.vertices.empty()) return;
    double reach = 0.0;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = 0.0;
    for (const ChunkVertex& v : mesh.vertices) {
        const Vec3 p{v.position[0], v.position[1], v.position[2]};
        reach = std::max(reach, p.length_squared());
        const double radius = (mesh.origin + p).length();
        lowest = std::min(lowest, radius);
        highest = std::max(highest, radius);
    }
    mesh.reach_m = std::sqrt(reach);
    mesh.lowest_m = lowest;
    mesh.highest_m = highest;
}

}  // namespace

std::uint32_t ChunkVertex::pack(const Vec3& n, std::uint8_t contents) noexcept {
    const auto byte = [](double v) {
        return static_cast<std::uint32_t>(static_cast<std::uint8_t>(static_cast<std::int8_t>(std::lround(std::clamp(v, -1.0, 1.0) * 127.0))));
    };
    return byte(n.x) | (byte(n.y) << 8) | (byte(n.z) << 16) | (std::uint32_t{contents} << 24);
}

Vec3 ChunkVertex::normal() const noexcept {
    const auto value = [this](int shift) {
        return static_cast<double>(static_cast<std::int8_t>(static_cast<std::uint8_t>((packed >> shift) & 0xFFu))) / 127.0;
    };
    return {value(0), value(8), value(16)};
}

const ChunkTopology& chunk_topology(int column_depths) {
    if (column_depths < 0 || column_depths > kChunkColumnDepth) {
        throw std::invalid_argument("chunk_topology: column depths out of range [0, " +
                                    std::to_string(kChunkColumnDepth) + "]");
    }
    // All of them, made at the first call: safe across threads, and free
    // after it.
    static const std::array<ChunkTopology, kChunkColumnDepth + 1> made = [] {
        std::array<ChunkTopology, kChunkColumnDepth + 1> out;
        for (int d = 0; d <= kChunkColumnDepth; ++d) out[static_cast<std::size_t>(d)] = make_topology(d);
        return out;
    }();
    return made[static_cast<std::size_t>(column_depths)];
}

ChunkCell cell_across(const DeepBall& ball, const ChunkGeometry& g, std::uint32_t column, int edge) {
    require(column < g.columns.size() && edge >= 0 && edge < 3, "cell_across", "column or edge out of range");
    return across(ball, g.columns[column], edge, 0.5 * (g.radii[0] + g.radii[1]), g.key.level);
}

std::vector<ChunkCell> neighbour_cells(const DeepBall& ball, const ChunkCell& cell) {
    const DeepCellId first = ball.first_cell(cell);
    const ChunkKey& key = cell.key;
    const int level = key.level;
    const int cd = key.cell_depth();
    const SphericalTri tri = path_triangle(key.base, cd, first.path >> (key.depth - cd));
    const auto [band_first, band_end] = ball.band(key.depth);
    const std::uint32_t top = ball.cell_shells(cell).second;
    const double r = 0.5 * (ball.boundary(first.shell) + ball.boundary(top));
    std::vector<ChunkCell> out;
    for (int e = 0; e < 3; ++e) out.push_back(across(ball, tri, e, r, level));
    if (top < band_end) {
        DeepCellId over = first;
        over.shell = top;
        out.push_back(ball.cell_of(over, level));
    }
    if (first.shell >= band_first + (std::uint64_t{1} << level)) {
        DeepCellId under = first;
        under.shell = first.shell - (1u << level);
        out.push_back(ball.cell_of(under, level));
    }
    return out;
}

unsigned walls_facing_away(const std::array<ChunkMesh::WallGroup, ChunkMesh::kWallGroups>& groups,
                           const Vec3& origin, double reach, const Vec3& eye) noexcept {
    // A wall at p facing n faces the eye if (eye − p)·n > 0, which is at
    // most (eye − origin)·n + reach. With θ the angle from a group's axis to
    // the eye and α its spread, (eye − origin)·n is at most
    // |eye − origin| cos(θ − α) if θ > α (else n may point at the eye): all
    // face away if cos θ cos α + sin θ sin α < −(reach / |eye − origin| + a
    // margin), squared to spare the root of sin θ.
    constexpr double kMargin = 1e-4;
    const Vec3 to_eye = eye - origin;
    const double far = to_eye.length();
    if (far <= reach) return 0;
    const Vec3 way = to_eye / far;
    const double least = reach / far + kMargin;
    unsigned away = 0;
    for (std::size_t k = 0; k < groups.size(); ++k) {
        const ChunkMesh::WallGroup& group = groups[k];
        if (group.count == 0) continue;
        const double cos_a = group.cos_spread;
        const double sin_a = group.sin_spread;
        const double c = way.x * group.axis[0] + way.y * group.axis[1] + way.z * group.axis[2];  // cos θ
        if (c >= cos_a) continue;                                                              // θ ≤ α
        const double room = -least - c * cos_a;  // what sin θ sin α must stay under
        if (room <= 0.0) continue;
        if ((1.0 - c * c) * sin_a * sin_a < room * room) away |= 1u << k;
    }
    return away;
}

ChunkMesh build_chunk_mesh(const ChunkGeometry& g, const ChunkCells& cells, const ChunkHalo& halo,
                           const ContentKinds& given_kinds, const ChunkMeshOptions& options) {
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::uint32_t layers = g.layers();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.triangle_depth());
    const std::size_t count = std::size_t{columns} * layers;
    require(cells.key == g.key && (cells.is_uniform() || cells.cells.size() == count) &&
                (!cells.has_shapes() || cells.shapes.size() == count) &&
                (cells.rests.empty() || cells.rests.size() == count),
            "build_chunk_mesh", "the cells are not the chunk's");
    require((halo.above.empty() || halo.above.size() == columns) &&
                (halo.below.empty() || halo.below.size() == columns) &&
                halo.sides.size() == topology.borders.size() * layers &&
                (halo.steps.empty() || halo.steps.size() == halo.sides.size()) &&
                (halo.above_shapes.empty() || halo.above_shapes.size() == halo.above.size()) &&
                (halo.below_shapes.empty() || halo.below_shapes.size() == halo.below.size()) &&
                (halo.above_rests.empty() || halo.above_rests.size() == halo.above.size()) &&
                (halo.below_rests.empty() || halo.below_rests.size() == halo.below.size()) &&
                (halo.side_rests.empty() || halo.side_rests.size() == halo.sides.size()) &&
                (halo.side_shapes.empty() ||
                 (halo.side_shapes.size() == halo.sides.size() && halo.side_rests.size() == halo.sides.size() &&
                  halo.across.size() == topology.borders.size())),
            "build_chunk_mesh", "the halo is not the chunk's");
    for (const StillWater& water : halo.still) {
        require(water.corners.empty() ? halo.still.size() == 1
                                      : *std::ranges::max_element(water.corners) < topology.corner_count,
                "build_chunk_mesh", "the standing waters are not of the chunk's corners");
    }
    require(std::ranges::all_of(halo.beds, [&](const RiverBed& b) { return b.corner < topology.corner_count; }),
            "build_chunk_mesh", "the rivers' beds are not of the chunk's corners");
    require(std::ranges::all_of(halo.flows, [&](const RiverFlow& f) { return f.corner < topology.corner_count; }),
            "build_chunk_mesh", "the rivers' flows are not of the chunk's corners");
    require(options.skirt_cells >= 0, "build_chunk_mesh", "skirt_cells must be >= 0");
    require(options.sea_radius >= 0.0 && options.sea_cell_m >= 0.0 && options.sea_top >= 0.0, "build_chunk_mesh",
            "sea_radius, sea_cell_m and sea_top must be >= 0");
    require(options.cutout_cell_m >= 0.0, "build_chunk_mesh", "cutout_cell_m must be >= 0");
    require(options.sheltered.empty() || options.sheltered.size() == columns, "build_chunk_mesh",
            "the shelters are not of the chunk's columns");

    ChunkMesh mesh;
    mesh.key = g.key;
    mesh.origin = g.origin;
    if (all_one(cells, halo)) return mesh;
    if (!options.sheltered.empty() &&
        (cells.uniform >= kShelteredMark || Unmarked::needed(cells.cells) || Unmarked::needed(halo.above) ||
         Unmarked::needed(halo.below) || Unmarked::needed(halo.sides) || Unmarked::needed(halo.side_rests))) {
        const Unmarked unmarked(given_kinds);
        ChunkCells own = cells;
        ChunkHalo around = halo;
        own.uniform = unmarked.to[own.uniform];
        for (std::vector<std::uint8_t>* contents :
             {&own.cells, &around.above, &around.below, &around.sides, &around.side_rests}) {
            unmarked.apply(*contents);
        }
        // But where they are not the cells' own.
        for (std::vector<std::uint8_t>* rests : {&own.rests, &around.above_rests, &around.below_rests}) {
            for (std::uint8_t& r : *rests) r = r == kRestAsBeside ? r : unmarked.to[r];
        }
        ChunkMeshOptions as = options;
        as.water = unmarked.to[as.water];
        as.sea_ice = unmarked.to[as.sea_ice];
        return build_chunk_mesh(g, own, around, given_kinds, as);
    }

    ContentKinds kinds = given_kinds;
    if (g.radii[1] - g.radii[0] > options.cutout_cell_m) {
        std::ranges::replace(kinds, ContentKind::Cutout, ContentKind::Opaque);
    }
    if (!options.sheltered.empty()) {
        // What is marked is as it was to the eye.
        std::copy_n(kinds.begin(), kShelteredContents, kinds.begin() + kShelteredMark);
    }

    // Shapes in a chunk of one content: its cells one by one.
    ChunkCells spread;
    const ChunkCells* as_meshed = &cells;
    if (cells.is_uniform() && cells.has_shapes()) {
        spread = cells;
        spread.cells.assign(count, cells.uniform);
        as_meshed = &spread;
    }
    auto [flat, shaped_layers] = flat_layers(*as_meshed, columns, layers);
    const MeshInput in{g, *as_meshed, halo, topology, columns, layers, std::move(flat), std::move(shaped_layers),
                       WetRests{kinds, options.water}, options.sheltered};
    // The walls face about as the chunk's edges do.
    const Vec3 up = g.origin.normalized();
    const Vec3 edge = outward(g.tri.a, g.tri.b);
    const Vec3 ahead = (edge - up * dot(edge, up)).normalized();
    FaceWriter writer(mesh, kinds, up, ahead);
    add_caps(in, writer);
    writer.end_caps();
    add_inner_walls(in, writer);
    add_borders(in, writer, kinds, options.skirt_cells);
    add_slopes(in, writer);
    writer.end_walls();
    level_waters(g, topology, halo.still, kinds, options, mesh);
    raise_beds(g, topology, halo.beds, kinds, mesh);
    lean_rivers(g, topology, halo.flows, options.water, mesh);
    mesh.vertices.shrink_to_fit();
    mesh.opaque.shrink_to_fit();
    mesh.translucent.shrink_to_fit();
    measure(mesh);
    mesh.cutouts = std::ranges::any_of(
        mesh.vertices, [&](const ChunkVertex& v) { return kinds[v.contents()] == ContentKind::Cutout; });
    return mesh;
}

}  // namespace sphorex
