// How what a blast threw flies and comes down: see cell_pieces.hpp.
#include "cell_pieces.hpp"

#include <algorithm>
#include <utility>

namespace sphorex::terrain {

std::vector<FallingPiece::Part> flown_cells(const DeepBall& ball, const FallingPiece& piece) {
    std::vector<std::pair<double, FallingPiece::Part>> order;  // the lowest first
    for (const FallingPiece::Part& part : piece.parts) {
        const Vec3 place = piece.turn->turned(fall::middle_of(ball, part.cell), piece.turn->angle) + piece.flight->flown;
        const std::optional<DeepCellId> cell = ball.locate(place);
        if (cell) order.push_back({place.length(), {*cell, firmest(part.fill()), CellShape::Normal}});
    }
    std::ranges::stable_sort(order, {}, [](const auto& its) { return its.first; });
    std::vector<FallingPiece::Part> out;
    for (auto& [high, part] : order) {
        while (std::ranges::find(out, part.cell, &FallingPiece::Part::cell) != out.end()) ++part.cell.shell;
        if (part.cell.shell < ball.num_shells() && ball.shell_depth(part.cell.shell) == part.cell.depth) out.push_back(part);
    }
    return out;
}

namespace fall {

namespace {

/// Off the side of something, it keeps so much of its speed, back.
constexpr double kBounce = 0.25;
/// It moves in steps this long at most (s) and this many cells.
constexpr double kStepS = 0.02;
constexpr double kStepCells = 0.4;
/// Come down into something firm, it lies on that, if it is no higher (cells).
constexpr int kMostUp = 4;

}  // namespace

Vec3 Pieces::middle_of_all(std::span<const FallingPiece::Part> parts) const {
    Vec3 middle;
    for (const FallingPiece::Part& part : parts) middle += middle_of(ball_, part.cell);
    return middle / static_cast<double>(parts.size());
}

void Pieces::let_fly(std::vector<FallingPiece::Part> parts, const Vec3& velocity, const Vec3& axis, double spin) {
    FallingPiece piece;
    piece.number = next_number();
    for (const FallingPiece::Part& part : parts) piece.weight_ += cells_.weight_of(part.fill());
    piece.turn = Turn{.pivot = middle_of_all(parts), .axis = axis, .angle = 0.0, .speed = spin};
    piece.flight = FallingPiece::Flight{.flown = {}, .velocity = velocity};
    piece.motion = FallingPiece::Motion::Flies;
    piece.parts = std::move(parts);
    falling_.push_back(std::move(piece));
}

void Pieces::fly(double seconds) {
    const double cell_m = ball_.shell_thickness();
    using enum FallingPiece::Motion;
    for (FallingPiece& piece : falling_) {
        if (piece.motion != Flies) continue;
        FallingPiece::Flight& flight = *piece.flight;
        Turn& turn = *piece.turn;
        const auto any_at = [&](const Vec3& flown, double angle, const auto& is) {
            return std::ranges::any_of(piece.parts, [&](const FallingPiece::Part& part) {
                return is(turn.turned(middle_of(ball_, part.cell), angle) + flown);
            });
        };
        const auto firm = [&](const Vec3& place) { return cells_.firm_now(place); };
        const auto wet = [&](const Vec3& place) { return cells_.wet_now(place); };
        // The firm cells it would come into there.
        const auto under_at = [&](const Vec3& flown) {
            std::vector<DeepCellId> under;
            for (const FallingPiece::Part& part : piece.parts) {
                const Vec3 place = turn.turned(middle_of(ball_, part.cell), turn.angle) + flown;
                if (firm(place)) under.push_back(*ball_.locate(place));
            }
            std::ranges::sort(under);
            under.erase(std::unique(under.begin(), under.end()), under.end());
            return under;
        };
        // Does the side of what it would go into stand (stands())?
        const auto against = [&](const Vec3& flown, double angle) -> std::optional<bool> {
            for (const FallingPiece::Part& part : piece.parts) {
                const Vec3 place = turn.turned(middle_of(ball_, part.cell), angle) + flown;
                if (!firm(place)) continue;
                const Hit hit = hit_beside(piece, {*ball_.locate(place), place});
                if (!is_thick(hit.at, hit.ahead)) return stands(piece, hit);
            }
            return true;
        };
        for (double left = seconds; left > 0.0 && piece.motion == Flies;) {
            const Vec3 up = (turn.pivot + flight.flown).normalized();
            const double dt = std::min({left, kStepS, kStepCells * cell_m / std::max(1e-3, flight.velocity.length())});
            left -= dt;
            const Vec3 was = flight.velocity;
            flight.velocity = flight.velocity - up * (CellFall::kGravity * dt);
            const Vec3 to = flight.flown + flight.velocity * dt;
            const double angle = turn.angle + turn.speed * dt;
            if (any_at(to, angle, firm)) {
                const double rising = dot(flight.velocity, up);
                const Vec3 level = flight.velocity - up * rising;
                // What it was in already, as what came to lie there, lets it out.
                const bool inside = any_at(flight.flown, turn.angle, firm);
                if (!inside) {
                    if (std::vector<DeepCellId> under = under_at(flight.flown + up * (rising * dt));
                        rising <= 0.0 && !under.empty()) {
                        const std::optional<bool> stops = bears(piece, std::move(under));
                        if (!stops) {
                            flight.velocity = was;  // it waits on it
                            break;
                        }
                        piece.motion = Lies;
                    } else if (rising > 0.0 && any_at(flight.flown + up * (rising * dt), turn.angle, firm)) {
                        flight.velocity = level;
                    } else {
                        const std::optional<bool> stops = against(to, angle);
                        if (!stops) {
                            flight.velocity = was;  // it waits against it
                            break;
                        }
                        // The side of something: down along it. Or only what it turned into.
                        flight.velocity = level * -kBounce + up * rising;
                        turn.speed *= -kBounce;
                    }
                    continue;
                }
                if (rising <= 0.0) {
                    piece.motion = Lies;
                    continue;
                }
            }
            flight.flown = to;
            turn.angle = angle;
            if (any_at(to, angle, wet)) {
                const double speed = flight.velocity.length();
                if (speed > CellFall::kWaterSpeed) flight.velocity = flight.velocity * (CellFall::kWaterSpeed / speed);
                // What floats stays there.
                double takes = 0.0;
                for (const FallingPiece::Part& part : piece.parts) takes += cells_.share_of(part.fill());
                if (takes >= piece.weight_) piece.motion = Lies;
            }
        }
    }
}

void Pieces::land_thrown(std::vector<FallingPiece>& stopped) {
    std::unordered_map<DeepCellId, std::uint8_t> now;  // of those that land together
    std::vector<FallingPiece::Part> parts;
    const auto holds = [&](const DeepCellId& cell) {
        const auto found = now.find(cell);
        return found != now.end() ? found->second : firmest(cells_.known(cell));
    };
    for (FallingPiece& piece : falling_) {
        if (!piece.flight || piece.motion != FallingPiece::Motion::Lies) continue;
        // The lowest first: the others may lie on them.
        std::vector<std::pair<double, std::size_t>> order;
        const auto place = [&](std::size_t i) {
            return piece.turn->turned(middle_of(ball_, piece.parts[i].cell), piece.turn->angle) + piece.flight->flown;
        };
        for (std::size_t i = 0; i < piece.parts.size(); ++i) order.emplace_back(place(i).length(), i);
        std::ranges::sort(order);
        for (const auto& [high, i] : order) {
            std::optional<DeepCellId> cell = ball_.locate(place(i));
            if (!cell) continue;
            const std::uint8_t contents = firmest(piece.parts[i].fill());
            const bool floats = matters_[contents].density <= matters_[kWater].density;
            const auto depth = cell->depth;
            for (int n = 0; n < kMostUp && is_firm(holds(*cell)) && cell->shell + 1 < ball_.num_shells(); ++n) ++cell->shell;
            const auto lies = [&] {
                if (floats && holds(*cell) == kWater) return true;
                return cell->shell == 0 || is_firm(holds(FallingPiece::down(*cell, 1)));
            };
            std::uint32_t down = 0;
            while (down < CellFall::kDeep && !lies()) {
                --cell->shell;
                ++down;
            }
            // Where cells of another size begin, or with nothing under it, it is lost.
            if (ball_.shell_depth(cell->shell) != depth || down == CellFall::kDeep || is_firm(holds(*cell))) continue;
            now[*cell] = contents;
            piece.landed.push_back({*cell, contents, CellShape::Normal});
            parts.push_back(piece.landed.back());
        }
        stopped.push_back(std::exchange(piece, {}));
    }
    std::erase_if(falling_, [](const FallingPiece& piece) { return piece.parts.empty(); });
    // It weighs on what it lies on, which may be about to fall.
    for (const FallingPiece::Part& part : cells_.lie(parts, true)) {
        loose_.look_at(part.cell, part.contents);
        bearing_.bear(part.cell);
    }
}

}  // namespace fall

}  // namespace sphorex::terrain
