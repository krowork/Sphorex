// The cells of a piece, in phases: where it stands (Foot), the columns round
// it (Columns), what its parts put in them (PieceCells), and of that what
// hangs together from the ground.
#include "sphorex/procgen/ground_pieces.hpp"

#include "sphorex/random.hpp"
#include "quads_near.hpp"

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

/// Of a cell's eight corners, how many are within a solid for it to be full:
/// fewer of a coarse one, nearly as large as a crown, or there would be none.
constexpr int full_at(int coarse) { return coarse == 0 ? 6 : 5; }

/// How coarse the cells of a level are for a piece: how many times they
/// double those of a stem's width, whatever the ball's finest are. Of a ball
/// of smaller cells than those, more than its finest level are 0.
int coarseness(double cell, int level) {
    return std::clamp(static_cast<int>(std::lround(std::log2(cell / kStemM))), 0, level);
}

/// Where a piece stands, the middle of a finest column, and the cells of its level there.
struct Foot {
    const DeepBall* ball;
    DeepCellId under;  ///< the finest cell the place asked for is in
    int level;
    int depth;    ///< of the level's columns
    QuadPath column;  ///< the one it stands in
    double cell;  ///< how thick the level's cells are (m)
    int coarse;   ///< coarseness() of them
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

/// The foot of a piece to stand at `place`: the middle of the finest column it
/// is in, for the piece to stay where it is from one level to the next, on the
/// boundary of the level's shells nearest to it.
Foot foot_at(const DeepBall& ball, const Vec3& place, int level) {
    const std::optional<DeepCellId> under = ball.locate(place);
    const double cell = std::ldexp(ball.shell_thickness(), level);
    if (!under || place.length() < 1e3 * cell) {
        throw std::invalid_argument("piece_cells: the foot must be in the ball, over its centre");
    }
    const int depth = under->depth - 2 * level;
    if (level < 0 || depth < 0) throw std::invalid_argument("piece_cells: no such level");

    const QuadPath column{under->base, under->path >> (2 * level)};
    const Vec3 up = path_quad(under->base, under->depth, under->path).middle();
    const Vec3 east = cross(std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, up).normalized();
    const auto [band_first, band_end] = ball.band(under->depth);
    Foot foot{.ball = &ball,
              .under = *under,
              .level = level,
              .depth = depth,
              .column = column,
              .cell = cell,
              .coarse = coarseness(cell, level),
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
    std::array<std::uint32_t, 4> at;  ///< its corners, in Columns::corners
    double drawn = 0.0;               ///< for the caps

    /// Do they share a side?
    [[nodiscard]] bool beside(const Column& other) const {
        return std::ranges::count_if(at, [&](std::uint32_t c) { return std::ranges::find(other.at, c) != other.at.end(); }) == 2;
    }
};

/// The columns within reach of a foot, and their corners on the ground.
class Columns {
public:
    Columns(const Foot& foot, double reach, std::uint64_t seed) : cell_(foot.cell) {
        const std::vector<detail::NearQuad> near_foot =
            detail::quads_near(foot.up, (reach + 0.1 * cell_) / foot.base, foot.depth);
        all.reserve(near_foot.size());
        // To the millimetre: the same from each of the columns that share
        // one. By where they are, in a table at least twice as large.
        using Flat = std::pair<std::int64_t, std::int64_t>;
        std::vector<std::pair<Flat, std::uint32_t>> table(std::bit_ceil(8 * near_foot.size() + 1), {{}, ~0u});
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
        for (const detail::NearQuad& near : near_foot) {
            Column column{near.path, near.base, {}, 0.0};
            for (std::size_t k = 0; k < 4; ++k) {
                const Vec3 d = (near.quad.at[k] - foot.up) * foot.base;
                const Flat flat{std::llround(dot(d, foot.east) * 1e3), std::llround(dot(d, foot.north) * 1e3)};
                column.at[k] = corner_of(flat);
            }
            column.drawn = Random(derive_seed(seed, near.path)).unit();
            all.push_back(column);
        }
        trunk = static_cast<std::size_t>(std::ranges::find_if(all, [&](const Column& c) { return QuadPath{c.base, c.path} == foot.column; }) - all.begin());
    }

    [[nodiscard]] Vec3 middle(const Column& column) const {
        return (corners[column.at[0]] + corners[column.at[1]] + corners[column.at[2]] + corners[column.at[3]]) * 0.25;
    }

    /// The columns a stem round a place takes besides the one it is in: those
    /// whose middle is within a round of its width.
    void around_stem(const Vec3& p, std::vector<std::size_t>& out) const {
        out.clear();
        const double r = kStemM / std::sqrt(std::numbers::pi);  // as large as a square that wide
        for (std::size_t j = 0; j < all.size(); ++j) {
            const Vec3& corner = corners[all[j].at[0]];
            if (std::abs(corner.x - p.x) > r + 2.0 * cell_ || std::abs(corner.y - p.y) > r + 2.0 * cell_) continue;
            const Vec3 off = middle(all[j]) - p;
            if (std::hypot(off.x, off.y) < r) out.push_back(j);
        }
    }

    /// The column a place over the ground is in, or the nearest to it.
    [[nodiscard]] std::size_t column_at(const Vec3& p) const {
        std::size_t nearest = 0;
        double most = -kFar;
        for (std::size_t j = 0; j < all.size(); ++j) {
            const std::array<Vec3, 4> at{corners[all[j].at[0]], corners[all[j].at[1]], corners[all[j].at[2]],
                                         corners[all[j].at[3]]};
            if (std::abs(at[0].x - p.x) > 3.0 * cell_ || std::abs(at[0].y - p.y) > 3.0 * cell_) continue;
            const Vec3 centre = middle(all[j]);
            double in = kFar;  // from the nearest side
            for (std::size_t k = 0; k < 4; ++k) {
                const Vec3 side = at[(k + 1) % 4] - at[k];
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

    /// Of the columns beside one, the nearest to another: itself, if none is
    /// nearer.
    [[nodiscard]] std::size_t next_to(std::size_t from, std::size_t to) const {
        const Vec3 there = middle(all[to]);
        std::size_t best = from;
        double least = (middle(all[from]) - there).length();
        for (std::size_t j = 0; j < all.size(); ++j) {
            const double off = (middle(all[j]) - there).length();
            if (off < least && all[j].beside(all[from])) {
                least = off;
                best = j;
            }
        }
        return best;
    }

    std::vector<Column> all;
    std::vector<Vec3> corners;
    /// The column the foot is in: a stem's.
    std::size_t trunk = 0;

private:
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
        if (thin()) columns.around_stem({}, upright_);
    }

    void add(const Part& part) {
        if (part.path) {
            add_column_by_column(part);
            return;
        }
        Span span{0, layers_};
        if (part.solid) {
            std::ranges::fill(within_, std::uint8_t{0});
            std::ranges::fill(reached_, std::uint8_t{0});
            span = take_corners_in(part);
        } else {
            for (const std::size_t j : upright_) {
                if (j != columns_.trunk) fill_column(part, j, span);
            }
            if (columns_.trunk < columns_.all.size()) fill_column(part, columns_.trunk, span);
            return;
        }
        for (std::size_t j = 0; j < columns_.all.size(); ++j) fill_column(part, j, span);
    }

    /// In coarse cells the stem may end a cell short of its crown: it goes on
    /// up to it.
    void close_stem() {
        if (foot_.coarse == 0 || columns_.trunk == columns_.all.size()) return;
        const auto up_the_stem = [&](std::uint32_t l) -> Made& { return made_[trunk_at_[l] * layers_ + l]; };
        for (std::uint32_t l = 1; l + 1 < layers_; ++l) {
            if (up_the_stem(l).material == DeepMaterial::Air && up_the_stem(l - 1).material != DeepMaterial::Air &&
                up_the_stem(l + 1).material != DeepMaterial::Air) {
                up_the_stem(l) = {up_the_stem(l - 1).material, kWhole};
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
                const std::uint32_t one = corner_at(column, 0, l);
                if (l <= at_ground_) to[root(one)] = root(the_ground);
                for (std::size_t k = 0; k < 4; ++k) {
                    to[root(corner_at(column, k, l))] = root(one);
                    to[root(corner_at(column, k, l + 1))] = root(one);
                }
            }
        }
        std::vector<PieceCell> out;
        for (std::size_t j = 0; j < columns_.all.size(); ++j) {
            const Column& column = columns_.all[j];
            for (std::uint32_t l = 0; l < layers_; ++l) {
                const Made& m = made_[j * layers_ + l];
                if (m.material == DeepMaterial::Air) continue;
                if (root(corner_at(column, 0, l)) != root(the_ground)) continue;
                out.push_back({{.path = column.path << (2 * foot_.level),
                                .shell = foot_.shell_at(first_ + l),
                                .base = column.base,
                                .depth = foot_.under.depth},
                               m.material});
            }
        }
        return out;
    }

private:
    static constexpr int kWhole = 8;
    static constexpr unsigned kAll = 15;  ///< the corners of a column at a boundary, by bit
    struct Made {
        DeepMaterial material = DeepMaterial::Air;
        int corners = 0;  ///< of the cell's, within the part it is of
        bool operator==(const Made&) const = default;
    };
    /// The layers with any of a part.
    struct Span {
        std::uint32_t from, to;
    };

    /// Are the cells thinner than a stem, which is then of several side by side?
    [[nodiscard]] bool thin() const { return foot_.cell < 0.8 * kStemM; }

    /// A stem that bends: one column in each layer, that its path goes through.
    /// Of the finest cells, where it goes on to the next there are cells of
    /// both, side by side, for it to be of one piece.
    void add_column_by_column(const Part& part) {
        const auto put = [&](std::size_t j, std::uint32_t l) {
            Made& there = made_[j * layers_ + l];
            if (there.material != DeepMaterial::Air && there.corners == kWhole) return;
            there = {part.material, kWhole};
        };
        std::size_t j = 0;
        std::vector<std::size_t> round;
        for (std::uint32_t l = 0; l < layers_; ++l) {
            const double z = std::max(0.0, 0.5 * (heights_[l] + heights_[l + 1]));
            const bool within = std::max(0.0, heights_[l + 1]) <= part.z1;
            if (l == 0 || z > 0.0) {
                const Vec3 middle = part.path(z);
                const std::size_t to = columns_.column_at(middle);
                if (thin()) columns_.around_stem(middle, round);
                while (l > 0 && foot_.coarse == 0 && within && j != to) {
                    put(j, l);
                    const std::size_t next = columns_.next_to(j, to);
                    if (next == j) break;
                    j = next;
                }
                j = to;
            }
            if (!part.fork) trunk_at_[l] = j;
            if (!within) continue;
            put(j, l);
            for (const std::size_t beside : round) put(beside, l);
        }
    }

    /// Takes the corners within a solid, and gives the layers it is in. Only
    /// within its box: a tree is of many small solids.
    Span take_corners_in(const Part& part) {
        // Coarse cells are nearly as large as a crown: it takes the corners
        // just out of it too, not to fall between them.
        const double out_of = foot_.coarse == 0 ? 0.0 : foot_.coarse == 1 ? 0.1 * foot_.cell : 0.3 * foot_.cell;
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

    /// The corners of a column of an upright stem within it at a boundary.
    [[nodiscard]] unsigned stem_corners(const Part& part, std::uint32_t l) const {
        const double z = heights_[l];
        if (z < 0.0) return part.rooted && part.z0 <= 0.0 ? kAll : 0u;
        // Between the boundaries nearest to its ends.
        const double half = 0.5 * foot_.cell;
        return z > part.z0 - half && z <= part.z1 + half ? kAll : 0u;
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
        const bool by_corners = static_cast<bool>(part.solid);
        if (by_corners && std::ranges::none_of(column.at, [&](std::uint32_t c) { return reached_[c] != 0; })) return;
        const auto corners_in = [&](std::uint32_t l) {
            if (!by_corners) return stem_corners(part, l);
            unsigned in = 0;
            for (std::size_t k = 0; k < 4; ++k) in |= unsigned{within_[column.at[k] * (layers_ + 1) + l]} << k;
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
            int within = std::popcount(bottom) + std::popcount(top);
            // In coarse cells a flat crown may hold one boundary alone,
            // and no cell between two: it is the cell under it.
            if (foot_.coarse > 0 && part.solid && bottom == 0 && top == kAll && l + 2 <= layers_ && corners_in(l + 2) == 0) {
                within = kWhole;
            }
            bottom = top;
            if (within < full_at(foot_.coarse)) {
                close();
                continue;
            }
            const Made here{part.material, within};
            Made& there = made_[j * layers_ + l];
            // Of two parts in a cell, the one that fills more of it.
            if (there.material == DeepMaterial::Air || within > there.corners) there = here;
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
    std::vector<std::size_t> upright_;   ///< the columns of an upright stem, besides the foot's, if thin()
    std::vector<std::size_t> trunk_at_;  ///< the stem's column in each layer of coarser cells
};

/// The parts of a piece in cells so coarse (coarseness()): in coarser ones its
/// trunk and boughs are one stem.
std::vector<Part> parts_at(const modelling::Piece& piece, int coarse) {
    std::vector<Part> parts = piece.parts;
    if (coarse == 0) return parts;
    std::erase_if(parts, [](const Part& part) { return part.inner; });
    const bool stem = piece.trunk > 0.0;
    const DeepMaterial wood = piece.parts.front().material;
    if (stem) parts.push_back(bent_stem(wood, piece.trunk, piece.path));
    if (coarse > 1) {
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
    for (const Part& part : parts_at(piece, stands.coarse)) cells.add(part);
    cells.close_stem();
    return cells.hanging_together();
}

std::vector<PieceCell> piece_cells(const DeepBall& ball, PieceKind kind, const Vec3& foot, std::uint64_t seed,
                                   int level, std::optional<double> heading) {
    Random random(derive_seed(seed, static_cast<std::uint64_t>(kind)));
    return piece_cells(ball, piece_design(kind, random, heading), foot, seed, level);
}

}  // namespace sphorex::procgen
