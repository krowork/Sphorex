// A piece as blocks: see cell_body.hpp.
#include "cell_body.hpp"

#include "../parallel.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace sphorex::terrain::fall {

namespace {

/// Cells of a block over each other.
struct Column {
    Body::Lump sum;  ///< its middles times what they are of
    Vec3 up;
    double low = 0.0, high = 0.0;  ///< the lowest and the highest firm one (radii)
    std::uint32_t first = 0, lump = 0;  ///< Body::Run
};

}  // namespace

int Body::finer_of(const DeepBall& ball) {
    int finer = 1;
    while (std::ldexp(ball.shell_thickness(), finer) < kBlockM) ++finer;
    return finer;
}

int Body::finer_of(const DeepBall& ball, std::size_t parts) {
    int finer = finer_of(ball);
    while ((parts >> (3 * finer)) > kMostLumps && std::ldexp(ball.shell_thickness(), finer + 1) <= kMostBlockM) ++finer;
    return finer;
}

std::shared_ptr<const Body> Body::of(const DeepBall& ball, const Matters& matters,
                                     std::span<const FallingPiece::Part> parts) {
    const int finer = finer_of(ball, parts.size());
    const double thick = ball.shell_thickness();
    std::vector<std::vector<Column>> found(detail::block_count(parts.size()));
    detail::in_parallel(parts.size(), [&](const detail::Part& share) {
        for (std::size_t b = share.first_block(); b < share.end_block(); ++b) {
            std::vector<Column>& runs = found[b];
            const std::size_t end = std::min(parts.size(), (b + 1) * detail::kBlockCells);
            double area = 0.0;  // on the unit sphere
            for (std::size_t i = b * detail::kBlockCells; i < end; ++i) {
                const FallingPiece::Part& part = parts[i];
                const DeepCellId block = block_of(part.cell, finer);
                const bool first = i == b * detail::kBlockCells;
                const bool column = !first && parts[i - 1].cell.path == part.cell.path &&
                                    parts[i - 1].cell.base == part.cell.base && parts[i - 1].cell.depth == part.cell.depth;
                if (!column || runs.back().sum.block != block) {
                    Column run;
                    run.sum.block = block;
                    run.first = static_cast<std::uint32_t>(i);
                    if (column) {
                        run.up = runs.back().up;
                    } else {
                        const SphericalQuad quad = ball.quad(part.cell);
                        run.up = quad.middle();
                        area = 0.5 * cross(quad.at[2] - quad.at[0], quad.at[3] - quad.at[1]).length();
                    }
                    runs.push_back(run);
                }
                Column& run = runs.back();
                const double r = ball.boundary(part.cell.shell) + 0.5 * thick;
                const Matter& matter = matters[part.contents];
                const double volume = area * r * r * thick;
                const double tonnes = matter.density * volume;
                run.sum.tonnes += tonnes;
                run.sum.lowest = std::min(run.sum.lowest, part.cell.shell);
                run.sum.highest = std::max(run.sum.highest, part.cell.shell);
                run.sum.weight += matter.density;
                run.sum.middle += run.up * (r * tonnes);
                if (!is_firm(part.contents)) continue;
                run.low = run.sum.volume > 0.0 ? std::min(run.low, r) : r;
                run.high = std::max(run.high, r);
                run.sum.firm_middle += run.up * (r * volume);
                run.sum.volume += volume;
                run.sum.firm_weight += matter.density;
                if (is_wood(part.contents)) run.sum.wood_weight += matter.density;
                run.sum.strength += volume * matter.strength;
                run.sum.bend += volume * matter.bend;
            }
        }
    });
    auto body = std::make_shared<Body>();
    body->block_m = std::ldexp(thick, finer);
    body->finer = finer;
    std::unordered_map<DeepCellId, std::uint32_t> index;
    Vec3 middle;
    for (std::vector<Column>& runs : found) {
        for (Column& run : runs) {
            const auto [at, first] = index.try_emplace(run.sum.block, static_cast<std::uint32_t>(body->lumps.size()));
            run.lump = at->second;
            if (first) body->lumps.emplace_back().block = run.sum.block;
            Lump& lump = body->lumps[run.lump];
            body->runs.push_back({run.first, run.lump});
            lump.lowest = std::min(lump.lowest, run.sum.lowest);
            lump.highest = std::max(lump.highest, run.sum.highest);
            lump.middle += run.sum.middle;
            lump.firm_middle += run.sum.firm_middle;
            lump.tonnes += run.sum.tonnes;
            lump.weight += run.sum.weight;
            lump.firm_weight += run.sum.firm_weight;
            lump.wood_weight += run.sum.wood_weight;
            lump.volume += run.sum.volume;
            lump.strength += run.sum.strength;
            lump.bend += run.sum.bend;
        }
    }
    for (Lump& lump : body->lumps) {
        middle += lump.middle;
        lump.middle = lump.middle / lump.tonnes;
        if (!lump.is_firm()) continue;
        lump.firm_middle = lump.firm_middle / lump.volume;
        lump.far = lump.firm_middle;
    }
    body->add_up();
    middle = middle / body->tonnes;
    std::vector<double> away(body->lumps.size(), -1.0);
    for (const std::vector<Column>& runs : found) {
        for (const Column& run : runs) {
            if (run.sum.volume <= 0.0) continue;
            for (const double r : {run.low, run.high}) {
                const Vec3 place = run.up * r;
                const double from = (place - middle).length();
                if (from <= away[run.lump]) continue;
                away[run.lump] = from;
                body->lumps[run.lump].far = place;
            }
        }
    }
    return body;
}

void Body::add_up() {
    tonnes = 0.0;
    lowest = 0xFFFFFFFFu;
    highest = 0;
    for (const Lump& lump : lumps) {
        tonnes += lump.tonnes;
        lowest = std::min(lowest, lump.lowest);
        highest = std::max(highest, lump.highest);
    }
}

Body::Half Body::half(std::span<const FallingPiece::Part> parts, const std::vector<char>& takes, char which) const {
    Half out;
    auto body = std::make_shared<Body>();
    body->block_m = block_m;
    body->finer = finer;
    std::vector<std::uint32_t> number(lumps.size());
    for (std::size_t i = 0; i < lumps.size(); ++i) {
        if (takes[i] != which) continue;
        number[i] = static_cast<std::uint32_t>(body->lumps.size());
        body->lumps.push_back(lumps[i]);
    }
    for (std::size_t k = 0; k < runs.size(); ++k) {
        if (takes[runs[k].lump] != which) continue;
        const std::size_t first = runs[k].first, end = k + 1 < runs.size() ? runs[k + 1].first : parts.size();
        body->runs.push_back({static_cast<std::uint32_t>(out.parts.size()), number[runs[k].lump]});
        out.parts.insert(out.parts.end(), parts.begin() + static_cast<std::ptrdiff_t>(first),
                         parts.begin() + static_cast<std::ptrdiff_t>(end));
    }
    body->add_up();
    out.body = std::move(body);
    return out;
}

}  // namespace sphorex::terrain::fall
