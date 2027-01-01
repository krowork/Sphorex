// The falling cells, each part of them in its turn: see cell_fall.hpp.
#include "sphorex/terrain/cell_fall.hpp"

#include "cell_blast.hpp"
#include "cell_rough.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace sphorex::terrain {

namespace fall {

/// The parts, and what each has to know of what the others did.
class Engine {
public:
    Engine(const DeepBall& ball, CellFall::Read read, CellFall::Write write, const Matters& matters)
        : cells(ball, std::move(read), std::move(write), matters) {
        if (Rough::is_for(ball)) rough.emplace(cells);
        cells.on_write = [this](std::span<const CellEdit> edits) {
            pieces.forget_blows(edits);
            forget();
            pieces.written(edits);
            if (rough) rough->written(edits);
        };
    }
    // They hold each other.
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    /// Cells are not as they were: what was being worked out begins again.
    void begin_again() {
        cells.forget_firm();
        forget();
        for (const DeepCellId& cell : loose.begin_again()) bearing.bear(cell);
        pieces.keep_loosening();
        if (rough) rough->begin_again();
    }
    [[nodiscard]] bool searched() const noexcept {
        return blasts.done() && (!rough || rough->done()) && loose.done() && bearing.done() && pieces.blows_known();
    }

    Cells cells;
    Loose loose{cells};
    Bearing bearing{cells, loose};
    Pieces pieces{cells, loose, bearing, [this] { begin_again(); },
                  [this](std::span<const FallingPiece::Part> parts) { if (rough) rough->lies(parts); }};
    Blasts blasts{cells, pieces};
    std::optional<Rough> rough;  ///< of fine cells

private:
    void forget() {
        blasts.forget_blow();
        bearing.begin_again();
    }
};

}  // namespace fall

using namespace fall;

CellFall::CellFall(const DeepBall& ball, Read read, Write write, const Matters& matters)
    : engine_(std::make_unique<Engine>(ball, std::move(read), std::move(write), matters)) {}

CellFall::~CellFall() = default;

namespace {

/// How many times finer than kCellM the cells are.
double finer(const DeepBall& ball) noexcept { return std::max(1.0, CellFall::kCellM / ball.shell_thickness()); }

}  // namespace

std::size_t CellFall::most_cells(const DeepBall& ball) noexcept {
    const double cells = static_cast<double>(kMostCells) * std::pow(finer(ball), 3.0);
    return static_cast<std::size_t>(std::min(cells, static_cast<double>(kMostFine)));
}

int CellFall::leaf_reach(const DeepBall& ball) noexcept {
    return static_cast<int>(std::ceil(kLeafReach * finer(ball)));
}

void CellFall::edited(std::span<const DeepCellId> cells) {
    engine_->cells.all_written();
    // What was found so far may be so no more.
    engine_->cells.forget_known();
    engine_->pieces.forget_blows();
    engine_->begin_again();
    if (engine_->rough) engine_->rough->edited(cells);
    const Cells& now = engine_->cells;
    for (const DeepCellId& cell : cells) {
        const std::uint8_t contents = now.known(cell);
        if (!is_open(contents)) {
            if (is_firm(contents)) engine_->bearing.bear(cell);
            continue;
        }
        for (const DeepCellId& next : now.beside(cell)) {
            const std::uint8_t holds = now.known(next);
            if (!is_open(holds)) engine_->loose.look_at(next, holds);
            if (is_firm(holds)) engine_->bearing.bear(next);
        }
    }
}

std::vector<DeepCellId> CellFall::crater(const Vec3& place, double tnt_kg) const {
    return engine_->blasts.crater(place, tnt_kg);
}

std::vector<FallingPiece::Part> CellFall::held_in(std::span<const DeepCellId> cells) const {
    return engine_->cells.held_in(cells);
}

void CellFall::exploded(const Vec3& place, double tnt_kg, std::span<const FallingPiece::Part> crater) {
    std::vector<DeepCellId> cells;
    for (const FallingPiece::Part& part : crater) cells.push_back(part.cell);
    edited(cells);
    engine_->blasts.exploded(place, tnt_kg, crater);
}

std::vector<DeepCellId> CellFall::explode(const Vec3& place, double tnt_kg) {
    const std::vector<DeepCellId> cells = crater(place, tnt_kg);
    const std::vector<FallingPiece::Part> held = held_in(cells);
    std::vector<CellEdit> edits;
    for (const DeepCellId& cell : cells) edits.push_back({cell, kAir});
    engine_->cells.write(edits);
    exploded(place, tnt_kg, held);
    return cells;
}

bool CellFall::searched() const noexcept { return engine_->searched(); }

std::vector<DeepCellId> CellFall::search(std::size_t most) {
    Engine& e = *engine_;
    std::vector<DeepCellId> left;
    for (std::size_t looked = 0; looked < most && !searched(); ++looked) {
        if (e.pieces.look_blows(left)) continue;  // a piece waits for it
        if (e.blasts.look(left)) continue;  // before what it pushes falls straight down
        if (e.rough && !e.rough->done()) {
            if (e.pieces.loosening()) {
                const std::optional<bool> falls = e.pieces.let_loosened(left);
                if (!falls) break;  // it is being made ready
                if (*falls) {
                    e.rough->taken();
                } else {
                    e.rough->hold();
                }
            } else if (std::optional<std::vector<FallingPiece::Part>> found = e.rough->look(left)) {
                e.pieces.loosen(std::move(*found));
            }
            continue;
        }
        if (e.loose.done()) {
            (void)e.bearing.look(left);
            continue;
        }
        const std::optional<Loose::Found> found = e.loose.look();
        if (!found) continue;
        if (!e.pieces.let_loose(found->cells, left)) {
            // They rest on something as they are.
            e.loose.hold(found->cells);
        } else if (found->collapses) {
            e.bearing.look_beside(found->cells);
        }
    }
    if (searched()) {
        e.cells.forget_known();
        if (e.rough) e.rough->forget_known();
    }
    return left;
}

void CellFall::keep_from(const std::optional<Vec3>& place) { engine_->pieces.keep_from(place); }

std::vector<FallingPiece> CellFall::step(double seconds, bool written, std::span<const std::uint64_t> waiting) {
    if (written) engine_->cells.all_written();
    if (still()) {
        engine_->pieces.calm();
        engine_->cells.forget_columns();
    }
    // Water may have run in since; but what lies down is still being looked at.
    if (searched() && !engine_->pieces.lying()) {
        engine_->cells.forget_known();
        if (engine_->rough) engine_->rough->forget_known();
    }
    return engine_->pieces.step(seconds, waiting);
}

const std::vector<FallingPiece>& CellFall::falling() const noexcept { return engine_->pieces.falling(); }

std::size_t CellFall::flying() const noexcept { return engine_->pieces.flying(); }

void CellFall::settle() {
    while (!still()) {
        (void)search(kMostCells);
        (void)step(1.0);
    }
}

}  // namespace sphorex::terrain
