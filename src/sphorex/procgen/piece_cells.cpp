// The cells of a piece, in phases: where it stands (Foot), the columns round
// it (Columns), what its parts put in them (PieceCells), and of that what
// hangs together from the ground.
#include "sphorex/procgen/ground_pieces.hpp"

#include "sphorex/random.hpp"
#include "triangles_near.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sphorex::procgen {

using terrain::DeepMaterial;
using namespace modelling;

namespace {

/// The corners of a cell within a solid, by bit, to its shape, if one holds
/// what lies between them.
std::optional<CellShape> shape_between(unsigned bottom, unsigned top) {
    if (bottom == 7) return top_shape(7u & ~top);
    if (top == 7) return shape_collapsing(7u & ~bottom, false);
    return std::nullopt;
}

/// Where a piece stands, a corner of the grid, and the cells of its level there.
struct Foot {
    const DeepBall* ball;
    DeepCellId under;  ///< the finest cell the place asked for is in
    int level;
    int depth;    ///< of the level's columns
    double cell;  ///< how thick the level's cells are (m)
    Vec3 up, east, north;
    std::uint32_t band_first, band_end;  ///< the shells of its band
    std::uint32_t ground;                ///< the boundary it is on, of the level's cells, from the band's first
    double base;                         ///< the radius there (m)

    /// The shell a boundary of the level's cells is under.
    [[nodiscard]] std::uint32_t shell_at(std::uint32_t i) const {
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(band_first + (std::uint64_t{i} << level), band_end));
    }
    [[nodiscard]] double radius_at(std::uint32_t i) const { return ball->boundary(shell_at(i)); }
};

/// The foot of a piece to stand at `place`: a corner of the triangle it is
/// in, on the boundary of the shells nearest to it. Of the finest cells the
/// corner at the right angle, across the longest edge, where the fewest
/// triangles meet; of coarser ones the nearest, so that the piece moves the
/// least.
Foot foot_at(const DeepBall& ball, const Vec3& place, int level) {
    const std::optional<DeepCellId> under = ball.locate(place);
    const double cell = std::ldexp(ball.shell_thickness(), level);
    if (!under || place.length() < 1e3 * cell) {
        throw std::invalid_argument("piece_cells: the foot must be in the ball, over its centre");
    }
    const int depth = under->depth - 2 * level;
    if (level < 0 || depth < 0) throw std::invalid_argument("piece_cells: no such level");

    const SphericalTri t = path_triangle(under->base, depth, under->path >> (2 * level));
    const std::array<Vec3, 3> c{t.a, t.b, t.c};
    std::size_t at_foot = 0;
    double best = -1e9;
    for (std::size_t k = 0; k < 3; ++k) {
        const double value = level == 0 ? (c[(k + 1) % 3] - c[(k + 2) % 3]).length()
                                        : -(c[k] - place.normalized()).length();
        if (value > best) {
            best = value;
            at_foot = k;
        }
    }
    const Vec3 up = c[at_foot].normalized();
    const Vec3 east = cross(std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, up).normalized();
    const auto [band_first, band_end] = ball.band(under->depth);
    Foot foot{.ball = &ball,
              .under = *under,
              .level = level,
              .depth = depth,
              .cell = cell,
              .up = up,
              .east = east,
              .north = cross(up, east),
              .band_first = band_first,
              .band_end = band_end,
              .ground = (under->shell - band_first) >> level,
              .base = 0.0};
    if (place.length() - foot.radius_at(foot.ground) > foot.radius_at(foot.ground + 1) - place.length()) ++foot.ground;
    foot.base = foot.radius_at(foot.ground);
    return foot;
}

struct Column {
    std::uint64_t path;
    std::uint8_t base;
    std::array<std::uint32_t, 3> at;  ///< its corners, in Columns::corners
    unsigned axis = 0;                ///< which of them is the foot's, by bit
    double drawn = 0.0;               ///< for the caps

    [[nodiscard]] bool has(std::uint32_t corner) const { return std::ranges::find(at, corner) != at.end(); }
};

/// The columns within reach of a foot, and their corners on the ground.
class Columns {
public:
    Columns(const Foot& foot, double reach, std::uint64_t seed) : cell_(foot.cell) {
        const std::vector<detail::PathTriangle> near_foot =
            detail::triangles_near(foot.up, (reach + 0.1 * cell_) / foot.base, foot.depth);
        all.reserve(near_foot.size());
        // To the millimetre: the same from each of the triangles that share
        // one. By where they are, in a table at least twice as large.
        using Flat = std::pair<std::int64_t, std::int64_t>;
        std::vector<std::pair<Flat, std::uint32_t>> table(std::bit_ceil(6 * near_foot.size() + 1), {{}, ~0u});
        const auto corner_of = [&](const Flat& flat) {
            std::size_t at = derive_seed(static_cast<std::uint64_t>(flat.first), static_cast<std::uint64_t>(flat.second));
            for (;; ++at) {
                auto& [key, index] = table[at & (table.size() - 1)];
                if (index == ~0u) {
                    key = flat;
                    index = static_cast<std::uint32_t>(corners.size());
                    corners.push_back({static_cast<double>(flat.first) * 1e-3, static_cast<double>(flat.second) * 1e-3, 0.0});
                }
                if (key == flat) return index;
            }
        };
        for (const detail::PathTriangle& near : near_foot) {
            Column column{near.path, near.base, {}, 0, 0.0};
            const std::array<Vec3, 3> at{near.tri.a, near.tri.b, near.tri.c};
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec3 d = (at[k] - foot.up) * foot.base;
                const Flat flat{std::llround(dot(d, foot.east) * 1e3), std::llround(dot(d, foot.north) * 1e3)};
                column.at[k] = corner_of(flat);
                if (corners[column.at[k]].length() < 0.05 * cell_) column.axis |= 1u << k;
            }
            column.drawn = Random(derive_seed(seed, near.path)).unit();
            all.push_back(column);
        }
        trunk = static_cast<std::size_t>(std::ranges::find_if(all, [](const Column& c) { return c.axis != 0; }) - all.begin());
    }

    [[nodiscard]] Vec3 middle(const Column& column) const {
        return (corners[column.at[0]] + corners[column.at[1]] + corners[column.at[2]]) * (1.0 / 3.0);
    }

    /// The column a place over the ground is in, or the nearest to it.
    [[nodiscard]] std::size_t column_at(const Vec3& p) const {
        std::size_t nearest = 0;
        double most = -kFar;
        for (std::size_t j = 0; j < all.size(); ++j) {
            const std::array<Vec3, 3> at{corners[all[j].at[0]], corners[all[j].at[1]], corners[all[j].at[2]]};
            if (std::abs(at[0].x - p.x) > 3.0 * cell_ || std::abs(at[0].y - p.y) > 3.0 * cell_) continue;
            const Vec3 centre = middle(all[j]);
            double in = kFar;  // from the nearest side
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec3 side = at[(k + 1) % 3] - at[k];
                const Vec3 n = Vec3{-side.y, side.x, 0.0}.normalized();
                in = std::min(in, dot(p - at[k], n) * (dot(centre - at[k], n) < 0.0 ? -1.0 : 1.0));
            }
            if (in > most) {
                most = in;
                nearest = j;
            }
        }
        return nearest;
    }

    // A stem of the finest cells stands round a corner where the right angles
    // of its triangles meet, as the foot. The next such corner is that across
    // the longest side of one of them: the two stems share that side, and the
    // cells from one to the other are slopes.

    /// The corner nearest to a place that a stem may stand round, if there is
    /// one near.
    [[nodiscard]] std::optional<std::uint32_t> stem_corner(const Vec3& p) const {
        std::optional<std::uint32_t> corner;
        double least = 1.5 * cell_;
        for (std::uint32_t i = 0; i < corners.size(); ++i) {
            const double off = (corners[i] - p).length();
            if (off < least && stands_at(i)) {
                least = off;
                corner = i;
            }
        }
        return corner;
    }

    /// Of a stem's corner and those next to it, the nearest to a place.
    [[nodiscard]] std::uint32_t next_corner(std::uint32_t from, const Vec3& to) const {
        std::uint32_t best_corner = from;
        double least = (corners[from] - to).length();
        if (least < 0.45 * cell_) return from;  // no other is nearer
        for (const Column& own : all) {
            if (!own.has(from)) continue;
            const std::size_t k = right_angle(own);
            if (own.at[k] != from) continue;
            const std::uint32_t a = own.at[(k + 1) % 3], b = own.at[(k + 2) % 3];
            for (const Column& other : all) {
                if (!other.has(a) || !other.has(b)) continue;
                const std::uint32_t apex = other.at[right_angle(other)];
                if (apex == from || apex == a || apex == b) continue;
                const double off = (corners[apex] - to).length();
                if (off < least && stands_at(apex)) {
                    least = off;
                    best_corner = apex;
                }
            }
        }
        return best_corner;
    }

    /// The corners of the columns round one (some of them twice).
    [[nodiscard]] std::vector<std::uint32_t> corners_round(std::uint32_t corner) const {
        std::vector<std::uint32_t> out;
        for (const Column& column : all) {
            if (column.has(corner)) out.insert(out.end(), column.at.begin(), column.at.end());
        }
        return out;
    }

    std::vector<Column> all;
    std::vector<Vec3> corners;
    /// In coarser cells a stem all around the foot would be too thick: it is
    /// this column alone (none of them, if none is at the foot).
    std::size_t trunk = 0;

private:
    /// Which of a column's corners is at its right angle.
    [[nodiscard]] std::size_t right_angle(const Column& column) const {
        std::size_t apex = 0;
        double longest = -1.0;
        for (std::size_t k = 0; k < 3; ++k) {
            const double side = (corners[column.at[(k + 1) % 3]] - corners[column.at[(k + 2) % 3]]).length();
            if (side > longest) {
                longest = side;
                apex = k;
            }
        }
        return apex;
    }
    /// Whether all the angles at a corner are right.
    [[nodiscard]] bool stands_at(std::uint32_t corner) const {
        return std::ranges::all_of(
            all, [&](const Column& column) { return !column.has(corner) || column.at[right_angle(column)] == corner; });
    }

    double cell_;
};

/// What the parts of a piece put in the cells of the columns, part by part.
class PieceCells {
public:
    /// In `layers` layers of cells (> 0), from the boundary `first` on.
    PieceCells(const Foot& foot, const Columns& columns, std::uint32_t first, std::uint32_t layers)
        : foot_(foot),
          columns_(columns),
          first_(first),
          layers_(layers),
          at_ground_(foot.ground - first),
          made_(columns.all.size() * layers),
          heights_(layers + 1),
          within_(columns.corners.size() * (layers + 1)),
          reached_(columns.corners.size()),
          trunk_at_(layers, columns.trunk) {
        for (std::uint32_t l = 0; l <= layers; ++l) heights_[l] = foot.radius_at(first + l) - foot.base;
    }

    void add(const Part& part) {
        if (foot_.level > 0 && part.path) {
            add_column_by_column(part);
            return;
        }
        Span span{0, layers_};
        if (part.solid || part.path) {
            std::ranges::fill(within_, std::uint8_t{0});
            std::ranges::fill(reached_, std::uint8_t{0});
            if (part.path) {
                if (!take_corners_along(part)) return;
            } else {
                span = take_corners_in(part);
            }
        }
        for (std::size_t j = 0; j < columns_.all.size(); ++j) fill_column(part, j, span);
    }

    /// In coarse cells the stem may end a cell short of its crown: it goes on
    /// up to it.
    void close_stem() {
        if (foot_.level == 0 || columns_.trunk == columns_.all.size()) return;
        const auto up_the_stem = [&](std::uint32_t l) -> Made& { return made_[trunk_at_[l] * layers_ + l]; };
        for (std::uint32_t l = 1; l + 1 < layers_; ++l) {
            if (up_the_stem(l).material == DeepMaterial::Air && up_the_stem(l - 1).material != DeepMaterial::Air &&
                up_the_stem(l + 1).material != DeepMaterial::Air) {
                up_the_stem(l) = {up_the_stem(l - 1).material, CellShape::Normal};
            }
        }
    }

    /// The cells that hang from the ground. Where a solid is thin, crumbs of
    /// it are left between the corners: what does not hang from it, cell by
    /// cell by their corners, goes.
    [[nodiscard]] std::vector<PieceCell> hanging_together() const {
        // The corners by boundary, then the ground.
        std::vector<std::uint32_t> to(within_.size() + 1);
        std::iota(to.begin(), to.end(), std::uint32_t{0});
        const auto root = [&](std::uint32_t i) {
            while (to[i] != i) i = to[i] = to[to[i]];
            return i;
        };
        const auto the_ground = static_cast<std::uint32_t>(within_.size());
        const auto corner_at = [&](const Column& column, std::size_t k, std::uint32_t l) {
            return static_cast<std::uint32_t>(column.at[k] * (layers_ + 1) + l);
        };
        for (std::size_t j = 0; j < columns_.all.size(); ++j) {
            const Column& column = columns_.all[j];
            for (std::uint32_t l = 0; l < layers_; ++l) {
                const Made& m = made_[j * layers_ + l];
                if (m.material == DeepMaterial::Air) continue;
                const CellHeights h = cell_heights(m.shape);
                const std::uint32_t one = corner_at(column, 0, l + h.bottom[0]);
                if (l <= at_ground_) to[root(one)] = root(the_ground);
                for (std::size_t k = 0; k < 3; ++k) {
                    to[root(corner_at(column, k, l + h.bottom[k]))] = root(one);
                    to[root(corner_at(column, k, l + h.top[k]))] = root(one);
                }
            }
        }
        std::vector<PieceCell> out;
        for (std::size_t j = 0; j < columns_.all.size(); ++j) {
            const Column& column = columns_.all[j];
            for (std::uint32_t l = 0; l < layers_; ++l) {
                const Made& m = made_[j * layers_ + l];
                if (m.material == DeepMaterial::Air) continue;
                if (root(corner_at(column, 0, l + cell_heights(m.shape).bottom[0])) != root(the_ground)) continue;
                out.push_back({{.path = column.path << (2 * foot_.level),
                                .shell = foot_.shell_at(first_ + l),
                                .base = column.base,
                                .depth = foot_.under.depth},
                               m.material,
                               m.shape});
            }
        }
        return out;
    }

private:
    struct Made {
        DeepMaterial material = DeepMaterial::Air;
        CellShape shape = CellShape::Normal;
        bool operator==(const Made&) const = default;
    };
    /// The layers with any of a part.
    struct Span {
        std::uint32_t from, to;
    };

    /// A stem in coarser cells: one column in each layer, that its path goes
    /// through.
    void add_column_by_column(const Part& part) {
        std::size_t j = 0;
        for (std::uint32_t l = 0; l < layers_; ++l) {
            const double z = std::max(0.0, 0.5 * (heights_[l] + heights_[l + 1]));
            if (l == 0 || z > 0.0) j = columns_.column_at(part.path(z));
            if (!part.fork) trunk_at_[l] = j;
            Made& there = made_[j * layers_ + l];
            if (std::max(0.0, heights_[l + 1]) > part.z1) continue;
            if (there.material != DeepMaterial::Air && there.shape == CellShape::Normal) continue;
            there = {part.material, CellShape::Normal};
        }
    }

    /// Takes the corners within a stem that bends, from the corner nearest to
    /// where it leaves the ground. False if there is none.
    bool take_corners_along(const Part& part) {
        const std::optional<std::uint32_t> start = columns_.stem_corner(part.path(0.0));
        if (!start) return false;
        std::uint32_t corner = *start;
        std::vector<std::uint32_t> around_it = columns_.corners_round(corner);
        for (std::uint32_t l = 0; l <= layers_ && heights_[l] <= part.z1; ++l) {
            if (l > at_ground_) {
                const std::uint32_t next = columns_.next_corner(corner, part.path(heights_[l]));
                if (next != corner) {
                    corner = next;
                    around_it = columns_.corners_round(corner);
                }
            }
            for (const std::uint32_t i : around_it) within_[i * (layers_ + 1) + l] = reached_[i] = 1;
        }
        return true;
    }

    /// Takes the corners within a solid, and gives the layers it is in. Only
    /// within its box: a tree is of many small solids.
    Span take_corners_in(const Part& part) {
        // Coarse cells are nearly as large as a crown: it takes the corners
        // just out of it too, not to fall between them.
        const double out_of = foot_.level == 0 ? 0.0 : foot_.level == 1 ? 0.1 * foot_.cell : 0.3 * foot_.cell;
        std::uint32_t lowest = at_ground_, highest = layers_ + 1;
        while (lowest < highest && !part.solid.may_hold_at(heights_[lowest], out_of)) ++lowest;
        while (highest > lowest && !part.solid.may_hold_at(heights_[highest - 1], out_of)) --highest;
        Span span{layers_, 0};
        for (std::size_t i = 0; i < columns_.corners.size(); ++i) {
            const Vec3& corner = columns_.corners[i];
            if (!part.solid.may_hold_over(corner.x, corner.y, out_of)) continue;
            std::uint8_t* in = &within_[i * (layers_ + 1)];
            for (std::uint32_t l = lowest; l < highest; ++l) {
                if (!part.solid.holds({corner.x, corner.y, heights_[l]}, out_of)) continue;
                in[l] = reached_[i] = 1;
                span.from = std::min(span.from, l);
                span.to = std::max(span.to, l + 1);
            }
            if (part.rooted && in[at_ground_] != 0) {
                std::fill(in, in + at_ground_, std::uint8_t{1});
                span.from = 0;
            }
        }
        if (span.from > 0) --span.from;
        span.to = std::min(span.to + 1, layers_);
        return span;
    }

    /// The corners of a column within an upright stem at a boundary, by bit.
    [[nodiscard]] unsigned stem_corners(const Part& part, std::size_t j, std::uint32_t l) const {
        double z = heights_[l];
        if (z < 0.0) {
            if (!part.rooted) return 0u;
            z = 0.0;
        }
        if (z >= part.z0 && z <= part.z1) return foot_.level == 0 || part.pointed || j == columns_.trunk ? 7u : 0u;
        return part.pointed && z > part.z1 && z <= part.z1 + foot_.cell ? columns_.all[j].axis : 0u;
    }

    /// Whether a column's run of cells of a part, up to `layer`, has a cap.
    [[nodiscard]] bool capped(const Part& part, const Column& column, std::uint32_t layer) const {
        if (!part.cap) return false;
        if (!part.cap_where) return column.drawn < part.cap_share;
        // At the column's middle, a little apart from its neighbours'.
        const Vec3 middle = columns_.middle(column);
        return part.cap_where({middle.x, middle.y, heights_[layer]}) + 0.25 * (column.drawn - 0.5) > 0.0;
    }

    /// Puts a part in a column's cells, by the corners of theirs within it.
    void fill_column(const Part& part, std::size_t j, Span span) {
        const Column& column = columns_.all[j];
        const bool by_corners = part.solid || part.path;
        if (by_corners ? (reached_[column.at[0]] | reached_[column.at[1]] | reached_[column.at[2]]) == 0
                       : column.axis == 0) {
            return;
        }
        const auto corners_in = [&](std::uint32_t l) {
            if (!by_corners) return stem_corners(part, j, l);
            unsigned in = 0;
            for (std::size_t k = 0; k < 3; ++k) in |= unsigned{within_[column.at[k] * (layers_ + 1) + l]} << k;
            return in;
        };
        unsigned bottom = corners_in(span.from);
        Made* last = nullptr;
        std::uint32_t last_layer = 0;
        const auto close = [&] {  // the air over a run of cells
            if (last != nullptr && capped(part, column, last_layer)) last->material = *part.cap;
            last = nullptr;
        };
        for (std::uint32_t l = span.from; l < span.to; ++l) {
            const unsigned top = corners_in(l + 1);
            std::optional<CellShape> shape = shape_between(bottom, top);
            // In coarse cells a flat crown may hold one boundary alone,
            // and no cell between two: it is the cell under it.
            if (foot_.level > 0 && part.solid && bottom == 0 && top == 7 && l + 2 <= layers_ && corners_in(l + 2) == 0) {
                shape = CellShape::Normal;
            }
            bottom = top;
            if (!shape) {
                close();
                continue;
            }
            const Made here{part.material, *shape};
            Made& there = made_[j * layers_ + l];
            // Of two parts in a cell, the one that fills more of it.
            if (there.material == DeepMaterial::Air || volume_share(*shape) > volume_share(there.shape)) there = here;
            last = there == here ? &there : nullptr;
            last_layer = l;
        }
        close();
    }

    const Foot& foot_;
    const Columns& columns_;
    std::uint32_t first_, layers_;
    std::uint32_t at_ground_;            ///< the foot's boundary, from first_
    std::vector<Made> made_;             ///< by column, then layer
    std::vector<double> heights_;        ///< of the boundaries, over the foot
    std::vector<std::uint8_t> within_;   ///< of a part, whether each corner is within it at each boundary
    std::vector<std::uint8_t> reached_;  ///< at any
    std::vector<std::size_t> trunk_at_;  ///< the stem's column in each layer of coarser cells
};

/// The parts of a piece in the cells of a level: in coarser ones its trunk
/// and boughs are one stem.
std::vector<Part> parts_at(const modelling::Piece& piece, int level) {
    std::vector<Part> parts = piece.parts;
    if (level == 0) return parts;
    std::erase_if(parts, [](const Part& part) { return part.inner; });
    const bool stem = piece.trunk > 0.0;
    const DeepMaterial wood = piece.parts.front().material;
    if (stem) parts.push_back(bent_stem(wood, piece.trunk, piece.path));
    if (level > 1) {
        std::erase_if(parts, [&](const Part& part) {
            return part.fork || (stem && part.solid && part.material == wood);
        });
    }
    return parts;
}

}  // namespace

std::vector<PieceCell> piece_cells(const DeepBall& ball, const modelling::Piece& piece, const Vec3& foot,
                                   std::uint64_t seed, int level) {
    if (!(piece.reach > 0.0 && piece.height > 0.0) || !std::isfinite(piece.reach) || !std::isfinite(piece.height)) {
        throw std::invalid_argument("piece_cells: the reach and the height of a piece must be > 0");
    }
    if (piece.parts.empty()) return {};
    const Foot stands = foot_at(ball, foot, level);

    const auto below = std::max<std::uint32_t>(2, static_cast<std::uint32_t>(std::ceil(kRootsM / stands.cell)));
    const auto above = static_cast<std::uint32_t>(std::ceil(piece.height / stands.cell)) + 1;
    const std::uint32_t first = stands.ground > below ? stands.ground - below : 0;
    const std::uint32_t end = std::min(stands.ground + above, (stands.band_end - stands.band_first) >> level);
    if (end <= first) return {};

    const Columns columns(stands, piece.reach, seed);
    PieceCells cells(stands, columns, first, end - first);
    for (const Part& part : parts_at(piece, level)) cells.add(part);
    cells.close_stem();
    return cells.hanging_together();
}

std::vector<PieceCell> piece_cells(const DeepBall& ball, PieceKind kind, const Vec3& foot, std::uint64_t seed,
                                   int level, std::optional<double> heading) {
    Random random(derive_seed(seed, static_cast<std::uint64_t>(kind)));
    return piece_cells(ball, piece_design(kind, random, heading), foot, seed, level);
}

}  // namespace sphorex::procgen
