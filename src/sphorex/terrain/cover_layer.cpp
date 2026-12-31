#include "cover_layer.hpp"

#include "sphorex/deep_view.hpp"
#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"
#include "sphorex/terrain/memory_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <utility>

namespace sphorex::terrain {

namespace {

/// The ground across a chunk's edges, as far as a piece reaches, may be this
/// much higher than any of its own (m).
constexpr double kAcrossM = 30.0;
/// The crowns of the canopy are at most this many cells high.
constexpr int kMostCrownCells = 3;

}  // namespace

CoverPiece::CoverPiece(std::span<const CoverCell> sorted, int of_level, const Vec3& at) : level(of_level), foot(at) {
    for (const CoverCell& c : sorted) {
        if (columns.empty() || columns.back().path != c.path || columns.back().base != c.base) {
            columns.push_back({c.path, static_cast<std::uint32_t>(runs.size()), c.base});
        } else if (Run& last = runs.back(); last.material == c.material && last.count + c.count <= 0xFFFF &&
                                            c.shell == last.shell + (std::uint32_t{last.count} << level)) {
            last.count = static_cast<std::uint16_t>(last.count + c.count);
            continue;
        }
        runs.push_back({c.shell, c.count, c.material});
    }
    columns.push_back({0, static_cast<std::uint32_t>(runs.size()), 0});
    columns.shrink_to_fit();
    runs.shrink_to_fit();
}

CoverLayer::CoverLayer(const DeepBall& ball, const DeepCover& cover, const WaterLine& water)
    : ball_(ball),
      cover_(cover),
      water_(water),
      most_piece_cells_(piece_capacity_cells(ball.shell_thickness(), sizeof(CoverPiece::Run))) {
    while (piece_level_ < kMaxChunkLevel && thickness(piece_level_ + 1) <= DeepCover::kPiecesM) ++piece_level_;
    while (canopy_level_ < kMaxChunkLevel && thickness(canopy_level_ + 1) <= DeepCover::kCanopyM) ++canopy_level_;
}

void CoverLayer::stand_on(ColumnTile& tile, const ChunkGeometry& g, CoverProbe& probe) const {
    if (g.key.level > canopy_level_) return;
    const std::size_t columns = g.columns.size();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
    if (cover_.max_over_m(tile.highest - water_.sea_radius + kAcrossM) > 0.0) {
        if (g.key.level <= piece_level_) {
            // With those that reach only the columns across the edges.
            const auto [centre, angle] = cone_of(g.quad);
            std::vector<CoverPlace> places;
            cover_.places(centre, angle + 4.0 * thickness(g.key.level) / water_.sea_radius, places);
            for (const CoverPlace& place : places) {
                const std::shared_ptr<const CoverPiece> piece = piece_at(place, g.key.level, probe);
                if (!piece) continue;
                tile.places.push_back(place);
                tile.cover_highest = std::max(tile.cover_highest, piece->highest);
            }
        } else {
            tile.crowns.resize(topology.corner_count);
            std::vector<bool> made(topology.corner_count, false);
            int most = 0;
            for (std::uint32_t j = 0; j < columns; ++j) {
                const std::array<Vec3, 4>& at_corner = g.columns[j].at;
                for (std::size_t k = 0; k < 4; ++k) {
                    const std::uint32_t c = topology.corners[j][k];
                    if (made[c]) continue;
                    made[c] = true;
                    tile.crowns[c] = crown_at(at_corner[k], tile.corner_radius[c], tile.corner_water[c],
                                               tile.corner_damp[c],
                                               tile.corner_lie.empty() ? CoverLie{} : tile.corner_lie[c], g.key.level);
                    most = std::max(most, int{tile.crowns[c].cells});
                }
            }
            // Across the edges there may be crowns that are not at these corners.
            tile.cover_highest = tile.highest + std::max(most, kMostCrownCells) * thickness(g.key.level);
        }
    }
}

CoverLayer::Pieces CoverLayer::pieces_of(const ColumnTile& tile, int level, CoverProbe& probe) const {
    Pieces pieces;
    for (const CoverPlace& place : tile.places) {
        if (auto piece = piece_at(place, level, probe)) pieces.push_back(std::move(piece));
    }
    return pieces;
}

std::size_t CoverLayer::PieceHash::operator()(const PieceKey& k) const noexcept {
    return static_cast<std::size_t>(
        mix64(k.path ^ mix64(k.version << 24 ^
                             (std::uint64_t{k.base} << 16 | std::uint64_t{k.depth} << 8 | std::uint64_t{k.level}))));
}

std::shared_ptr<const CoverPiece> CoverLayer::piece_at(const CoverPlace& place, int level, CoverProbe& probe) const {
    const PieceKey key{place.path, cover_.version(), place.base, place.depth, static_cast<std::uint8_t>(level)};
    // Kept, with those before them once there are many (the lock held).
    const auto keep = [&](std::shared_ptr<const CoverPiece> piece) {
        const auto [it, added] = pieces_.emplace(key, std::move(piece));
        const std::shared_ptr<const CoverPiece> kept = it->second;
        if (added && kept) piece_cells_ += kept->runs.size() + 2 * kept->columns.size();
        if (piece_cells_ > most_piece_cells_ / 2 || pieces_.size() > kPiecePlaces / 2) {
            older_pieces_ = std::move(pieces_);
            pieces_.clear();
            piece_cells_ = 0;
        }
        return kept;
    };
    {
        std::unique_lock<std::mutex> lock(pieces_mutex_);
        // An optional: a place known to have none is null.
        const auto held =
            pieces_making_.find_or_begin(lock, key, [&]() -> std::optional<std::shared_ptr<const CoverPiece>> {
                if (const auto found = pieces_.find(key); found != pieces_.end()) return found->second;
                if (const auto found = older_pieces_.find(key); found != older_pieces_.end()) {
                    std::shared_ptr<const CoverPiece> piece = found->second;
                    return keep(std::move(piece));
                }
                return std::nullopt;
            });
        if (held) return *held;
    }
    // Grown unlocked, by one worker: the others that want it wait.
    OneMaker<PieceKey, PieceHash>::Turn turn(pieces_making_, pieces_mutex_, key);
    std::shared_ptr<CoverPiece> piece;
    if (const std::vector<CoverCell> cells = cover_.grow(ball_, water_.sea_radius, place, level, probe);
        !cells.empty()) {
        piece = std::make_shared<CoverPiece>(cells, level, place.foot);
        const double reach = (cover_.reach_m() + 2.0 * thickness(level)) / water_.sea_radius;
        piece->reach2 = reach * reach;
        for (const CoverPiece::Run& run : piece->runs) {
            const std::uint64_t top = std::uint64_t{run.shell} + (std::uint64_t{run.count} << level);
            piece->highest = std::max(piece->highest, ball_.boundary(static_cast<std::uint32_t>(
                                                          std::min<std::uint64_t>(top, ball_.num_shells()))));
        }
    }
    const std::lock_guard<std::mutex> lock(pieces_mutex_);
    turn.release();
    return keep(std::move(piece));
}

double CoverLayer::limit_over(const GroundColumn& ground) const {
    return ground.radius + cover_.max_over_m(ground.radius - water_.sea_radius);
}

bool CoverLayer::takes(double middle, double thick, const GroundColumn& ground, double limit) const {
    // No higher than uniform_material() knows of: of a cell in a chunk whose
    // bottom is at the limit or over it, nothing.
    return middle >= ground.radius && middle - 0.5 * thick < limit &&
           water_.over(middle, ground, thick) == DeepMaterial::Air;
}

CoverCrown CoverLayer::crown_at(const Vec3& corner, double radius, double water, double damp, const CoverLie& lie,
                                int level) const {
    if (water > radius) return {};
    const std::optional<CoverCanopy> canopy = 
        cover_.canopy(corner, {radius - water_.sea_radius, water - water_.sea_radius, damp, lie});
    if (!canopy) return {};
    const double cells = canopy->height_m / thickness(level);
    if (cells < 0.45) return {};
    return {static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(cells)), 1, kMostCrownCells)),
            canopy->material};
}

std::optional<DeepMaterial> CoverLayer::under_crowns(const std::array<CoverCrown, 4>& crowns, double middle,
                                                     double thick, const GroundColumn& ground) {
    const int most = std::max({crowns[0].cells, crowns[1].cells, crowns[2].cells, crowns[3].cells});
    if (most == 0 || middle < ground.radius) return std::nullopt;
    // On dry ground, no steeper than a cell up a cell.
    const auto [low, high] = std::ranges::minmax(ground.corners);
    if (high - low > thick) return std::nullopt;
    for (std::size_t k = 0; k < 4; ++k) {
        if (ground.waters[k] > ground.corners[k]) return std::nullopt;
    }
    // The cells under the crowns of two of its corners, or of more, are full,
    // of the highest.
    const double over = std::floor((middle - ground.radius) / thick);
    int higher = 0;
    DeepMaterial material = DeepMaterial::Air;
    int highest = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        if (crowns[k].cells > over) ++higher;
        if (crowns[k].cells > highest) {
            highest = crowns[k].cells;
            material = crowns[k].material;
        }
    }
    return higher >= 2 ? std::optional(material) : std::nullopt;
}

namespace {

/// Of two pieces in a cell, does the first stay? The same one whichever is
/// laid first.
bool stays(DeepMaterial m, DeepMaterial other) { return m <= other; }

/// A piece's columns in a chunk of its level, whose paths go on from the
/// chunk's by `shift` bits.
std::span<const CoverPiece::Column> in_chunk(const CoverPiece& piece, std::uint8_t base, std::uint64_t path, int shift) {
    const std::span columns(piece.columns.data(), piece.columns.size() - 1);
    const auto [from, to] =
        std::ranges::equal_range(columns, std::pair{base, path}, {},
                                 [shift](const CoverPiece::Column& c) { return std::pair{c.base, c.path >> shift}; });
    return {from, to};
}

/// CoverPiece::each_cell() of the column of a path, if it has any.
template <class Visit>
void each_in_column(const CoverPiece& piece, std::uint8_t base, std::uint64_t path, Visit&& visit) {
    const auto found = in_chunk(piece, base, path, 0);
    if (!found.empty()) piece.each_cell(found.front(), visit);
}

}  // namespace

void CoverLayer::lay_across(const ChunkGeometry& g, const ChunkCell& across, const SphericalQuad& quad,
                            GroundColumn& ground, const Pieces& pieces, std::uint8_t* out) const {
    const double limit = limit_over(ground);
    if (limit <= ground.radius) return;
    const std::uint32_t layers = g.layers();
    const int level = g.key.level;
    if (level > piece_level_) {
        const std::array<Vec3, 4>& corners = quad.at;
        std::array<CoverCrown, 4> crowns;
        for (std::size_t k = 0; k < 4; ++k) {
            crowns[k] = crown_at(corners[k], ground.corners[k], ground.waters[k], ground.damps[k], ground.lies[k],
                                 level);
        }
        for (std::uint32_t l = 0; l < layers; ++l) {
            const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]), thick = g.radii[l + 1] - g.radii[l];
            const auto cell = under_crowns(crowns, middle, thick, ground);
            if (!cell || !takes(middle, thick, ground, limit)) continue;
            out[l] = static_cast<std::uint8_t>(*cell);
        }
        return;
    }
    const std::uint64_t path = (across.key.path << (across.key.cell_depth() - across.key.quad_depth())) |
                               (across.local % across.key.columns());
    for (const auto& piece : pieces) {
        if ((piece->foot - ground.dir).length_squared() > piece->reach2) continue;
        each_in_column(*piece, across.key.base, path, [&](const CoverPiece::Cell& c) {
            if (c.shell < g.first_shell) return true;
            const std::uint32_t l = (c.shell - g.first_shell) >> level;
            if (l >= layers) return false;
            const double middle = 0.5 * (g.radii[l] + g.radii[l + 1]);
            if (!takes(middle, g.radii[l + 1] - g.radii[l], ground, limit)) return true;
            const auto held = static_cast<DeepMaterial>(out[l]);
            if (held != DeepMaterial::Air && stays(held, c.material)) return true;
            out[l] = static_cast<std::uint8_t>(c.material);
            return true;
        });
    }
}

void CoverLayer::lay_over_chunk(const ChunkGeometry& g, const ColumnTile& tile, const Pieces& pieces, ChunkCells& out,
                                ChunkHalo* halo) const {
    const std::uint32_t layers = g.layers();
    const int level = g.key.level;
    const std::uint32_t columns = g.key.columns();
    const ChunkTopology& topology = chunk_topology(g.key.cell_depth() - g.key.quad_depth());
    const HaloShells shells = halo ? halo_shells(ball_, g) : HaloShells{};
    const bool has_over = halo != nullptr && !shells.outside;
    const bool has_under = halo != nullptr && !halo->below.empty();
    // Layer -1 is the halo's under the chunk, `layers` the one over it.
    const auto lay = [&](std::uint32_t j, std::int64_t l, GroundColumn& ground, double limit, const auto& cell_at) {
        const bool under = l < 0, over = l == static_cast<std::int64_t>(layers);
        const auto i = static_cast<std::size_t>(under || over ? 0 : l);
        const double middle = under ? shells.under : over ? shells.over : 0.5 * (g.radii[i] + g.radii[i + 1]);
        const double thick = under ? shells.under_m : over ? shells.over_m : g.radii[i + 1] - g.radii[i];
        const std::optional<CoverPiece::Cell> cell = cell_at(middle, thick);
        if (!cell || !takes(middle, thick, ground, limit)) return;
        std::uint8_t& holds = under ? halo->below[j] : over ? halo->above[j] : out.cells[i * columns + j];
        const auto held = static_cast<DeepMaterial>(holds);
        if (held != DeepMaterial::Air && stays(held, cell->material)) return;
        holds = static_cast<std::uint8_t>(cell->material);
    };
    const std::int64_t first = has_under ? -1 : 0;
    const std::int64_t last = has_over ? layers : std::int64_t{layers} - 1;
    if (level > piece_level_) {
        for (std::uint32_t j = 0; j < columns; ++j) {
            std::array<CoverCrown, 4> crowns;
            for (std::size_t k = 0; k < 4; ++k) crowns[k] = tile.crowns[topology.corners[j][k]];
            if (std::max({crowns[0].cells, crowns[1].cells, crowns[2].cells, crowns[3].cells}) == 0) continue;
            GroundColumn ground = tile_ground(tile, topology, j, water_);
            const double limit = limit_over(ground);
            for (std::int64_t l = first; l <= last; ++l) {
                lay(j, l, ground, limit, [&](double middle, double thick) -> std::optional<CoverPiece::Cell> {
                    const auto cell = under_crowns(crowns, middle, thick, ground);
                    if (!cell) return std::nullopt;
                    return CoverPiece::Cell{0, *cell};
                });
            }
        }
        return;
    }
    const int shift = g.key.cell_depth() - g.key.quad_depth();
    GroundColumn ground;
    double limit = 0.0;
    std::uint32_t at_column = columns;
    for (const auto& piece : pieces) {
        for (const CoverPiece::Column& column : in_chunk(*piece, g.key.base, g.key.path, shift)) {
            const auto j = static_cast<std::uint32_t>(column.path & (columns - 1));
            piece->each_cell(column, [&](const CoverPiece::Cell& c) {
                const std::int64_t l = (std::int64_t{c.shell} - std::int64_t{g.first_shell}) >> level;
                if (l < first) return true;
                if (l > last) return false;
                if (j != at_column) {
                    ground = tile_ground(tile, topology, j, water_);
                    limit = limit_over(ground);
                    at_column = j;
                }
                lay(j, l, ground, limit, [&](double, double) { return std::optional(c); });
                return true;
            });
        }
    }
}

DeepMaterial CoverLayer::in_cell(const ChunkCell& cell, double middle, double thick, const SphericalQuad& column,
                                 const GroundColumn& ground, CoverProbe& probe) const {
    if (!takes(middle, thick, ground, limit_over(ground))) return DeepMaterial::Air;
    const int level = cell.key.level;
    const std::array<Vec3, 4>& corners = column.at;
    if (level > piece_level_) {
        std::array<CoverCrown, 4> crowns;
        for (std::size_t k = 0; k < 4; ++k) {
            crowns[k] = crown_at(corners[k], ground.corners[k], ground.waters[k], ground.damps[k], ground.lies[k],
                                 level);
        }
        return under_crowns(crowns, middle, thick, ground).value_or(DeepMaterial::Air);
    }
    const std::uint32_t first = ball_.cell_shells(cell).first;
    double reach = 0.0;
    for (const Vec3& c : corners) reach = std::max(reach, angle_between(ground.dir, c));
    std::vector<CoverPlace> places;
    cover_.places(ground.dir, reach, places);
    DeepMaterial out = DeepMaterial::Air;
    const std::uint64_t path = (cell.key.path << (cell.key.cell_depth() - cell.key.quad_depth())) |
                               (cell.local % cell.key.columns());
    for (const CoverPlace& place : places) {
        const std::shared_ptr<const CoverPiece> piece = piece_at(place, level, probe);
        if (!piece || (piece->foot - ground.dir).length_squared() > piece->reach2) continue;
        each_in_column(*piece, cell.key.base, path, [&](const CoverPiece::Cell& c) {
            if (c.shell == first && (out == DeepMaterial::Air || !stays(out, c.material))) out = c.material;
            return c.shell < first;
        });
    }
    return out;
}

}  // namespace sphorex::terrain
