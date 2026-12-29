// How the cells that fall are seen: see falling_cells.hpp.
#include "scene/falling_cells.hpp"

#include "scene/deep_params.hpp"

#include <algorithm>
#include <map>

namespace sphorex::viewer {

std::vector<std::shared_ptr<const ChunkMesh>> falling_meshes(const DeepBall& ball,
                                                             const terrain::FallingPiece& piece) {
    std::map<ChunkKey, ChunkCells> chunks;
    for (const terrain::FallingPiece::Part& part : piece.parts) {
        const ChunkCell cell = ball.cell_of(part.cell);
        const auto [found, first] = chunks.try_emplace(cell.key);
        ChunkCells& cells = found->second;
        if (first) {
            const std::uint32_t count = ball.cell_count(cell.key);
            cells.key = cell.key;
            cells.cells.assign(count, static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
            cells.shapes.assign(count, CellShape::Normal);
        }
        cells.cells[cell.local] = part.contents;
        cells.shapes[cell.local] = part.shape;
    }
    std::vector<std::shared_ptr<const ChunkMesh>> out;
    for (auto& [key, cells] : chunks) {
        cells.compact();
        const ChunkGeometry geometry = ball.geometry(key);
        // Air all around: the faces between two of its chunks are made too.
        ChunkHalo halo;
        halo.sides.assign(chunk_topology(key.cell_depth() - key.triangle_depth()).borders.size() * geometry.layers(),
                          static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
        halo.above.assign(geometry.columns.size(), static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
        halo.below = halo.above;
        out.push_back(std::make_shared<const ChunkMesh>(
            build_chunk_mesh(geometry, cells, halo, terrain::deep_material_kinds(true),
                             {.skirt_cells = 0, .cutout_cell_m = kLeafCellM})));
    }
    return out;
}

void FallingCells::fade(Drawn& drawn, double cell_m, double seconds) {
    drawn.t += seconds;
    drawn.look.from = drawn.from * cell_m;
    drawn.look.next = drawn.next * cell_m;
    drawn.look.share = drawn.lasts > 0.0 ? std::clamp(drawn.t / drawn.lasts, 0.0, 1.0) : 1.0;
}

void FallingCells::move(Drawn& drawn, const DeepBall& ball, const terrain::FallingPiece& piece, double seconds) const {
    const double cell_m = ball.shell_thickness();
    drawn.look.down = piece.fallen * cell_m;
    if (drawn.t >= drawn.lasts && piece.room > drawn.next) {
        drawn.from = drawn.next;
        drawn.next = piece.room;
        drawn.t = 0.0;
        // As long as it takes to get there.
        const double way = (drawn.next - piece.fallen) * cell_m;
        drawn.lasts = std::clamp(piece.speed > 0.0 ? way / piece.speed : kFadeMost, kFadeLeast, kFadeMost);
    }
    fade(drawn, cell_m, seconds);
}

void FallingCells::fade_stopped(const DeepBall& ball, double seconds) {
    for (Drawn& drawn : looks_) {
        if (drawn.look.stopped) fade(drawn, ball.shell_thickness(), seconds);
    }
}

void FallingCells::advance(const DeepBall& ball, const std::vector<terrain::FallingPiece>& falling,
                           const std::vector<terrain::FallingPiece>& stopped, double seconds) {
    const double cell_m = ball.shell_thickness();
    for (Drawn& drawn : looks_) {
        if (!drawn.look.stopped) continue;
        drawn.linger -= seconds;
        fade(drawn, cell_m, seconds);
    }
    std::erase_if(looks_, [](const Drawn& d) { return d.look.stopped && d.linger <= 0.0; });
    const auto show = [&](const terrain::FallingPiece& piece) -> Drawn& {
        const auto found = std::ranges::find(looks_, piece.number, [](const Drawn& d) { return d.look.number; });
        if (found != looks_.end()) return *found;
        looks_.push_back({.look = {.number = piece.number, .meshes = falling_meshes(ball, piece)}});
        return looks_.back();
    };
    for (const terrain::FallingPiece& piece : falling) move(show(piece), ball, piece, seconds);
    for (const terrain::FallingPiece& piece : stopped) {
        Drawn& drawn = show(piece);
        drawn.t = std::max(drawn.t, drawn.next < piece.room ? drawn.lasts : 0.0);
        move(drawn, ball, piece, seconds);
        drawn.look.stopped = true;
        drawn.linger = std::max(kLingerS, drawn.lasts - drawn.t);
    }
}

std::vector<FallingCells::Look> FallingCells::looks() const {
    std::vector<Look> out;
    out.reserve(looks_.size());
    for (const Drawn& drawn : looks_) out.push_back(drawn.look);
    return out;
}

}  // namespace sphorex::viewer
