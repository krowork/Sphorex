#include "sphorex/deep_ball.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sphorex {

namespace {

constexpr double kRadialTolerance = 1e-12;

/// triple(u, v, p) on differences: u·((v − u)×(p − u)). The same value, but
/// with the digits of the small vectors kept.
double fine_triple(const Vec3& u, const Vec3& v, const Vec3& p) { return dot(u, cross(v - u, p - u)); }

/// The triangle at the end of a bisection path of `depth` bits.
SphericalTri walk(int base, int depth, std::uint64_t path) {
    SphericalTri tri = base_triangle(base);
    for (int level = depth - 1; level >= 0; --level) {
        const auto [c0, c1] = tri.bisect();
        tri = ((path >> level) & 1u) != 0 ? c1 : c0;
    }
    return tri;
}

void require(bool ok, const char* where, const char* what) {
    if (!ok) throw std::invalid_argument(std::string(where) + ": " + what);
}

}  // namespace

double fine_triangle_area(const SphericalTri& t) {
    const double numerator = std::abs(fine_triple(t.a, t.b, t.c));
    const double denominator = 1.0 + dot(t.a, t.b) + dot(t.b, t.c) + dot(t.c, t.a);
    return 2.0 * std::atan2(numerator, denominator);
}

bool fine_contains(const SphericalTri& t, const Vec3& dir) {
    return dot(dir, t.a + t.b + t.c) > 0.0 && fine_triple(t.b, t.c, dir) >= 0.0 && fine_triple(t.c, t.a, dir) >= 0.0 &&
           fine_triple(t.a, t.b, dir) >= 0.0;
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
    require(cells.is_uniform() || cells.cells.size() == count, "PackedCells::pack", "not as many cells as the chunk's");
    PackedCells out;
    out.key = cells.key;
    out.count = count;
    if (cells.is_uniform()) {
        out.ends.push_back(count);
        out.values.push_back(cells.uniform);
        return out;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        if (i > 0 && cells.cells[i] == out.values.back()) {
            out.ends.back() = i + 1;
        } else {
            out.ends.push_back(i + 1);
            out.values.push_back(cells.cells[i]);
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

DeepBall::DeepBall(const DeepBallConfig& config) : config_(config) {
    require(config.radius > 0.0 && std::isfinite(config.radius), "DeepBall", "radius must be positive and finite");
    require(config.depth >= 0 && config.depth <= kMaxDeepDepth, "DeepBall", "depth out of range [0, 52]");
    starts_ = ball_depth_starts(config.depth);
}

double DeepBall::boundary(std::uint32_t k) const {
    if (k > num_shells()) throw std::out_of_range("DeepBall::boundary: k > num_shells");
    if (k == num_shells()) return config_.radius;
    return config_.radius * (static_cast<double>(k) / static_cast<double>(num_shells()));
}

std::optional<std::uint32_t> DeepBall::shell_of(double r) const {
    // The negated comparison also rejects NaN.
    if (!(r >= 0.0) || !(r <= config_.radius * (1.0 + kRadialTolerance))) return std::nullopt;
    const std::uint32_t m = num_shells();
    const double f = r / config_.radius * static_cast<double>(m);
    auto s = static_cast<std::uint32_t>(std::clamp(std::floor(f), 0.0, static_cast<double>(m - 1)));
    // Bit-for-bit consistent with boundary().
    if (s > 0 && r < boundary(s)) {
        --s;
    } else if (s + 1 < m && r >= boundary(s + 1)) {
        ++s;
    }
    return s;
}

int DeepBall::shell_depth(std::uint32_t shell) const {
    if (shell >= num_shells()) throw std::out_of_range("DeepBall::shell_depth: no such shell");
    // The last depth whose band starts at or under the shell (empty bands
    // start where the next one does, and are passed over).
    const auto next = std::upper_bound(starts_.begin(), starts_.end(), shell);
    return static_cast<int>(next - starts_.begin()) - 1;
}

std::pair<std::uint32_t, std::uint32_t> DeepBall::band(int depth) const {
    if (depth < 0 || depth > config_.depth) throw std::out_of_range("DeepBall::band: no such depth");
    const auto d = static_cast<std::size_t>(depth);
    return {starts_[d], starts_[d + 1]};
}

bool DeepBall::is_cell(const DeepCellId& id) const noexcept {
    return id.base < CellId::kNumBaseTriangles && id.shell < num_shells() && id.depth == shell_depth(id.shell) &&
           (id.depth >= 64 || (id.path >> id.depth) == 0);
}

std::optional<DeepCellId> DeepBall::locate(const Vec3& point) const {
    const double r = point.length();
    const std::optional<std::uint32_t> shell = shell_of(r);
    if (!shell) return std::nullopt;
    const Vec3 dir = r > 0.0 ? point / r : Vec3{1.0, 0.0, 0.0};
    DeepCellId id;
    id.shell = *shell;
    id.depth = static_cast<std::uint8_t>(shell_depth(*shell));
    id.base = static_cast<std::uint8_t>(octant_of(dir) * CellId::kTrianglesPerOctant + base_triangle_of(dir));
    SphericalTri tri = base_triangle(id.base);
    for (int level = 0; level < id.depth; ++level) {
        // As SphericalTri::child_containing(), on differences: child 0 =
        // (m, a, b) is on b's side of the plane through m and a.
        const auto [c0, c1] = tri.bisect();
        const bool first = fine_triple(c0.a, tri.a, dir) >= 0.0;
        id.path = (id.path << 1) | (first ? 0u : 1u);
        tri = first ? c0 : c1;
    }
    return id;
}

SphericalTri DeepBall::triangle(const DeepCellId& id) const {
    require(is_cell(id), "DeepBall::triangle", "not a cell of this ball");
    return walk(id.base, id.depth, id.path);
}

std::uint32_t DeepBall::band_chunks(int depth, int level) const {
    if (depth < 0 || depth > config_.depth || level < 0 || level > kMaxChunkLevel) {
        throw std::out_of_range("DeepBall::band_chunks: no such depth or level");
    }
    const auto [first, end] = band(depth);
    const std::uint64_t per = std::uint64_t{kChunkLayers} << level;
    return static_cast<std::uint32_t>((std::uint64_t{end - first} + per - 1) / per);
}

bool DeepBall::is_chunk(const ChunkKey& key) const noexcept {
    if (key.base >= CellId::kNumBaseTriangles || key.depth > config_.depth || key.level > kMaxChunkLevel) return false;
    if (key.group >= band_chunks(key.depth, key.level)) return false;
    return (key.path >> key.triangle_depth()) == 0;
}

ChunkKey DeepBall::chunk_of(const DeepCellId& id, int level) const {
    require(is_cell(id), "DeepBall::chunk_of", "not a cell of this ball");
    require(level >= 0 && level <= kMaxChunkLevel, "DeepBall::chunk_of", "level out of range [0, 26]");
    ChunkKey key;
    key.base = id.base;
    key.depth = id.depth;
    key.level = static_cast<std::uint8_t>(level);
    key.path = id.path >> (id.depth - key.triangle_depth());
    key.group = static_cast<std::uint32_t>((id.shell - band(id.depth).first) / (std::uint64_t{kChunkLayers} << level));
    return key;
}

std::uint32_t DeepBall::local_index(const DeepCellId& id, int level) const {
    const ChunkKey key = chunk_of(id, level);
    // The cell of the level is 2 depths coarser (down to depth 0) and 2×
    // thicker per level.
    const auto column = static_cast<std::uint32_t>((id.path >> (id.depth - key.cell_depth())) & (key.columns() - 1));
    const std::uint32_t layer = ((id.shell - band(id.depth).first) >> level) % kChunkLayers;
    return layer * key.columns() + column;
}

DeepCellId DeepBall::cell_at(const ChunkKey& key, std::uint32_t local) const {
    require(is_chunk(key), "DeepBall::cell_at", "not a chunk of this ball");
    require(key.level == 0, "DeepBall::cell_at", "the chunk is not of level 0");
    require(is_chunk_cell(ChunkCell{key, local}), "DeepBall::cell_at", "no such cell in the chunk");
    return first_cell({key, local});
}

std::uint32_t DeepBall::cell_count(const ChunkKey& key) const {
    require(is_chunk(key), "DeepBall::cell_count", "not a chunk of this ball");
    const auto [band_first, band_end] = band(key.depth);
    const std::uint64_t per = std::uint64_t{kChunkLayers} << key.level;
    const std::uint64_t first = band_first + key.group * per;
    const std::uint64_t shells = std::min<std::uint64_t>(per, band_end - first);
    const std::uint64_t cell = std::uint64_t{1} << key.level;
    return static_cast<std::uint32_t>((shells + cell - 1) / cell) * key.columns();
}

bool DeepBall::is_chunk_cell(const ChunkCell& cell) const noexcept {
    return is_chunk(cell.key) && cell.local < cell_count(cell.key);
}

ChunkCell DeepBall::cell_of(const DeepCellId& id, int level) const {
    return {chunk_of(id, level), local_index(id, level)};
}

DeepCellId DeepBall::first_cell(const ChunkCell& cell) const {
    require(is_chunk_cell(cell), "DeepBall::first_cell", "not a cell of a chunk of this ball");
    const ChunkKey& key = cell.key;
    const std::uint32_t columns = key.columns();
    const std::uint64_t per = std::uint64_t{kChunkLayers} << key.level;
    DeepCellId id;
    id.base = key.base;
    id.depth = key.depth;
    id.shell = static_cast<std::uint32_t>(band(key.depth).first + key.group * per +
                                          (std::uint64_t{cell.local / columns} << key.level));
    const std::uint64_t path = (key.path << (key.cell_depth() - key.triangle_depth())) | (cell.local % columns);
    id.path = path << (key.depth - key.cell_depth());
    return id;
}

ChunkCell DeepBall::parent_cell(const ChunkCell& cell) const {
    require(is_chunk_cell(cell), "DeepBall::parent_cell", "not a cell of a chunk of this ball");
    require(cell.key.level < kMaxChunkLevel, "DeepBall::parent_cell", "the cell is of the coarsest level");
    return cell_of(first_cell(cell), cell.key.level + 1);
}

std::vector<ChunkCell> DeepBall::child_cells(const ChunkCell& cell) const {
    require(is_chunk_cell(cell), "DeepBall::child_cells", "not a cell of a chunk of this ball");
    require(cell.key.level > 0, "DeepBall::child_cells", "the cell is of the finest level");
    const DeepCellId first = first_cell(cell);
    const int level = cell.key.level - 1;
    const int depth = first.depth;
    const int coarse = cell.key.cell_depth();
    const int fine = std::max(0, depth - 2 * level);
    const std::uint64_t path = first.path >> (depth - coarse);
    const std::uint32_t end = band(depth).second;
    std::vector<ChunkCell> out;
    for (std::uint64_t j = 0; j < (std::uint64_t{1} << (fine - coarse)); ++j) {
        for (std::uint32_t half = 0; half < 2; ++half) {
            DeepCellId id = first;
            id.shell = first.shell + (half << level);
            if (id.shell >= end) break;
            id.path = ((path << (fine - coarse)) | j) << (depth - fine);
            out.push_back(cell_of(id, level));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

ChunkBounds DeepBall::bounds(const ChunkKey& key) const {
    require(is_chunk(key), "DeepBall::bounds", "not a chunk of this ball");
    ChunkBounds out;
    out.key = key;
    out.tri = walk(key.base, key.triangle_depth(), key.path);
    const auto [band_first, band_end] = band(key.depth);
    const std::uint64_t per = std::uint64_t{kChunkLayers} << key.level;
    out.first_shell = static_cast<std::uint32_t>(band_first + key.group * per);
    out.end_shell = static_cast<std::uint32_t>(std::min<std::uint64_t>(out.first_shell + per, band_end));
    out.r_inner = boundary(out.first_shell);
    out.r_outer = boundary(out.end_shell);
    return out;
}

ChunkGeometry DeepBall::geometry(const ChunkKey& key) const {
    const ChunkBounds b = bounds(key);
    ChunkGeometry g;
    g.key = key;
    g.tri = b.tri;
    g.first_shell = b.first_shell;
    g.end_shell = b.end_shell;
    g.cell_shells = 1u << key.level;
    for (std::uint32_t layer = 0; layer <= g.layers(); ++layer) {
        const std::uint64_t s = std::min<std::uint64_t>(g.first_shell + std::uint64_t{layer} * g.cell_shells, g.end_shell);
        g.radii.push_back(boundary(static_cast<std::uint32_t>(s)));
    }
    g.origin = (g.tri.a + g.tri.b + g.tri.c).normalized() * g.r_inner();
    g.columns = subdivide(g.tri, key.cell_depth() - key.triangle_depth());
    return g;
}

ChunkKey DeepBall::parent_chunk(const ChunkKey& key) const {
    require(is_chunk(key), "DeepBall::parent_chunk", "not a chunk of this ball");
    require(key.level < kMaxChunkLevel, "DeepBall::parent_chunk", "the chunk is of the coarsest level");
    ChunkKey parent = key;
    parent.level = static_cast<std::uint8_t>(key.level + 1);
    parent.path = key.path >> (key.triangle_depth() - parent.triangle_depth());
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
    const int extra = child.triangle_depth() - key.triangle_depth();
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
