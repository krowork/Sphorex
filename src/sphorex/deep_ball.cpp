#include "sphorex/deep_ball.hpp"

#include "detail.hpp"
#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace sphorex {

namespace {


using detail::fine_triple;
using detail::require;

const DeepBallConfig& checked(const DeepBallConfig& config) {
    require(config.radius > 0.0 && std::isfinite(config.radius), "DeepBall", "radius must be positive and finite");
    require(config.depth >= 0 && config.depth <= kMaxDeepDepth, "DeepBall",
            ("depth out of range [0, " + std::to_string(kMaxDeepDepth) + "]").c_str());
    return config;
}

void require_level(int level, const char* where) {
    if (level < 0 || level > kMaxChunkLevel) {
        throw std::invalid_argument(std::string(where) + ": level out of range [0, " + std::to_string(kMaxChunkLevel) +
                                    "]");
    }
}

// The work of DeepBall's functions of chunks, on cells and chunks already
// checked.

/// Shells of a chunk of a level, but the last of its band.
std::uint64_t chunk_span(int level) { return std::uint64_t{kChunkLayers} << level; }

/// The shells of a chunk, [first, end): its group's run of its band.
std::pair<std::uint32_t, std::uint32_t> chunk_shells(const BallShells& shells, const ChunkKey& key) {
    const auto [band_first, band_end] = shells.band(key.depth);
    const std::uint64_t first = band_first + key.group * chunk_span(key.level);
    return {static_cast<std::uint32_t>(first),
            static_cast<std::uint32_t>(std::min<std::uint64_t>(first + chunk_span(key.level), band_end))};
}

/// DeepBall::bounds(), with the chunk's quad.
ChunkBounds chunk_bounds(const BallShells& shells, const ChunkKey& key, const SphericalQuad& quad) {
    ChunkBounds out;
    out.key = key;
    out.quad = quad;
    std::tie(out.first_shell, out.end_shell) = chunk_shells(shells, key);
    out.r_inner = shells.boundary(out.first_shell);
    out.r_outer = shells.boundary(out.end_shell);
    return out;
}

/// DeepBall::cell_count().
std::uint32_t chunk_cell_count(const BallShells& shells, const ChunkKey& key) {
    const auto [first, end] = chunk_shells(shells, key);
    const std::uint32_t cell = 1u << key.level;
    return (end - first + cell - 1) / cell * key.columns();
}

/// DeepBall::cell_of().
ChunkCell level_cell(const BallShells& shells, const DeepCellId& id, int level) {
    const std::uint32_t offset = id.shell - shells.band(id.depth).first;  // into its band
    ChunkCell cell;
    ChunkKey& key = cell.key;
    key.base = id.base;
    key.depth = id.depth;
    key.level = static_cast<std::uint8_t>(level);
    key.path = id.path >> (id.depth - key.quad_depth());
    key.group = static_cast<std::uint32_t>(offset / chunk_span(level));
    // The cell of the level is 2 depths coarser (down to depth 0 or 1) and 2×
    // thicker per level.
    const auto column = static_cast<std::uint32_t>((id.path >> (id.depth - key.cell_depth())) & (key.columns() - 1));
    const std::uint32_t layer = (offset >> level) % kChunkLayers;
    cell.local = layer * key.columns() + column;
    return cell;
}

/// DeepBall::first_cell().
DeepCellId level_first_cell(const BallShells& shells, const ChunkCell& cell) {
    const ChunkKey& key = cell.key;
    const std::uint32_t columns = key.columns();
    DeepCellId id;
    id.base = key.base;
    id.depth = key.depth;
    id.shell = chunk_shells(shells, key).first + ((cell.local / columns) << key.level);
    const std::uint64_t path = (key.path << (key.cell_depth() - key.quad_depth())) | (cell.local % columns);
    id.path = path << (key.depth - key.cell_depth());
    return id;
}

}  // namespace

double fine_triangle_area(const SphericalTri& t) {
    const double numerator = std::abs(fine_triple(t.a, t.b, t.c));
    const double denominator = 1.0 + dot(t.a, t.b) + dot(t.b, t.c) + dot(t.c, t.a);
    return 2.0 * std::atan2(numerator, denominator);
}

SphericalTri path_triangle(int base, int depth, std::uint64_t path) {
    require(base >= 0 && base < kBaseTriangles && depth >= 0 && depth <= kMaxDeepDepth &&
                (path >> depth) == 0,
            "path_triangle", "base, depth or path out of range");
    SphericalTri tri = base_triangle(base);
    for (int level = depth - 1; level >= 0; --level) {
        const auto [c0, c1] = tri.bisect();
        tri = ((path >> level) & 1u) != 0 ? c1 : c0;
    }
    return tri;
}

bool fine_contains(const SphericalTri& t, const Vec3& dir) {
    return dot(dir, t.a + t.b + t.c) > 0.0 && fine_triple(t.b, t.c, dir) >= 0.0 && fine_triple(t.c, t.a, dir) >= 0.0 &&
           fine_triple(t.a, t.b, dir) >= 0.0;
}

bool fine_contains(const SphericalQuad& quad, const Vec3& dir) {
    const auto [one, other] = quad.halves();
    return fine_contains(one, dir) || fine_contains(other, dir);
}

void ChunkCells::set(std::uint32_t local, std::uint8_t contents, std::uint32_t count) {
    if (is_uniform()) cells.assign(count, uniform);
    cells[local] = contents;
}

void ChunkCells::compact() {
    if (cells.empty()) return;
    const std::uint8_t first = cells.front();
    if (std::all_of(cells.begin(), cells.end(), [first](std::uint8_t c) { return c == first; })) {
        uniform = first;
        cells.clear();
        cells.shrink_to_fit();
    }
}

PackedCells PackedCells::pack(const ChunkCells& cells, std::uint32_t count) {
    require(cells.is_uniform() || cells.cells.size() == count,
            "PackedCells::pack", "not as many cells as the chunk's");
    PackedCells out;
    out.key = cells.key;
    out.count = count;
    if (cells.is_uniform()) {
        out.ends.push_back(count);
        out.values.push_back(cells.uniform);
        return out;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t c = cells.cells[i];
        if (i > 0 && c == out.values.back()) {
            out.ends.back() = i + 1;
        } else {
            out.ends.push_back(i + 1);
            out.values.push_back(c);
        }
    }
    out.ends.shrink_to_fit();
    out.values.shrink_to_fit();
    return out;
}

ChunkCells PackedCells::unpack() const {
    ChunkCells out;
    out.key = key;
    if (values.size() == 1) {
        out.uniform = values.front();
        return out;
    }
    out.cells.resize(count);
    std::uint32_t begin = 0;
    for (std::size_t r = 0; r < ends.size(); ++r) {
        std::fill(out.cells.begin() + begin, out.cells.begin() + ends[r], values[r]);
        begin = ends[r];
    }
    return out;
}

std::uint8_t PackedCells::at(std::uint32_t local) const {
    if (local >= count) throw std::out_of_range("PackedCells::at: no such cell");
    return values[static_cast<std::size_t>(std::upper_bound(ends.begin(), ends.end(), local) - ends.begin())];
}

DeepBall::DeepBall(const DeepBallConfig& config) : config_(checked(config)), shells_(config.radius, config.depth) {}

bool DeepBall::is_cell(const DeepCellId& id) const noexcept {
    // A cell's depth is its shell's, at most kMaxDeepDepth: its path shifts.
    return id.shell < num_shells() && id.depth == shell_depth(id.shell) && id.base < quad_bases(id.depth) &&
           (id.path >> quad_bits(id.depth)) == 0;
}

std::optional<DeepCellId> DeepBall::locate(const Vec3& point) const {
    const double r = point.length();
    const std::optional<std::uint32_t> shell = shell_of(r);
    if (!shell) return std::nullopt;
    const Vec3 dir = r > 0.0 ? point / r : Vec3{1.0, 0.0, 0.0};
    DeepCellId id;
    id.shell = *shell;
    id.depth = static_cast<std::uint8_t>(shell_depth(*shell));
    const QuadPath in = quad_holding(dir, id.depth).path;
    id.base = in.base;
    id.path = in.path;
    return id;
}

SphericalQuad DeepBall::quad(const DeepCellId& id) const {
    require(is_cell(id), "DeepBall::quad", "not a cell of this ball");
    return path_quad(id.base, id.depth, id.path);
}

std::uint32_t DeepBall::band_chunks(int depth, int level) const {
    if (depth < 0 || depth > config_.depth || level < 0 || level > kMaxChunkLevel) {
        throw std::out_of_range("DeepBall::band_chunks: no such depth or level");
    }
    const auto [first, end] = band(depth);
    const std::uint64_t per = chunk_span(level);
    return static_cast<std::uint32_t>((std::uint64_t{end - first} + per - 1) / per);
}

bool DeepBall::is_chunk(const ChunkKey& key) const noexcept {
    if (key.depth > config_.depth || key.level > kMaxChunkLevel || key.base >= quad_bases(key.depth)) return false;
    if (key.group >= band_chunks(key.depth, key.level)) return false;
    return (key.path >> quad_bits(key.quad_depth())) == 0;
}

ChunkKey DeepBall::chunk_of(const DeepCellId& id, int level) const {
    require(is_cell(id), "DeepBall::chunk_of", "not a cell of this ball");
    require_level(level, "DeepBall::chunk_of");
    return level_cell(shells_, id, level).key;
}

std::uint32_t DeepBall::local_index(const DeepCellId& id, int level) const {
    require(is_cell(id), "DeepBall::local_index", "not a cell of this ball");
    require_level(level, "DeepBall::local_index");
    return level_cell(shells_, id, level).local;
}

DeepCellId DeepBall::cell_at(const ChunkKey& key, std::uint32_t local) const {
    require(is_chunk(key), "DeepBall::cell_at", "not a chunk of this ball");
    require(key.level == 0, "DeepBall::cell_at", "the chunk is not of level 0");
    require(local < chunk_cell_count(shells_, key), "DeepBall::cell_at", "no such cell in the chunk");
    return level_first_cell(shells_, {key, local});
}

std::uint32_t DeepBall::cell_count(const ChunkKey& key) const {
    require(is_chunk(key), "DeepBall::cell_count", "not a chunk of this ball");
    return chunk_cell_count(shells_, key);
}

bool DeepBall::is_chunk_cell(const ChunkCell& cell) const noexcept {
    return is_chunk(cell.key) && cell.local < chunk_cell_count(shells_, cell.key);
}

ChunkCell DeepBall::cell_of(const DeepCellId& id, int level) const {
    require(is_cell(id), "DeepBall::cell_of", "not a cell of this ball");
    require_level(level, "DeepBall::cell_of");
    return level_cell(shells_, id, level);
}

DeepCellId DeepBall::first_cell(const ChunkCell& cell) const {
    require(is_chunk_cell(cell), "DeepBall::first_cell", "not a cell of a chunk of this ball");
    return level_first_cell(shells_, cell);
}

std::pair<std::uint32_t, std::uint32_t> DeepBall::cell_shells(const ChunkCell& cell) const {
    require(is_chunk_cell(cell), "DeepBall::cell_shells", "not a cell of a chunk of this ball");
    const std::uint32_t first = level_first_cell(shells_, cell).shell;
    // A cell never reaches past its chunk, which never reaches past its band.
    const std::uint64_t end = std::uint64_t{first} + (std::uint64_t{1} << cell.key.level);
    return {first, static_cast<std::uint32_t>(std::min<std::uint64_t>(end, chunk_shells(shells_, cell.key).second))};
}

ChunkCell DeepBall::parent_cell(const ChunkCell& cell) const {
    require(is_chunk_cell(cell), "DeepBall::parent_cell", "not a cell of a chunk of this ball");
    require(cell.key.level < kMaxChunkLevel, "DeepBall::parent_cell", "the cell is of the coarsest level");
    return level_cell(shells_, level_first_cell(shells_, cell), cell.key.level + 1);
}

std::vector<ChunkCell> DeepBall::child_cells(const ChunkCell& cell) const {
    require(is_chunk_cell(cell), "DeepBall::child_cells", "not a cell of a chunk of this ball");
    require(cell.key.level > 0, "DeepBall::child_cells", "the cell is of the finest level");
    const DeepCellId first = level_first_cell(shells_, cell);
    const int level = cell.key.level - 1;
    const int depth = first.depth;
    const int coarse = cell.key.cell_depth();
    const int fine = std::max(depth & 1, depth - 2 * level);
    const std::uint64_t path = first.path >> (depth - coarse);
    const std::uint32_t end = band(depth).second;
    std::vector<ChunkCell> out;
    for (std::uint64_t j = 0; j < (std::uint64_t{1} << (fine - coarse)); ++j) {
        for (std::uint32_t half = 0; half < 2; ++half) {
            DeepCellId id = first;
            id.shell = first.shell + (half << level);
            if (id.shell >= end) break;
            id.path = ((path << (fine - coarse)) | j) << (depth - fine);
            out.push_back(level_cell(shells_, id, level));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

ChunkBounds DeepBall::bounds(const ChunkKey& key) const {
    require(is_chunk(key), "DeepBall::bounds", "not a chunk of this ball");
    return chunk_bounds(shells_, key, path_quad(key.base, key.quad_depth(), key.path));
}

ChunkBounds DeepBall::bounds(const ChunkKey& key, const SphericalQuad& quad) const {
    require(is_chunk(key), "DeepBall::bounds", "not a chunk of this ball");
    return chunk_bounds(shells_, key, quad);
}

ChunkGeometry DeepBall::geometry(const ChunkKey& key) const {
    const ChunkBounds b = bounds(key);
    ChunkGeometry g;
    g.key = key;
    g.quad = b.quad;
    g.first_shell = b.first_shell;
    g.end_shell = b.end_shell;
    g.cell_shells = 1u << key.level;
    for (std::uint32_t layer = 0; layer <= g.layers(); ++layer) {
        const std::uint64_t s = std::min<std::uint64_t>(g.first_shell + std::uint64_t{layer} * g.cell_shells, g.end_shell);
        g.radii.push_back(boundary(static_cast<std::uint32_t>(s)));
    }
    g.origin = g.quad.middle() * g.r_inner();
    g.columns = {g.quad};
    for (int d = key.quad_depth(); d < key.cell_depth(); d += 2) {
        std::vector<SphericalQuad> finer;
        finer.reserve(4 * g.columns.size());
        for (const SphericalQuad& quad : g.columns) {
            for (const SphericalQuad& quarter : quad.quarters()) finer.push_back(quarter);
        }
        g.columns = std::move(finer);
    }
    return g;
}

ChunkKey DeepBall::parent_chunk(const ChunkKey& key) const {
    require(is_chunk(key), "DeepBall::parent_chunk", "not a chunk of this ball");
    require(key.level < kMaxChunkLevel, "DeepBall::parent_chunk", "the chunk is of the coarsest level");
    ChunkKey parent = key;
    parent.level = static_cast<std::uint8_t>(key.level + 1);
    parent.path = key.path >> (key.quad_depth() - parent.quad_depth());
    // Both levels' groups start at the band's first shell, the parent's
    // twice as thick.
    parent.group = key.group / 2;
    return parent;
}

std::vector<ChunkKey> DeepBall::child_chunks(const ChunkKey& key) const {
    require(is_chunk(key), "DeepBall::child_chunks", "not a chunk of this ball");
    require(key.level > 0, "DeepBall::child_chunks", "the chunk is of the finest level");
    ChunkKey child = key;
    child.level = static_cast<std::uint8_t>(key.level - 1);
    const int extra = child.quad_depth() - key.quad_depth();
    const std::uint32_t groups = band_chunks(key.depth, child.level);
    std::vector<ChunkKey> out;
    for (std::uint64_t j = 0; j < (std::uint64_t{1} << extra); ++j) {
        child.path = (key.path << extra) | j;
        for (std::uint32_t g = 2 * key.group; g < std::min(2 * key.group + 2, groups); ++g) {
            child.group = g;
            out.push_back(child);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace sphorex
