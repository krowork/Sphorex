#include "sphorex/deep_mesh.hpp"

#include "detail.hpp"
#include "sphorex/quad_grid.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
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

/// The cell across an edge of a column of a chunk, in one of its layers.
ChunkCell across(const ChunkKey& key, std::uint32_t column, std::uint32_t layer, int edge) {
    const int bits = key.cell_depth() - key.quad_depth();
    const QuadPath there = quad_across({key.base, (key.path << bits) | column}, key.cell_depth(), edge).quad;
    ChunkCell out{key, 0};
    out.key.base = there.base;
    out.key.path = there.path >> bits;
    out.local = layer * key.columns() + static_cast<std::uint32_t>(there.path & (key.columns() - 1));
    return out;
}

/// The column of a chunk of so many at the corner k of its quad.
std::uint32_t corner_column(std::uint32_t columns, std::uint32_t k) {
    // The same digit all along its path.
    return static_cast<std::uint32_t>(quad_digit(k)) * ((columns - 1) / 3);
}

using VertexKey = std::array<std::uint64_t, 3>;

VertexKey key_of(const Vec3& v) {
    return {std::bit_cast<std::uint64_t>(v.x), std::bit_cast<std::uint64_t>(v.y), std::bit_cast<std::uint64_t>(v.z)};
}

ChunkTopology make_topology(int column_depths) {
    // The columns of any quad meet the same way: those of a base quad tell, by
    // their shared corners (bit for bit, as midpoints are).
    std::vector<SphericalQuad> columns;
    for (std::uint64_t path = 0; path < (std::uint64_t{1} << column_depths); ++path) {
        columns.push_back(path_quad(0, column_depths, path));
    }
    std::map<std::pair<VertexKey, VertexKey>, std::pair<std::uint32_t, int>> open;
    ChunkTopology out;
    out.neighbours.assign(columns.size(), {-1, -1, -1, -1});
    for (std::uint32_t j = 0; j < columns.size(); ++j) {
        for (int e = 0; e < 4; ++e) {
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
        for (std::size_t k = 0; k < 4; ++k) {
            const auto [it, added] = corner_of.try_emplace(key_of(columns[j].at[k]), out.corner_count);
            if (added) ++out.corner_count;
            out.corners[j][k] = it->second;
        }
    }
    for (std::uint32_t j = 0; j < columns.size(); ++j) {
        for (int e = 0; e < 4; ++e) {
            const std::int32_t n = out.neighbours[j][static_cast<std::size_t>(e)];
            if (n < 0) {
                out.borders.emplace_back(j, static_cast<std::uint8_t>(e));
            } else if (static_cast<std::uint32_t>(n) > j) {
                out.inner.emplace_back(j, static_cast<std::uint8_t>(e), static_cast<std::uint32_t>(n));
            }
        }
    }
    // Around a corner, the column that has it as its corner k is the k-th; the
    // one across an edge e has the edge's ends as its corners e - 1 and e + 2.
    out.around.resize(out.corner_count);
    const auto count = static_cast<std::uint32_t>(columns.size());
    for (std::uint32_t j = 0; j < count; ++j) {
        for (std::size_t k = 0; k < 4; ++k) out.around[out.corners[j][k]][k] = j;
    }
    for (std::uint32_t i = 0; i < out.borders.size(); ++i) {
        const auto [j, e] = out.borders[i];
        const std::size_t edge = e;
        out.around[out.corners[j][edge]][(edge + 3) % 4] = count + i;
        out.around[out.corners[j][(edge + 1) % 4]][(edge + 2) % 4] = count + i;
    }
    for (std::uint32_t k = 0; k < 4; ++k) {
        const std::uint32_t j = corner_column(count, k);
        out.around[out.corners[j][k]][(k + 2) % 4] = count + static_cast<std::uint32_t>(out.borders.size()) + k;
    }
    return out;
}

/// A face between a cell of the chunk and another.
struct Face {
    std::uint8_t contents;  ///< the stronger cell's, which it carries
    bool forward;           ///< it faces from the chunk's cell to the other
};

/// How occluded each corner of a face is.
using Occlusion = std::array<std::uint8_t, 4>;

/// How occluded the corner of a face is, by which of the four cells around it
/// on the side the face looks to are solid, in turn (the face's own is not).
std::uint8_t occlusion_of(bool a, bool b, bool c, bool d) {
    if ((a && c) || (b && d)) return kMostOcclusion;
    return static_cast<std::uint8_t>(int{a} + int{b} + int{c} + int{d});
}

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
        // Nothing shows between two empty cells, nor two opaque ones.
        if (a == b && a != ContentKind::Translucent) return std::nullopt;
        if (a > b || (a == b && ours > other)) return Face{ours, true};
        // Within the chunk the other is its own too; across its edge, only
        // an opaque face is made from both sides.
        if (!border || is_solid(b)) return Face{other, false};
        return std::nullopt;
    }

    /// The face of a column at boundary `layer` (radius r), facing up or down,
    /// its corners shared with the others there facing the same way. Those
    /// over the cells go into the list as they come, those under them after
    /// them all (end_caps()).
    void cap(const SphericalQuad& quad, std::uint32_t layer, double r, bool up, std::uint8_t contents,
             const Occlusion& occlusion) {
        std::array<std::uint32_t, 4> at{};
        for (std::size_t k = 0; k < 4; ++k) at[k] = corner(quad.at[k], layer, r, up, contents, occlusion[k]);
        const bool translucent = kinds_[contents] == ContentKind::Translucent;
        std::vector<std::uint32_t>& list = up ? list_of(contents) : under_[translucent ? 1 : 0];
        ChunkMesh::Caps& caps = translucent ? mesh_.translucent_caps : mesh_.opaque_caps;
        // Its two triangles: from the corner at the apex of each, on; from the
        // other two if those are the more occluded.
        const std::size_t apex = quad.apex;
        const std::size_t from =
            occlusion[apex] + occlusion[(apex + 2) % 4] < occlusion[(apex + 1) % 4] + occlusion[(apex + 3) % 4]
                ? apex + 1
                : apex;
        for (const std::size_t a : {from % 4, (from + 2) % 4}) {
            const std::size_t b = (a + 1) % 4, c = (a + 3) % 4;
            // The corners run counter-clockwise from outside.
            list.insert(list.end(), {at[a], at[up ? b : c], at[up ? c : b]});
            // How much its plane leans from the sphere at its corners (the same
            // at each: they are as far from the middle of the circle through them).
            const Vec3 plane = cross(quad.at[b] - quad.at[a], quad.at[c] - quad.at[a]).normalized();
            caps.tilt = std::max(caps.tilt, cross(plane, quad.at[a].normalized()).length());
        }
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
    void wall(const std::array<Vec3, 4>& points, const Vec3& towards, std::uint8_t contents,
              const Occlusion& occlusion) {
        wall(points, towards, contents, {towards, towards, towards, towards}, occlusion);
    }
    /// A skirt's wall, lit and coloured as the top of the ground over it, at
    /// the radius `top`: its normals straight up, as long as ChunkVertex says.
    void skirt(const std::array<Vec3, 4>& points, const Vec3& towards, std::uint8_t contents, double top, double cell,
               const Occlusion& occlusion) {
        std::array<Vec3, 4> normals{};
        for (std::size_t i = 0; i < points.size(); ++i) {
            const double r = points[i].length();
            normals[i] = points[i] / r / (1.0 + std::max(0.0, std::round((top - r) / cell)));
        }
        wall(points, towards, contents, normals, occlusion);
    }
    /// A step's wall, lit as a top: its normals straight up, of unit length.
    void step(const std::array<Vec3, 4>& points, const Vec3& towards, std::uint8_t contents) {
        wall(points, towards, contents,
             {points[0].normalized(), points[1].normalized(), points[2].normalized(), points[3].normalized()}, {});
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
    void wall(const std::array<Vec3, 4>& points, const Vec3& towards, std::uint8_t contents,
              const std::array<Vec3, 4>& normals, const Occlusion& occlusion) {
        // A corner the same to the bit as one of another wall's (the next
        // along the edge, or over or under it) is that one: the GPU shades
        // it once.
        std::array<std::uint32_t, 4> at{};
        for (std::size_t i = 0; i < points.size(); ++i) {
            const ChunkVertex v{position(points[i]), ChunkVertex::pack(normals[i], contents, occlusion[i])};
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
        const std::size_t from = occlusion[1] + occlusion[3] < occlusion[0] + occlusion[2] ? 1 : 0;
        for (std::size_t k = from + 1; k <= from + 2; ++k) {
            const std::uint32_t b = at[k], c = at[(k + 1) % 4];
            list->insert(list->end(), {at[from], flip ? c : b, flip ? b : c});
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
        std::uint8_t occlusion;
        bool up;
        bool operator==(const CornerKey&) const = default;
    };
    struct CornerHash {
        std::size_t operator()(const CornerKey& k) const noexcept {
            std::uint64_t h = k.dir[0] * 0x9E3779B97F4A7C15ull;
            h ^= (k.dir[1] + 0x632BE59BD9B4E019ull + (h << 6) + (h >> 2));
            h ^= (k.dir[2] + 0x85EBCA77C2B2AE63ull + (h << 6) + (h >> 2));
            h ^= (std::uint64_t{k.occlusion} << 40) ^ (std::uint64_t{k.layer} << 17) ^ (std::uint64_t{k.contents} << 1) ^ (k.up ? 1u : 0u);
            return static_cast<std::size_t>(h * 0xFF51AFD7ED558CCDull);
        }
    };

    std::array<float, 3> position(const Vec3& p) const {
        const Vec3 local = p - mesh_.origin;
        return {static_cast<float>(local.x), static_cast<float>(local.y), static_cast<float>(local.z)};
    }

    std::uint32_t corner(const Vec3& dir, std::uint32_t layer, double r, bool up, std::uint8_t contents,
                         std::uint8_t occlusion) {
        const auto [it, added] =
            corners_.try_emplace(CornerKey{key_of(dir), layer, contents, occlusion, up}, static_cast<std::uint32_t>(0));
        if (added) {
            it->second = static_cast<std::uint32_t>(mesh_.vertices.size());
            mesh_.vertices.push_back({position(dir * r), ChunkVertex::pack(up ? dir : -dir, contents, occlusion)});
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
/// quad (whose corners run counter-clockwise from outside).
Vec3 outward(const Vec3& u, const Vec3& v) { return -cross(u, v - u).normalized(); }

/// The wall on an edge (u, v) between radii ri and ro.
std::array<Vec3, 4> wall_points(const Vec3& u, const Vec3& v, double ri, double ro) {
    return {u * ri, v * ri, v * ro, u * ro};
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
    std::vector<bool> flat;    ///< per layer: all one content, so no faces within it
    const ContentKinds& kinds;
    std::span<const std::int32_t> sheltered;  ///< ChunkMeshOptions::sheltered
    const std::array<bool, 256>& leaves;      ///< ChunkMeshOptions::leaves

    /// The face that closes the chunk at a cell of its edge, if it is of leaves.
    [[nodiscard]] std::optional<Face> closing(std::uint32_t layer, std::uint32_t column) const {
        const std::uint8_t contents = at(layer, column);
        return leaves[contents] ? std::optional<Face>(Face{contents, true}) : std::nullopt;
    }

    /// The contents of a face looking up of the cell at a layer (-1: the one
    /// under the chunk) of a column, marked if it is sheltered.
    [[nodiscard]] std::uint8_t marked(std::uint8_t contents, std::int64_t layer, std::uint32_t column) const {
        const bool mark = !sheltered.empty() && layer < sheltered[column] && contents < kShelteredContents &&
                          is_solid(kinds[contents]);
        return mark ? static_cast<std::uint8_t>(contents + kShelteredMark) : contents;
    }

    [[nodiscard]] std::uint8_t at(std::uint32_t layer, std::uint32_t column) const {
        return cells.at(layer * columns + column);
    }
    [[nodiscard]] const std::uint8_t* row(std::uint32_t layer) const {
        return cells.cells.data() + std::size_t{layer} * columns;
    }
};

/// How occluded the corners of the opaque faces are, by the cells of the chunk
/// and around it (see Occlusion at the top of deep_mesh.hpp).
class Occluders {
public:
    explicit Occluders(const MeshInput& in) : in_(in) {}

    /// Of a column's cap, whose open side is the layer `open` (-1: under the
    /// chunk; its layers: over it).
    [[nodiscard]] Occlusion cap(std::uint32_t column, std::int64_t open) {
        const std::uint8_t* row = this->row(open);
        Occlusion out{};
        for (std::size_t k = 0; k < 4; ++k) {
            const std::array<std::uint32_t, 4>& around = in_.topology.around[in_.topology.corners[column][k]];
            out[k] = occlusion_of(row[around[0]] != 0, row[around[1]] != 0, row[around[2]] != 0, row[around[3]] != 0);
        }
        return out;
    }

    /// Of a wall on an edge of a column, in a layer, facing out of the column
    /// or into it; in the order of wall_points().
    [[nodiscard]] Occlusion wall(std::uint32_t column, std::size_t edge, std::uint32_t layer, bool out_of_it) {
        const std::array<std::uint32_t, 4>& corners = in_.topology.corners[column];
        const std::array<std::uint32_t, 4>& first = in_.topology.around[corners[edge]];
        const std::array<std::uint32_t, 4>& last = in_.topology.around[corners[(edge + 1) % 4]];
        // At each end, the open column and the next one on its side of the wall.
        const std::array<std::uint32_t, 2> u = out_of_it ? std::array{first[(edge + 3) % 4], first[(edge + 2) % 4]}
                                                         : std::array{first[edge], first[(edge + 1) % 4]};
        const std::array<std::uint32_t, 2> v = out_of_it ? std::array{last[(edge + 2) % 4], last[(edge + 3) % 4]}
                                                         : std::array{last[(edge + 1) % 4], last[edge]};
        const std::uint8_t* at = row(layer);
        const std::uint8_t* under = row(std::int64_t{layer} - 1);
        const std::uint8_t* over = row(std::int64_t{layer} + 1);
        const auto corner = [at](const std::array<std::uint32_t, 2>& two, const std::uint8_t* next) {
            return occlusion_of(at[two[0]] != 0, next[two[0]] != 0, next[two[1]] != 0, at[two[1]] != 0);
        };
        return {corner(u, under), corner(v, under), corner(v, over), corner(u, over)};
    }

private:
    /// Of a layer, whether each column is solid: the chunk's, those across its
    /// edges and those beyond its corners (ChunkTopology::around).
    const std::uint8_t* row(std::int64_t layer) {
        if (solid_.empty()) fill();
        return solid_.data() + static_cast<std::size_t>(layer + 1) * width_;
    }

    /// Made for the first opaque face: the clouds have none.
    void fill() {
        const std::size_t borders = in_.topology.borders.size();
        const std::size_t layers = in_.layers;
        width_ = in_.columns + borders + 4;
        solid_.assign((layers + 2) * width_, 0);
        const auto solid = [&](std::uint8_t contents) {
            return static_cast<std::uint8_t>(is_solid(in_.kinds[contents]) ? 1 : 0);
        };
        const auto put = [&](const std::vector<std::uint8_t>& from, std::size_t row, std::size_t first) {
            std::ranges::transform(from, solid_.begin() + static_cast<std::ptrdiff_t>(row * width_ + first), solid);
        };
        put(in_.halo.below, 0, 0);
        put(in_.halo.sides_below, 0, in_.columns);
        put(in_.halo.above, layers + 1, 0);
        put(in_.halo.sides_above, layers + 1, in_.columns);
        for (std::uint32_t l = 0; l < in_.layers; ++l) {
            std::uint8_t* out = solid_.data() + (std::size_t{l} + 1) * width_;
            if (in_.flat[l]) {
                std::fill_n(out, in_.columns, solid(in_.at(l, 0)));
            } else {
                std::transform(in_.row(l), in_.row(l) + in_.columns, out, solid);
            }
            for (std::size_t i = 0; i < borders; ++i) out[in_.columns + i] = solid(in_.halo.sides[i * layers + l]);
        }
        for (const ChunkHalo::Beyond& beyond : in_.halo.beyond) {
            for (std::size_t l = 0; l < layers + 2; ++l) {
                solid_[l * width_ + in_.columns + borders + beyond.corner] = solid(beyond.contents[l]);
            }
        }
    }

    const MeshInput& in_;
    std::size_t width_ = 0;
    std::vector<std::uint8_t> solid_;
};

/// Layers all of one content, which are most.
std::vector<bool> flat_layers(const ChunkCells& cells, std::uint32_t columns, std::uint32_t layers) {
    std::vector<bool> flat(layers, true);
    if (cells.is_uniform()) return flat;
    for (std::uint32_t l = 0; l < layers; ++l) {
        const std::uint8_t* row = cells.cells.data() + std::size_t{l} * columns;
        flat[l] = std::all_of(row, row + columns, [&](std::uint8_t c) { return c == row[0]; });
    }
    return flat;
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

/// Is the chunk all one, and so around it, with nothing to show?
bool all_one(const ChunkCells& cells, const ChunkHalo& halo) {
    if (!cells.is_uniform()) return false;
    const auto same = [&](const std::vector<std::uint8_t>& v) {
        return std::all_of(v.begin(), v.end(), [&](std::uint8_t c) { return c == cells.uniform; });
    };
    return same(halo.above) && same(halo.below) && same(halo.sides);
}

/// Under and over the cells: caps, layer by layer (as the cells lie).
void add_caps(const MeshInput& in, FaceWriter& writer, Occluders& occluders) {
    for (std::uint32_t l = 0; l <= in.layers; ++l) {
        if (l > 0 && l < in.layers &&
            (in.cells.is_uniform() || (in.flat[l - 1] && in.flat[l] && in.at(l - 1, 0) == in.at(l, 0)))) {
            continue;
        }
        const double r = in.g.radii[l];
        for (std::uint32_t j = 0; j < in.columns; ++j) {
            // From the cell under the boundary to the one over it.
            std::optional<Face> f;
            bool closes = false;
            if (l == 0) {
                if (in.halo.below.empty()) continue;
                f = writer.between(in.at(0, j), in.halo.below[j], true);
                closes = !f;
                if (!f) f = in.closing(0, j);
                if (f) f->forward = !f->forward;  // ours is over it
            } else if (l == in.layers) {
                if (in.halo.above.empty()) continue;
                f = writer.between(in.at(l - 1, j), in.halo.above[j], true);
                closes = !f;
                if (!f) f = in.closing(l - 1, j);
            } else {
                f = writer.between(in.at(l - 1, j), in.at(l, j), false);
            }
            if (!f) continue;
            const std::uint8_t contents = f->forward ? in.marked(f->contents, std::int64_t{l} - 1, j) : f->contents;
            const bool occluded = !closes && is_solid(in.kinds[contents]);
            writer.cap(in.g.columns[j], l, r, f->forward, contents,
                       occluded ? occluders.cap(j, std::int64_t{l} - (f->forward ? 0 : 1)) : Occlusion{});
        }
    }
}

/// Walls between the columns of the chunk, each once, layer by layer.
void add_inner_walls(const MeshInput& in, FaceWriter& writer, Occluders& occluders) {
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
            if (row[j] == row[n]) continue;
            if (const auto f = writer.between(row[j], row[n], false)) {
                const auto [u, v] = in.g.columns[j].edge(e);
                writer.wall(wall_points(u, v, in.g.radii[l], in.g.radii[l + 1]), f->forward ? outs[i] : -outs[i],
                            f->contents,
                            is_solid(in.kinds[f->contents]) ? occluders.wall(j, e, l, f->forward) : Occlusion{});
            }
        }
    }
}

/// Walls on the chunk's edge and, `skirt_cells` down from the top of the
/// ground, the skirts, border by border.
void add_borders(const MeshInput& in, FaceWriter& writer, Occluders& occluders, const ContentKinds& kinds,
                 int skirt_cells) {
    const auto opaque = [&](std::uint8_t c) { return is_solid(kinds[c]); };
    const std::uint32_t layers = in.layers;
    for (std::size_t i = 0; i < in.topology.borders.size(); ++i) {
        const auto [j, e] = in.topology.borders[i];
        const auto [u, v] = in.g.columns[j].edge(e);
        const Vec3 out = outward(u, v);
        const auto side = [&](std::uint32_t l) { return in.halo.sides[i * layers + l]; };
        const auto wall = [&](std::uint32_t l) { return wall_points(u, v, in.g.radii[l], in.g.radii[l + 1]); };
        for (std::uint32_t l = 0; l < layers; ++l) {
            auto f = writer.between(in.at(l, j), side(l), true);
            const bool closes = !f;
            if (!f) f = in.closing(l, j);
            if (f) {
                if (!in.halo.steps.empty() && in.halo.steps[i * layers + l] != 0) {
                    writer.step(wall(l), f->forward ? out : -out, f->contents);
                } else {
                    const bool occluded = !closes && opaque(f->contents);
                    writer.wall(wall(l), f->forward ? out : -out, f->contents,
                                occluded ? occluders.wall(j, e, l, f->forward) : Occlusion{});
                }
            }
        }
        if (skirt_cells == 0) continue;
        for (std::uint32_t l = 0; l < layers; ++l) {
            const std::uint8_t over =
                l + 1 < layers ? in.at(l + 1, j) : (in.halo.above.empty() ? in.at(l, j) : in.halo.above[j]);
            if (!opaque(in.at(l, j)) || opaque(over) || in.leaves[in.at(l, j)]) continue;  // not the top of the ground
            // From the top of the ground down skirt_cells cells, at most to
            // the first layer.
            // A skirt looks as the top of the ground it hangs from: seen
            // aslant (from orbit, kilometres high) it is that ground a little
            // wider, not a dark wall along the chunk's edge.
            const std::int64_t lowest = std::max<std::int64_t>(0, std::int64_t{l} + 1 - skirt_cells);
            const std::uint8_t contents = in.marked(in.at(l, j), l, j);
            const double cell = in.g.radii[1] - in.g.radii[0];
            const Occlusion top = occluders.cap(j, std::int64_t{l} + 1);
            const std::uint8_t first = top[e], last = top[(std::size_t{e} + 1) % 4];
            for (std::int64_t k = l; k >= lowest; --k) {
                const auto layer = static_cast<std::uint32_t>(k);
                // Where the cell across is not opaque there is a wall already.
                if (!opaque(in.at(layer, j)) || !opaque(side(layer))) break;
                writer.skirt(wall(layer), out, contents, in.g.radii[l + 1], cell, {first, last, last, first});
            }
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
        along_ = (g.quad.at[1] - g.quad.at[0]).normalized();
        for (std::size_t j = 0; j < g.columns.size(); ++j) {
            const std::array<Vec3, 4>& dirs = g.columns[j].at;
            for (std::size_t k = 0; k < 4; ++k) {
                const T*& given = of[topology.corners[j][k]];
                if (given != nullptr) corners_.push_back({dot(dirs[k], along_), dirs[k], given});
                given = nullptr;
            }
        }
        std::ranges::sort(corners_, {}, &Corner::x);
        // The vertices are floats: at a corner, those nearer it than any other.
        apart_ = 0.1 * (g.columns[0].at[0] - g.columns[0].at[1]).length();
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

/// What 1 is of a coordinate of a normal packed in ten bits, from -1: 0 is one
/// of its values, for the normals along the axes to be exact.
constexpr double kHalfTenBits = 511.0;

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

std::uint32_t ChunkVertex::pack(const Vec3& n, std::uint8_t contents, std::uint8_t occlusion) noexcept {
    // Onto the octahedron |x| + |y| + |z| = 1, its lower half folded out.
    const double sum = std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
    double x = sum > 0.0 ? n.x / sum : 0.0, y = sum > 0.0 ? n.y / sum : 0.0;
    if (n.z < 0.0) {
        const double folded = (1.0 - std::abs(y)) * (x < 0.0 ? -1.0 : 1.0);
        y = (1.0 - std::abs(x)) * (y < 0.0 ? -1.0 : 1.0);
        x = folded;
    }
    const auto ten_bits = [](double v) {
        return static_cast<std::uint32_t>(std::lround((std::clamp(v, -1.0, 1.0) + 1.0) * kHalfTenBits));
    };
    const double length = n.length();
    const long under = length > 0.0 ? std::clamp(std::lround(1.0 / length - 1.0), 0L, long{kMostSkirtCells}) : 0L;
    return ten_bits(x) | ten_bits(y) << 10 | static_cast<std::uint32_t>(under) << 20 |
           std::uint32_t{std::min(occlusion, kMostOcclusion)} << 22 | std::uint32_t{contents} << 24;
}

Vec3 ChunkVertex::normal() const noexcept {
    const auto value = [this](int shift) { return static_cast<double>(packed >> shift & 0x3FFu) / kHalfTenBits - 1.0; };
    double x = value(0), y = value(10);
    const double z = 1.0 - std::abs(x) - std::abs(y);
    if (z < 0.0) {
        const double unfolded = (1.0 - std::abs(y)) * (x < 0.0 ? -1.0 : 1.0);
        y = (1.0 - std::abs(x)) * (y < 0.0 ? -1.0 : 1.0);
        x = unfolded;
    }
    return Vec3{x, y, z}.normalized() / (1.0 + static_cast<double>(packed >> 20 & 3u));
}

const ChunkTopology& chunk_topology(int column_depths) {
    if (column_depths < 0 || column_depths > kChunkColumnDepth || column_depths % 2 != 0) {
        throw std::invalid_argument("chunk_topology: column depths must be even, in [0, " +
                                    std::to_string(kChunkColumnDepth) + "]");
    }
    // All of them, made at the first call: safe across threads, and free
    // after it.
    static const std::array<ChunkTopology, kChunkColumnDepth / 2 + 1> made = [] {
        std::array<ChunkTopology, kChunkColumnDepth / 2 + 1> out;
        for (std::size_t half = 0; half < out.size(); ++half) out[half] = make_topology(2 * static_cast<int>(half));
        return out;
    }();
    return made[static_cast<std::size_t>(column_depths / 2)];
}

ChunkCell cell_across(const DeepBall& ball, const ChunkGeometry& g, std::uint32_t column, int edge) {
    require(ball.is_chunk(g.key) && column < g.key.columns() && edge >= 0 && edge < 4, "cell_across",
            "chunk, column or edge out of range");
    return across(g.key, column, 0, edge);
}

std::optional<ChunkCell> cell_beyond(const DeepBall& ball, const ChunkKey& key, int corner) {
    require(ball.is_chunk(key) && corner >= 0 && corner < 4, "cell_beyond", "chunk or corner out of range");
    const auto k = static_cast<std::uint32_t>(corner);
    const std::uint32_t column = corner_column(key.columns(), k);
    // Across the edge that begins at the corner, then across the next one
    // around it: there it is the end of the edge come in by.
    const int depth = key.cell_depth();
    const int bits = depth - key.quad_depth();
    const QuadAcross next = quad_across({key.base, (key.path << bits) | column}, depth, corner);
    const QuadPath there = quad_across(next.quad, depth, (next.edge + 1) % 4).quad;
    ChunkCell out{key, static_cast<std::uint32_t>(there.path & (key.columns() - 1))};
    out.key.base = there.base;
    out.key.path = there.path >> bits;
    if (out == across(key, column, 0, (corner + 3) % 4)) return std::nullopt;
    return out;
}

std::vector<ChunkKey> chunks_touching(const DeepBall& ball, const ChunkCell& cell) {
    const ChunkKey& key = cell.key;
    std::vector<ChunkKey> out{key};
    const auto add = [&](const ChunkKey& k) {
        if (std::ranges::find(out, k) == out.end()) out.push_back(k);
    };
    const std::uint32_t columns = key.columns();
    const std::uint32_t column = cell.local % columns;
    const ChunkTopology& topology = chunk_topology(key.cell_depth() - key.quad_depth());
    const std::array<std::int32_t, 4>& neighbours = topology.neighbours[column];
    for (std::size_t e = 0; e < 4; ++e) {
        if (neighbours[e] < 0) add(across(key, column, 0, static_cast<int>(e)).key);
    }
    if (out.size() > 1) {
        for (std::uint32_t k = 0; k < 4; ++k) {
            if (column != corner_column(columns, k)) continue;
            if (const auto beyond = cell_beyond(ball, key, static_cast<int>(k))) add(beyond->key);
        }
    }
    // And those over or under them, in its band.
    const auto [first, end] = ball.cell_shells(cell);
    const auto [band_first, band_end] = ball.band(key.depth);
    const std::uint32_t layer = cell.local / columns;
    const std::size_t beside = out.size();
    for (std::size_t i = 0; i < beside; ++i) {
        ChunkKey next = out[i];
        if (layer == 0 && first > band_first) {
            --next.group;
            out.push_back(next);
            ++next.group;
        }
        if (layer + 1 == kChunkLayers && end < band_end) {
            ++next.group;
            out.push_back(next);
        }
    }
    return out;
}

std::vector<ChunkCell> neighbour_cells(const DeepBall& ball, const ChunkCell& cell) {
    const DeepCellId first = ball.first_cell(cell);
    const ChunkKey& key = cell.key;
    const int level = key.level;
    const auto [band_first, band_end] = ball.band(key.depth);
    const std::uint32_t top = ball.cell_shells(cell).second;
    std::vector<ChunkCell> out;
    out.reserve(6);
    for (int e = 0; e < 4; ++e) out.push_back(across(key, cell.local % key.columns(), cell.local / key.columns(), e));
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
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
    const std::size_t count = std::size_t{columns} * layers;
    require(cells.key == g.key && (cells.is_uniform() || cells.cells.size() == count),
            "build_chunk_mesh", "the cells are not the chunk's");
    require((halo.above.empty() || halo.above.size() == columns) &&
                (halo.below.empty() || halo.below.size() == columns) &&
                halo.sides.size() == topology.borders.size() * layers &&
                (halo.steps.empty() || halo.steps.size() == halo.sides.size()),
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
    require(options.skirt_cells >= 0 && options.skirt_cells <= kMostSkirtCells, "build_chunk_mesh",
            "skirt_cells must be in [0, 3]");
    for (const std::vector<std::uint8_t>* of : {&halo.sides_above, &halo.sides_below}) {
        require(of->empty() || of->size() == topology.borders.size(), "build_chunk_mesh",
                "the cells over or under the sides are not of the chunk's borders");
    }
    require(std::ranges::all_of(halo.beyond,
                                [&](const ChunkHalo::Beyond& b) { return b.corner < 4 && b.contents.size() == layers + 2; }),
            "build_chunk_mesh", "the cells beyond the corners are not of the chunk's");
    require(options.sea_radius >= 0.0 && options.sea_cell_m >= 0.0 && options.sea_top >= 0.0, "build_chunk_mesh",
            "sea_radius, sea_cell_m and sea_top must be >= 0");
    require(options.sheltered.empty() || options.sheltered.size() == columns, "build_chunk_mesh",
            "the shelters are not of the chunk's columns");

    ChunkMesh mesh;
    mesh.key = g.key;
    mesh.origin = g.origin;
    if (all_one(cells, halo)) return mesh;
    if (!options.sheltered.empty() &&
        (cells.uniform >= kShelteredMark || Unmarked::needed(cells.cells) || Unmarked::needed(halo.above) ||
         Unmarked::needed(halo.below) || Unmarked::needed(halo.sides) || Unmarked::needed(halo.sides_above) ||
         Unmarked::needed(halo.sides_below) ||
         std::ranges::any_of(halo.beyond, [](const ChunkHalo::Beyond& b) { return Unmarked::needed(b.contents); }))) {
        const Unmarked unmarked(given_kinds);
        ChunkCells own = cells;
        ChunkHalo around = halo;
        own.uniform = unmarked.to[own.uniform];
        for (std::vector<std::uint8_t>* contents : {&own.cells, &around.above, &around.below, &around.sides,
                                                    &around.sides_above, &around.sides_below}) {
            unmarked.apply(*contents);
        }
        for (ChunkHalo::Beyond& beyond : around.beyond) unmarked.apply(beyond.contents);
        ChunkMeshOptions as = options;
        as.water = unmarked.to[as.water];
        as.sea_ice = unmarked.to[as.sea_ice];
        return build_chunk_mesh(g, own, around, given_kinds, as);
    }

    ContentKinds kinds = given_kinds;
    if (!options.sheltered.empty()) {
        // What is marked is as it was to the eye.
        std::copy_n(kinds.begin(), kShelteredContents, kinds.begin() + kShelteredMark);
    }

    const MeshInput in{g,       cells,  halo, topology, columns, layers, flat_layers(cells, columns, layers),
                       kinds, options.sheltered, options.leaves};
    // The walls face about as the chunk's edges do.
    const Vec3 up = g.origin.normalized();
    const Vec3 edge = outward(g.quad.at[0], g.quad.at[1]);
    const Vec3 ahead = (edge - up * dot(edge, up)).normalized();
    FaceWriter writer(mesh, kinds, up, ahead);
    Occluders occluders(in);
    add_caps(in, writer, occluders);
    writer.end_caps();
    add_inner_walls(in, writer, occluders);
    add_borders(in, writer, occluders, kinds, options.skirt_cells);
    writer.end_walls();
    level_waters(g, topology, halo.still, kinds, options, mesh);
    raise_beds(g, topology, halo.beds, kinds, mesh);
    lean_rivers(g, topology, halo.flows, options.water, mesh);
    mesh.vertices.shrink_to_fit();
    mesh.opaque.shrink_to_fit();
    mesh.translucent.shrink_to_fit();
    measure(mesh);
    return mesh;
}

}  // namespace sphorex
