// What an explosion throws through the air, and where that comes down: see
// cell_fall.hpp.
#include "sphorex/random.hpp"
#include "sphorex/terrain/cell_fall.hpp"

#include "cell_fall_parts.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace sphorex::terrain {

namespace {

using namespace fall;

/// What is nearer to the charge than this, of how far its crater goes, is
/// blown to dust; of the rest, a piece is thrown for so many cells.
constexpr double kDust = 0.3;
constexpr std::size_t kCellsAPiece = 3;
/// A piece is of up to so many cells joined, of stone or wood, or of what
/// bears less than this bent (MPa).
constexpr std::uint64_t kBlock = 4;
constexpr std::uint64_t kClod = 2;
constexpr double kBlockMPa = 1.0;
/// How fast it is thrown (m/s), by the sixth root of the charge: as far as its
/// crater is wide, some three times over. More or less by these shares.
constexpr double kThrown = 5.0;
constexpr double kSlowest = 0.6, kFastest = 1.3;
/// Out of the ground, so steep (radians).
constexpr double kLeastRise = 0.6, kMostRise = 1.25;
constexpr double kMostSpin = 6.0;  ///< radians a second
/// Off the side of something, it keeps so much of its speed, back.
constexpr double kBounce = 0.25;
/// It moves in steps this long at most (s) and this many cells.
constexpr double kStepS = 0.02;
constexpr double kStepCells = 0.4;
/// Come down into something firm, it lies on that, if it is no higher (cells).
constexpr int kMostUp = 4;

}  // namespace

std::vector<FallingPiece::Part> flown_cells(const DeepBall& ball, const FallingPiece& piece) {
    std::vector<std::pair<double, FallingPiece::Part>> order;  // the lowest first
    for (const FallingPiece::Part& part : piece.parts) {
        const Vec3 place = piece.turn->turned(middle_of(ball, part.cell), piece.turn->angle) + piece.flight->flown;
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

std::vector<FallingPiece::Part> CellFall::held_in(std::span<const DeepCellId> cells) const {
    std::vector<FallingPiece::Part> out;
    out.reserve(cells.size());
    for (const DeepCellId& cell : cells) {
        const CellFill fill = read_(cell);
        out.push_back({cell, fill.contents, dry_shape(fill.shape), fill.rest});
    }
    return out;
}

void CellFall::throw_out(const Vec3& place, double kg, std::span<const FallingPiece::Part> crater) {
    // What is of the sea's ice would hold up all it touched.
    std::unordered_map<DeepCellId, const FallingPiece::Part*> may;
    std::vector<DeepCellId> from;
    double far = 0.0;
    for (const FallingPiece::Part& part : crater) far = std::max(far, (middle_of(ball_, part.cell) - place).length());
    for (const FallingPiece::Part& part : crater) {
        const std::uint8_t holds = firmest(part.fill());
        if (!is_firm(holds) || holds == static_cast<std::uint8_t>(DeepMaterial::SeaIce)) continue;
        if ((middle_of(ball_, part.cell) - place).length() < kDust * far) continue;
        may.emplace(part.cell, &part);
        from.push_back(part.cell);
    }
    // The same each time, for the same explosion.
    Random random(++number_);
    random.shuffle(std::span(from));
    const std::size_t most = std::min((may.size() + kCellsAPiece - 1) / kCellsAPiece, kMostThrown);
    for (std::size_t i = 0, count = 0; i < from.size() && count < most && thrown_.size() < kMostFlying; ++i) {
        if (!may.contains(from[i])) continue;
        const bool block = matters_[firmest(may.at(from[i])->fill())].strength >= kBlockMPa;
        const std::size_t cells = 1 + random.below(block ? kBlock : kClod);
        FallingPiece piece;
        std::vector<DeepCellId> with{from[i]};
        for (std::size_t k = 0; k < with.size(); ++k) {
            const auto found = may.find(with[k]);
            piece.parts.push_back(*found->second);
            may.erase(found);
            for (const DeepCellId& next : beside(with[k])) {
                if (with.size() < cells && may.contains(next) && std::ranges::find(with, next) == with.end()) with.push_back(next);
            }
        }
        piece.number = ++number_;
        Vec3 middle;
        for (const FallingPiece::Part& part : piece.parts) {
            middle += middle_of(ball_, part.cell);
            piece.weight_ += weight_of(part.fill());
        }
        middle = middle / static_cast<double>(piece.parts.size());
        // Away from the charge; what is beside or under it, up out of the ground.
        const Vec3 up = middle.normalized(), out = middle - place;
        const Vec3 side = cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
        const double around = random.uniform(0.0, 2.0 * std::numbers::pi);
        const Vec3 level = out - up * dot(out, up);
        const Vec3 ahead = level.length() > 0.2 ? level.normalized() : side * std::cos(around) + cross(up, side) * std::sin(around);
        const double rises = std::max(random.uniform(kLeastRise, kMostRise), std::atan2(dot(out, up), level.length()));
        const double speed = kThrown * std::pow(kg, 1.0 / 6.0) * random.uniform(kSlowest, kFastest);
        // Head over heels, more or less.
        const Vec3 axis = (cross(up, ahead) + ahead * random.uniform(-0.6, 0.6) + up * random.uniform(-0.6, 0.6)).normalized();
        piece.turn = Turn{.pivot = middle, .axis = axis, .angle = 0.0, .speed = random.uniform(0.2, 1.0) * kMostSpin};
        piece.flight = FallingPiece::Flight{.flown = {}, .velocity = (ahead * std::cos(rises) + up * std::sin(rises)) * speed};
        thrown_.push_back(std::move(piece));
        ++count;
    }
}

std::uint8_t CellFall::at_place(const Vec3& place) const {
    // Asked for each time: what was read is kept only while nothing is being
    // written, and this goes on meanwhile.
    const std::optional<DeepCellId> cell = ball_.locate(place);
    if (!cell) return kAir;
    const CellFill fill = read_(*cell);
    if (fill.shape == CellShape::Normal || within_shape(ball_, *cell, fill.shape, place)) return fill.contents;
    return fill.own_rest() ? fill.rest : kAir;
}

void CellFall::fly(double seconds) {
    const double cell_m = ball_.shell_thickness();
    for (FallingPiece& piece : thrown_) {
        FallingPiece::Flight& flight = *piece.flight;
        Turn& turn = *piece.turn;
        const auto contents_at = [&](const Vec3& flown, double angle, const auto& is) {
            return std::ranges::any_of(piece.parts, [&](const FallingPiece::Part& part) {
                return is(at_place(turn.turned(middle_of(ball_, part.cell), angle) + flown));
            });
        };
        for (double left = seconds; left > 0.0 && !flight.down;) {
            const Vec3 up = (turn.pivot + flight.flown).normalized();
            const double dt = std::min({left, kStepS, kStepCells * cell_m / std::max(1e-3, flight.velocity.length())});
            left -= dt;
            flight.velocity = flight.velocity - up * (kGravity * dt);
            const Vec3 to = flight.flown + flight.velocity * dt;
            const double angle = turn.angle + turn.speed * dt;
            if (contents_at(to, angle, is_firm)) {
                const double rising = dot(flight.velocity, up);
                const Vec3 level = flight.velocity - up * rising;
                // What it was in already, as what came to lie there, lets it out.
                const bool inside = contents_at(flight.flown, turn.angle, is_firm);
                if (!inside) {
                    if (rising <= 0.0 && contents_at(flight.flown + up * (rising * dt), turn.angle, is_firm)) {
                        flight.down = true;
                    } else if (rising > 0.0 && contents_at(flight.flown + up * (rising * dt), turn.angle, is_firm)) {
                        flight.velocity = level;
                    } else {
                        // The side of something: down along it. Or only what it turned into.
                        flight.velocity = level * -kBounce + up * rising;
                        turn.speed *= -kBounce;
                    }
                    continue;
                }
                if (rising <= 0.0) {
                    flight.down = true;
                    continue;
                }
            }
            flight.flown = to;
            turn.angle = angle;
            if (contents_at(to, angle, [](std::uint8_t c) { return c == kWater; })) {
                const double speed = flight.velocity.length();
                if (speed > kWaterSpeed) flight.velocity = flight.velocity * (kWaterSpeed / speed);
                // What floats stays there.
                double takes = 0.0;
                for (const FallingPiece::Part& part : piece.parts) takes += share_of(part.fill());
                flight.down = takes >= piece.weight_;
            }
        }
    }
}

void CellFall::land_thrown(std::vector<FallingPiece>& stopped) {
    std::unordered_map<DeepCellId, std::uint8_t> now;  // of those that land together
    std::vector<CellEdit> edits;
    const auto holds = [&](const DeepCellId& cell) {
        const auto found = now.find(cell);
        return found != now.end() ? found->second : firmest(known(cell));
    };
    for (FallingPiece& piece : thrown_) {
        if (!piece.flight->down) continue;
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
            while (down < kDeep && !lies()) {
                --cell->shell;
                ++down;
            }
            // Where cells of another size begin, or with nothing under it, it is lost.
            if (ball_.shell_depth(cell->shell) != depth || down == kDeep || is_firm(holds(*cell))) continue;
            now[*cell] = contents;
            edits.push_back({*cell, contents, CellShape::Normal});
            piece.landed.push_back({*cell, contents, CellShape::Normal});
        }
        stopped.push_back(std::move(piece));
        piece.flight.reset();
    }
    std::erase_if(thrown_, [](const FallingPiece& piece) { return !piece.flight; });
    if (edits.empty()) return;
    write(edits);
    // It weighs on what it lies on, which may be about to fall.
    for (const CellEdit& edit : edits) {
        firm_seeds_.insert(edit.id);
        bear(edit.id);
    }
}

}  // namespace sphorex::terrain
