// The cells of a piece, in phases: where it stands (Foot), the columns round
// it (Columns), what its parts put in them (PieceCells), and of that what
// hangs together from the ground.
#include "sphorex/procgen/ground_pieces.hpp"

#include "sphorex/random.hpp"
#include "sphorex/terrain/memory_limits.hpp"
#include "quads_near.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <numeric>
#include <optional>
#include <span>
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
        // The columns round each corner, in their order.
        round_from_.assign(corners.size() + 1, 0);
        for (const Column& column : all) {
            for (const std::uint32_t c : column.at) ++round_from_[c + 1];
        }
        std::partial_sum(round_from_.begin(), round_from_.end(), round_from_.begin());
        round_.resize(round_from_.back());
        std::vector<std::uint32_t> next(round_from_.begin(), round_from_.end() - 1);
        for (std::size_t j = 0; j < all.size(); ++j) {
            for (const std::uint32_t c : all[j].at) round_[next[c]++] = static_cast<std::uint32_t>(j);
        }
        sort_in_squares(reach);
        trunk = static_cast<std::size_t>(std::ranges::find_if(all, [&](const Column& c) { return QuadPath{c.base, c.path} == foot.column; }) - all.begin());
    }

    [[nodiscard]] Vec3 middle(const Column& column) const {
        return (corners[column.at[0]] + corners[column.at[1]] + corners[column.at[2]] + corners[column.at[3]]) * 0.25;
    }

    /// The columns that have a corner.
    [[nodiscard]] std::span<const std::uint32_t> round(std::uint32_t corner) const {
        return std::span(round_).subspan(round_from_[corner], round_from_[corner + 1] - round_from_[corner]);
    }

    /// The columns a stem round a place takes besides the one it is in: those
    /// whose middle is within a round of its width.
    void around_stem(const Vec3& p, std::vector<std::size_t>& out) const {
        out.clear();
        const double r = kStemM / std::sqrt(std::numbers::pi);  // as large as a square that wide
        each_near(p, r + 2.0 * cell_, [&](std::size_t j) {
            const Vec3 off = middle(all[j]) - p;
            if (std::hypot(off.x, off.y) < r) out.push_back(j);
        });
    }

    /// The column a place over the ground is in, or the nearest to it.
    [[nodiscard]] std::size_t column_at(const Vec3& p) const {
        std::size_t nearest = 0;
        double most = -kFar;
        each_near(p, 3.0 * cell_, [&](std::size_t j) {
            const std::array<Vec3, 4> at{corners[all[j].at[0]], corners[all[j].at[1]], corners[all[j].at[2]],
                                         corners[all[j].at[3]]};
            const Vec3 centre = middle(all[j]);
            double in = kFar;  // from the nearest side
            for (std::size_t k = 0; k < 4; ++k) {
                const Vec3 side = at[(k + 1) % 4] - at[k];
                const Vec3 n = Vec3{-side.y, side.x, 0.0}.normalized();
                in = std::min(in, dot(p - at[k], n) * (dot(centre - at[k], n) < 0.0 ? -1.0 : 1.0));
            }
            // Of two alike, the first.
            if (in > most || (in == most && j < nearest)) {
                most = in;
                nearest = j;
            }
        });
        return nearest;
    }

    /// Of the columns beside one, the nearest to another: itself, if none is
    /// nearer.
    [[nodiscard]] std::size_t next_to(std::size_t from, std::size_t to) const {
        const Vec3 there = middle(all[to]);
        std::size_t best = from;
        double least = (middle(all[from]) - there).length();
        for (const std::uint32_t corner : all[from].at) {
            for (const std::uint32_t j : round(corner)) {
                if (!all[j].beside(all[from])) continue;
                const double off = (middle(all[j]) - there).length();
                // Of two alike, the first.
                if (off < least || (off == least && best != from && j < best)) {
                    least = off;
                    best = j;
                }
            }
        }
        return best;
    }

    std::vector<Column> all;
    std::vector<Vec3> corners;
    /// The column the foot is in: a stem's.
    std::size_t trunk = 0;

private:
    /// Sorts the columns by the square of the ground their first corner is in,
    /// kSquareCells wide, for each_near() to look at few.
    void sort_in_squares(double reach) {
        half_ = reach + 4.0 * cell_;
        across_ = static_cast<std::size_t>(2.0 * half_ / (kSquareCells * cell_)) + 1;
        std::vector<std::uint32_t> square(all.size());
        square_from_.assign(across_ * across_ + 1, 0);
        for (std::size_t j = 0; j < all.size(); ++j) {
            const Vec3& corner = corners[all[j].at[0]];
            square[j] = static_cast<std::uint32_t>(square_of(corner.x) * across_ + square_of(corner.y));
            ++square_from_[square[j] + 1];
        }
        std::partial_sum(square_from_.begin(), square_from_.end(), square_from_.begin());
        in_squares_.resize(all.size());
        std::vector<std::uint32_t> next(square_from_.begin(), square_from_.end() - 1);
        for (std::size_t j = 0; j < all.size(); ++j) in_squares_[next[square[j]]++] = static_cast<std::uint32_t>(j);
    }
    /// The row of squares a coordinate is in; out of them, the last one that way.
    [[nodiscard]] std::size_t square_of(double x) const {
        const double at = (x + half_) / (kSquareCells * cell_);
        return static_cast<std::size_t>(std::clamp(at, 0.0, static_cast<double>(across_ - 1)));
    }
    /// Calls `visit` with each column whose first corner is no farther than
    /// `within` from a place, along both axes.
    template <class Visit>
    void each_near(const Vec3& p, double within, Visit&& visit) const {
        for (std::size_t x = square_of(p.x - within); x <= square_of(p.x + within); ++x) {
            for (std::size_t y = square_of(p.y - within); y <= square_of(p.y + within); ++y) {
                const std::size_t square = x * across_ + y;
                for (std::uint32_t i = square_from_[square]; i < square_from_[square + 1]; ++i) {
                    const std::size_t j = in_squares_[i];
                    const Vec3& corner = corners[all[j].at[0]];
                    if (std::abs(corner.x - p.x) > within || std::abs(corner.y - p.y) > within) continue;
                    visit(j);
                }
            }
        }
    }

    static constexpr double kSquareCells = 4.0;
    double cell_;
    double half_ = 0.0;        ///< the squares go this far to each side of the foot (m)
    std::size_t across_ = 1;   ///< squares to a side
    std::vector<std::uint32_t> square_from_, in_squares_;
    std::vector<std::uint32_t> round_from_, round_;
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
            // Only where the last solid was: a tree is of many small ones.
            for (const std::uint32_t c : touched_) {
                std::fill_n(&within_[std::size_t{c} * (layers_ + 1)], layers_ + 1, std::uint8_t{0});
                reached_[c] = 0;
            }
            touched_.clear();
            span = take_corners_in(part);
            // The columns round the corners it took, each once: at the first
            // of its corners taken.
            for (const std::uint32_t c : touched_) {
                for (const std::uint32_t j : columns_.round(c)) {
                    const auto& at = columns_.all[j].at;
                    if (*std::ranges::find_if(at, [&](std::uint32_t k) { return reached_[k] != 0; }) == c) {
                        fill_column(part, j, span);
                    }
                }
            }
        } else {
            for (const std::size_t j : upright_) {
                if (j != columns_.trunk) fill_column(part, j, span);
            }
            if (columns_.trunk < columns_.all.size()) fill_column(part, columns_.trunk, span);
        }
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

    /// Leaves of the crowns a shell of leaves, and in it gaps, at the same
    /// places at every level; and as few leaves more as join all of it to the
    /// wood by the sides of cells, for a tree cut down to take all its leaves
    /// with it (terrain::CellFall).
    void open_leaves(std::uint64_t seed) {
        const std::size_t count = columns_.all.size();
        constexpr std::size_t kNone = ~std::size_t{0};
        std::vector<std::array<std::size_t, 4>> across(count, {kNone, kNone, kNone, kNone});
        for (std::size_t j = 0; j < count; ++j) {
            for (std::size_t k = 0; k < 4; ++k) {
                const std::uint32_t a = columns_.all[j].at[k], b = columns_.all[j].at[(k + 1) % 4];
                for (const std::uint32_t other : columns_.round(a)) {
                    if (other != j && std::ranges::find(columns_.all[other].at, b) != columns_.all[other].at.end()) {
                        across[j][k] = other;
                    }
                }
            }
        }
        // The cells that share a side with one, or kNone out of the piece.
        const auto beside = [&](std::size_t i) {
            const std::size_t j = i / layers_, l = i % layers_;
            std::array<std::size_t, 6> out{};
            for (std::size_t k = 0; k < 4; ++k) out[k] = across[j][k] == kNone ? kNone : across[j][k] * layers_ + l;
            out[4] = l == 0 ? kNone : i - 1;
            out[5] = l + 1 == layers_ ? kNone : i + 1;
            return out;
        };
        const auto leaves = [&](std::size_t i) { return terrain::is_foliage(made_[i].material); };
        const auto air = [&](std::size_t i) { return i == kNone || made_[i].material == DeepMaterial::Air; };

        const auto snow = [&](std::size_t i) { return i != kNone && made_[i].material == DeepMaterial::Snow; };
        const auto wood = [&](std::size_t i) { return !air(i) && !leaves(i) && !snow(i); };
        std::vector<std::size_t> crown;
        for (std::size_t i = 0; i < made_.size(); ++i) {
            if (leaves(i)) crown.push_back(i);
        }

        // How many cells deep each is, up to the shell's thickness; the rest 0.
        const auto thick = static_cast<std::uint8_t>(std::max(1L, std::lround(kLeavesM / foot_.cell)));
        std::vector<std::uint8_t> deep(made_.size(), 0);
        for (std::uint8_t d = 1; d <= thick; ++d) {
            for (const std::size_t i : crown) {
                if (deep[i] == 0 && std::ranges::any_of(beside(i), [&](std::size_t other) {
                        return d == 1 ? air(other) : other != kNone && deep[other] == d - 1;
                    })) {
                    deep[i] = d;
                }
            }
        }

        // The shell but its gaps, and what the snow lies on.
        std::vector<std::uint8_t> kept(made_.size(), 0);
        for (const std::size_t i : crown) {
            const std::size_t l = i % layers_;
            if (snow(beside(i)[5])) {
                kept[i] = 1;
            } else if (deep[i] != 0) {
                const Vec3 middle = columns_.middle(columns_.all[i / layers_]);
                kept[i] = gap_noise({middle.x, middle.y, 0.5 * (heights_[l] + heights_[l + 1])}, seed) > kGapsUnder;
            }
        }

        // From each leaf the way back to the wood with the fewest more to keep
        // (`more`). Of those that touch the wood only by an edge or a corner,
        // as some crowns do, one holds the others, its way back to itself. Any
        // others, as those of the bushes, stay as they are.
        std::vector<std::size_t> from(made_.size(), kNone);
        std::vector<std::uint32_t> more(made_.size(), ~0u);
        std::deque<std::size_t> todo;
        const auto reach = [&](std::size_t i, std::size_t by, std::uint32_t so_far) {
            const std::uint32_t with = so_far + (kept[i] != 0 ? 0 : 1);
            if (with >= more[i]) return;
            more[i] = with;
            from[i] = by;
            if (kept[i] != 0) todo.push_front(i);
            else todo.push_back(i);
        };
        const auto follow = [&] {
            while (!todo.empty()) {
                const std::size_t i = todo.front();
                todo.pop_front();
                for (const std::size_t other : beside(i)) {
                    if (other != kNone && leaves(other)) reach(other, i, more[i]);
                }
            }
        };
        std::vector<std::uint8_t> wood_at(columns_.corners.size() * (layers_ + 1), 0);
        const auto corners_of = [&](std::size_t i) {
            std::array<std::size_t, 8> out{};
            for (std::size_t k = 0; k < 8; ++k) {
                out[k] = columns_.all[i / layers_].at[k % 4] * std::size_t{layers_ + 1} + i % layers_ + k / 4;
            }
            return out;
        };
        for (std::size_t i = 0; i < made_.size(); ++i) {
            if (!wood(i)) continue;
            for (const std::size_t c : corners_of(i)) wood_at[c] = 1;
            for (const std::size_t other : beside(i)) {
                if (other != kNone && leaves(other)) reach(other, i, 0);
            }
        }
        follow();
        for (const std::size_t i : crown) {
            if (from[i] != kNone) continue;
            if (std::ranges::none_of(corners_of(i), [&](std::size_t c) { return wood_at[c] != 0; })) continue;
            reach(i, i, 0);
            follow();
        }

        std::vector<std::uint8_t> held(made_.size(), 0);
        for (const std::size_t i : crown) {
            if (kept[i] == 0) continue;
            for (std::size_t at = i; at != kNone && leaves(at) && held[at] == 0; at = from[at]) held[at] = 1;
        }
        for (const std::size_t i : crown) {
            if (held[i] == 0 && from[i] != kNone) made_[i] = {};
        }
    }

    /// The cells that hang from the ground. Where a solid is thin, crumbs of
    /// it are left between the corners: what does not hang from it, cell by
    /// cell by their corners, goes.
    [[nodiscard]] std::vector<PieceCell> hanging_together() const {
        // The layers of each column with anything, and of each corner those
        // its columns have: only these are numbered, by corner and boundary,
        // then the ground.
        std::vector<Span> spans(columns_.all.size(), {layers_, 0});
        std::vector<Span> of_corner(columns_.corners.size(), {layers_ + 1, 0});
        for (std::size_t j = 0; j < spans.size(); ++j) {
            const Made* made = &made_[j * layers_];
            Span& span = spans[j];
            for (std::uint32_t l = 0; l < layers_; ++l) {
                if (made[l].material == DeepMaterial::Air) continue;
                span.from = std::min(span.from, l);
                span.to = l + 1;
            }
            if (span.from >= span.to) continue;
            for (const std::uint32_t c : columns_.all[j].at) {
                of_corner[c].from = std::min(of_corner[c].from, span.from);
                of_corner[c].to = std::max(of_corner[c].to, span.to + 1);
            }
        }
        std::vector<std::uint32_t> first_of(of_corner.size());
        std::uint32_t numbered = 0;
        for (std::size_t c = 0; c < of_corner.size(); ++c) {
            first_of[c] = numbered;
            if (of_corner[c].from < of_corner[c].to) numbered += of_corner[c].to - of_corner[c].from;
        }
        std::vector<std::uint32_t> to(std::size_t{numbered} + 1);
        std::iota(to.begin(), to.end(), std::uint32_t{0});
        const auto root = [&](std::uint32_t i) {
            while (to[i] != i) i = to[i] = to[to[i]];
            return i;
        };
        const std::uint32_t the_ground = numbered;
        const auto corner_at = [&](const Column& column, std::size_t k, std::uint32_t l) {
            const std::uint32_t c = column.at[k];
            return first_of[c] + (l - of_corner[c].from);
        };
        for (std::size_t j = 0; j < columns_.all.size(); ++j) {
            const Column& column = columns_.all[j];
            for (std::uint32_t l = spans[j].from; l < spans[j].to; ++l) {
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
            for (std::uint32_t l = spans[j].from; l < spans[j].to; ++l) {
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
    static constexpr double kLeavesM = 0.35;    ///< how thick the shell of a hollow crown is
    static constexpr double kGapM = 0.65;       ///< the size of its gaps
    static constexpr double kGapsUnder = 0.42;  ///< of gap_noise(): some third of the shell

    /// From 0 to 1, smooth, by chance at the points of a lattice kGapM apart.
    [[nodiscard]] static double gap_noise(const Vec3& p, std::uint64_t seed) {
        const Vec3 q = p * (1.0 / kGapM);
        const Vec3 from{std::floor(q.x), std::floor(q.y), std::floor(q.z)};
        const Vec3 t = q - from;
        double out = 0.0;
        for (unsigned k = 0; k < 8; ++k) {
            std::uint64_t at = derive_seed(seed, 77);
            double share = 1.0;
            const std::array<std::pair<double, double>, 3> axes{{{from.x, t.x}, {from.y, t.y}, {from.z, t.z}}};
            for (unsigned a = 0; a < 3; ++a) {
                const bool far = (k >> a & 1u) != 0;
                at = derive_seed(at, static_cast<std::uint64_t>(static_cast<std::int64_t>(axes[a].first) + (far ? 1 : 0)));
                share *= far ? axes[a].second : 1.0 - axes[a].second;
            }
            out += share * Random(at).unit();
        }
        return out;
    }
    static constexpr unsigned kAll = 15;  ///< the corners of a column at a boundary, by bit
    struct Made {
        DeepMaterial material = DeepMaterial::Air;
        std::uint8_t corners = 0;  ///< of the cell's, within the part it is of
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
            if (reached_[i] != 0) touched_.push_back(static_cast<std::uint32_t>(i));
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
            const Made here{part.material, static_cast<std::uint8_t>(within)};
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
    std::vector<std::uint32_t> touched_;  ///< the corners reached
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

/// The memory that pieces take while they are made, on all the threads: that
/// of a giant tree in cells of 8 cm is hundreds of MiB, and one on each thread
/// would be more than all that is kept. Each waits for its share.
class Workshop {
public:
    explicit Workshop(std::uint64_t bytes) : room_(bytes) {}

    /// Its share, from when it is there until it goes.
    class Share {
    public:
        /// One that is larger than all the room waits to be alone.
        Share(Workshop& of, std::uint64_t bytes) : of_(of), bytes_(std::min(bytes, of.room_)) {
            std::unique_lock<std::mutex> lock(of_.mutex_);
            of_.freed_.wait(lock, [&] { return of_.taken_ + bytes_ <= of_.room_; });
            of_.taken_ += bytes_;
        }
        ~Share() {
            {
                const std::lock_guard<std::mutex> lock(of_.mutex_);
                of_.taken_ -= bytes_;
            }
            of_.freed_.notify_all();
        }
        Share(const Share&) = delete;
        Share& operator=(const Share&) = delete;

    private:
        Workshop& of_;
        std::uint64_t bytes_;
    };

private:
    std::uint64_t room_, taken_ = 0;
    std::mutex mutex_;
    std::condition_variable freed_;
};

/// That of all the pieces: a share of the computer's memory.
Workshop& workshop() {
    static Workshop it(std::max<std::uint64_t>(std::uint64_t{256} << 20, terrain::memory_to_share_bytes() / 16));
    return it;
}
/// About what is taken for each cell of a piece's box, the air's too.
constexpr std::uint64_t kBytesOfBoxCell = 5;

}  // namespace

std::vector<PieceCell> piece_cells(const DeepBall& ball, const modelling::Piece& piece, const Vec3& foot,
                                   std::uint64_t seed, int level, bool leaf_gaps) {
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
    const Workshop::Share share(workshop(), kBytesOfBoxCell * columns.all.size() * (end - first));
    PieceCells cells(stands, columns, first, end - first);
    for (const Part& part : parts_at(piece, stands.coarse)) cells.add(part);
    cells.close_stem();
    if (leaf_gaps && stands.cell <= kGapsCellM) cells.open_leaves(seed);
    return cells.hanging_together();
}

std::vector<PieceCell> piece_cells(const DeepBall& ball, PieceKind kind, const Vec3& foot, std::uint64_t seed,
                                   int level, std::optional<double> heading) {
    Random random(derive_seed(seed, static_cast<std::uint64_t>(kind)));
    return piece_cells(ball, piece_design(kind, random, heading), foot, seed, level);
}

}  // namespace sphorex::procgen
