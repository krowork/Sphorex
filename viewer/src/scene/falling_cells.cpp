// How the cells that fall are seen: see falling_cells.hpp.
#include "scene/falling_cells.hpp"

#include "scene/deep_params.hpp"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <map>
#include <utility>

namespace sphorex::viewer {

std::vector<std::shared_ptr<const ChunkMesh>> falling_meshes(const DeepBall& ball,
                                                             const terrain::FallingPiece& piece) {
    return falling_meshes(ball, piece.parts);
}

std::vector<std::shared_ptr<const ChunkMesh>> falling_meshes(const DeepBall& ball,
                                                             std::span<const terrain::FallingPiece::Part> parts) {
    std::map<ChunkKey, ChunkCells> chunks;
    for (const terrain::FallingPiece::Part& part : parts) {
        const ChunkCell cell = ball.cell_of(part.cell);
        const auto [found, first] = chunks.try_emplace(cell.key);
        ChunkCells& cells = found->second;
        if (first) {
            const std::uint32_t count = ball.cell_count(cell.key);
            cells.key = cell.key;
            cells.cells.assign(count, static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
        }
        cells.set(cell.local, part.contents, static_cast<std::uint32_t>(cells.cells.size()));
    }
    std::vector<std::shared_ptr<const ChunkMesh>> out;
    for (auto& [key, cells] : chunks) {
        cells.compact();
        const ChunkGeometry geometry = ball.geometry(key);
        // Air all around: the faces between two of its chunks are made too.
        ChunkHalo halo;
        halo.sides.assign(chunk_topology(key.cell_depth() - key.quad_depth()).borders.size() * geometry.layers(),
                          static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
        halo.above.assign(geometry.columns.size(), static_cast<std::uint8_t>(terrain::DeepMaterial::Air));
        halo.below = halo.above;
        out.push_back(std::make_shared<const ChunkMesh>(
            build_chunk_mesh(geometry, cells, halo, terrain::deep_material_kinds(), {.skirt_cells = 0})));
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
    if (!piece.flight) drawn.look.down = piece.fallen * cell_m;
    if (drawn.look.carried || !on_grid_ || (!drawn.look.on_grid && !return_to_grid(drawn, piece))) {
        drawn.look.on_grid = drawn.returns = false;
        drawn.look.turn = piece.turn;
        if (piece.flight) drawn.look.flown = piece.flight->flown;
        return;
    }
    if (piece.flight || piece.turn) {
        if (piece.flight) {
            fly(drawn, ball, piece, seconds);
        } else {
            turn(drawn, ball, piece, seconds);
        }
        if (drawn.returns && !drawn.look.next_meshes.empty()) {
            // Whole there at once, where it was seen until now.
            drawn.t = drawn.lasts;
            fade(drawn, cell_m, 0.0);
            drawn.returns = false;
            drawn.look.on_grid = true;
        }
        return;
    }
    if (drawn.t >= drawn.lasts && piece.room > drawn.next) {
        drawn.look.from_meshes = drawn.look.next_meshes;
        drawn.from = drawn.next;
        drawn.next = piece.room;
        drawn.t = 0.0;
        // As long as it takes to get there.
        const double way = (drawn.next - piece.fallen) * cell_m;
        drawn.lasts = std::clamp(piece.speed > 0.0 ? way / piece.speed : kFadeMost, kFadeLeast, kFadeMost);
    }
    fade(drawn, cell_m, seconds);
}

bool FallingCells::return_to_grid(Drawn& drawn, const terrain::FallingPiece& piece) {
    if (drawn.returns) return true;
    if (drawn.made.valid()) {
        // It is of where it was then.
        if (drawn.made.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        drawn.made = {};
    }
    drawn.look.from_meshes.clear();
    drawn.look.next_meshes.clear();
    drawn.from = drawn.next = 0;
    drawn.t = drawn.lasts = drawn.turned = 0.0;
    drawn.in.clear();
    if (piece.flight || (piece.turn && piece.turn->angle > 0.0)) {
        drawn.returns = true;
        return true;
    }
    drawn.look.from_meshes = drawn.look.next_meshes = drawn.look.meshes;
    drawn.from = drawn.next = static_cast<std::uint32_t>(piece.fallen);
    drawn.look.on_grid = true;
    return true;
}

void FallingCells::come_in(Drawn& drawn, std::vector<std::shared_ptr<const ChunkMesh>> meshes, double lasts) {
    drawn.look.from_meshes = std::exchange(drawn.look.next_meshes, std::move(meshes));
    drawn.from = std::exchange(drawn.next, 0);
    drawn.t = 0.0;
    drawn.lasts = lasts;
}

void FallingCells::fly(Drawn& drawn, const DeepBall& ball, const terrain::FallingPiece& piece, double seconds) {
    drawn.look.turn = piece.turn;
    drawn.look.flown = piece.flight->flown;
    if (!piece.landed.empty()) {
        // What was being made is not waited for: it goes with the look.
        come_in(drawn, falling_meshes(ball, piece.landed), kFadeFlown);
    } else {
        if (drawn.made.valid() && drawn.t >= drawn.lasts &&
            drawn.made.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            come_in(drawn, drawn.made.get(), kFadeFlown);
        }
        if (!drawn.made.valid()) {
            std::vector<terrain::FallingPiece::Part> parts = terrain::flown_cells(ball, piece);
            std::vector<DeepCellId> in;
            for (const terrain::FallingPiece::Part& part : parts) in.push_back(part.cell);
            std::ranges::sort(in);
            if (in != drawn.in) {
                drawn.in = std::move(in);
                drawn.made = std::async(std::launch::async,
                                        [&ball, parts = std::move(parts)] { return falling_meshes(ball, parts); });
            }
        }
    }
    fade(drawn, ball.shell_thickness(), seconds);
}

void FallingCells::turn(Drawn& drawn, const DeepBall& ball, const terrain::FallingPiece& piece, double seconds) {
    drawn.look.turn = piece.turn;
    if (!piece.landed.empty()) {
        // What was being made is not waited for: it goes with the look.
        come_in(drawn, falling_meshes(ball, piece.landed), kFadeTurn);
    } else if (drawn.made.valid()) {
        if (drawn.t >= drawn.lasts && drawn.made.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            come_in(drawn, drawn.made.get(), kFadeTurn);
        }
    }
    if (piece.landed.empty() && !drawn.made.valid() && piece.turn->angle > drawn.turned) {
        if (!drawn.tree) drawn.tree = std::make_shared<const terrain::FallingPiece>(piece);
        drawn.turned = piece.turn->angle;
        drawn.made = std::async(std::launch::async, [&ball, tree = drawn.tree, turn = *piece.turn] {
            return falling_meshes(ball, terrain::turned_cells(ball, *tree, turn));
        });
    }
    fade(drawn, ball.shell_thickness(), seconds);
}

void FallingCells::fade_stopped(const DeepBall& ball, double seconds) {
    for (Drawn& drawn : looks_) {
        if (drawn.look.stopped) fade(drawn, ball.shell_thickness(), seconds);
    }
}

void FallingCells::fly(const DeepBall& ball, const std::vector<terrain::FallingPiece>& falling, double seconds) {
    for (const terrain::FallingPiece& piece : falling) {
        if (!piece.flight) continue;
        const auto found = std::ranges::find(looks_, piece.number, [](const Drawn& d) { return d.look.number; });
        if (found != looks_.end()) move(*found, ball, piece, seconds);  // else it will be where it is by then
    }
}

void FallingCells::advance(const DeepBall& ball, const std::vector<terrain::FallingPiece>& falling,
                           const std::vector<terrain::FallingPiece>& stopped, double seconds) {
    const double cell_m = ball.shell_thickness();
    for (Drawn& drawn : looks_) {
        if (drawn.look.carried && drawn.made.valid() &&
            drawn.made.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            drawn.look.meshes = drawn.made.get();
        }
    }
    for (Drawn& drawn : looks_) {
        if (!drawn.look.stopped) continue;
        drawn.linger -= seconds;
        if (drawn.look.turn) drawn.look.whole = std::clamp(drawn.linger / kLingerS, 0.0, 1.0);
        fade(drawn, cell_m, seconds);
    }
    std::erase_if(looks_, [](const Drawn& d) { return d.look.stopped && d.linger <= 0.0; });
    const auto show = [&](const terrain::FallingPiece& piece) -> Drawn& {
        const auto found = std::ranges::find(looks_, piece.number, [](const Drawn& d) { return d.look.number; });
        if (found != looks_.end()) return *found;
        Look& look = looks_.emplace_back().look;
        look.number = piece.number;
        if (!piece.flight && piece.parts.size() > kManyCells) {
            look.carried = true;
            looks_.back().made = std::async(std::launch::async, [&ball, parts = piece.parts] { return falling_meshes(ball, parts); });
            return looks_.back();
        }
        look.meshes = falling_meshes(ball, piece);
        look.on_grid = on_grid_;
        if (!on_grid_) return looks_.back();
        if (!piece.flight && piece.turn && piece.turn->angle > 0.0) {
            // Broken off another as it turned: made as it is by now, that one
            // is seen meanwhile.
            return looks_.back();
        }
        look.from_meshes = look.next_meshes = look.meshes;
        looks_.back().from = looks_.back().next = static_cast<std::uint32_t>(piece.fallen);
        return looks_.back();
    };
    // Those that broke are the pieces they broke into.
    const auto goes_on = [&](std::uint64_t number) {
        const auto is = [&](const terrain::FallingPiece& piece) { return piece.number == number; };
        return std::ranges::any_of(falling, is) || std::ranges::any_of(stopped, is);
    };
    for (Drawn& drawn : looks_) {
        if (drawn.look.stopped || goes_on(drawn.look.number)) continue;
        drawn.look.stopped = true;
        drawn.linger = drawn.look.turn ? kBrokenS : 0.0;
    }
    for (const terrain::FallingPiece& piece : falling) move(show(piece), ball, piece, seconds);
    for (const terrain::FallingPiece& piece : stopped) {
        Drawn& drawn = show(piece);
        drawn.t = std::max(drawn.t, drawn.next < piece.room ? drawn.lasts : 0.0);
        move(drawn, ball, piece, seconds);
        drawn.look.stopped = true;
        drawn.linger = std::max(kLingerS, drawn.lasts - drawn.t);
    }
}

bool FallingCells::making() const {
    return std::ranges::any_of(looks_, [](const Drawn& d) { return d.look.carried && !d.look.stopped && d.made.valid(); });
}

std::vector<FallingCells::Look> FallingCells::looks() const {
    std::vector<Look> out;
    out.reserve(looks_.size());
    for (const Drawn& drawn : looks_) out.push_back(drawn.look);
    return out;
}

namespace {

/// It goes by this much faster or slower at most, to be as far behind as it should.
constexpr double kMostHaste = 0.5;
/// And makes up for what it is off in about so long (s).
constexpr double kHasteS = 0.2;

const FallingCells::Look* look_of(const std::vector<FallingCells::Look>& looks, std::uint64_t number) {
    const auto found = std::ranges::find(looks, number, &FallingCells::Look::number);
    return found != looks.end() ? &*found : nullptr;
}

/// Where it stood when it was let loose?
bool has_not_moved(const FallingCells::Look& look) { return look.down == 0.0 && !look.turn && !look.flown; }

/// A piece some of the way from a look to a later one.
FallingCells::Look between(const FallingCells::Look& from, const FallingCells::Look& to, double share) {
    const auto mix = [share](double a, double b) { return a + (b - a) * share; };
    FallingCells::Look out = from;
    out.down = mix(from.down, to.down);
    out.whole = mix(from.whole, to.whole);
    if (from.next_meshes == to.next_meshes && from.next == to.next) out.share = mix(from.share, to.share);
    if (to.turn) {
        // Turning since, or about another edge: from there on.
        const bool same = from.turn && from.turn->pivot == to.turn->pivot && from.turn->axis == to.turn->axis;
        if (same || !from.turn) {
            out.turn = to.turn;
            out.turn->angle = mix(same ? from.turn->angle : 0.0, to.turn->angle);
        }
    }
    if (from.flown && to.flown) out.flown = *from.flown + (*to.flown - *from.flown) * share;
    return out;
}

}  // namespace

void FallingSeen::add(std::vector<FallingCells::Look> looks, double seconds) {
    if (states_.empty()) {
        show(std::move(looks));
        return;
    }
    states_.push_back({states_.back().at + seconds, std::move(looks)});
}

void FallingSeen::show(std::vector<FallingCells::Look> looks) {
    states_.clear();
    states_.push_back({0.0, std::move(looks)});
    now_ = 0.0;
}

void FallingSeen::advance(double seconds, std::optional<double> coming) {
    if (states_.empty()) return;
    const double last = states_.back().at;
    const double due = (coming ? last + *coming - kBehindS : last) - now_ - seconds;
    now_ = std::min(last, now_ + seconds * (1.0 + std::clamp(due / kHasteS, -kMostHaste, kMostHaste)));
    while (states_.size() > 1 && states_[1].at <= now_) states_.pop_front();
}

std::vector<FallingCells::Look> FallingSeen::looks() const {
    if (states_.empty()) return {};
    const State& from = states_.front();
    std::vector<FallingCells::Look> out = from.looks;
    if (states_.size() == 1) return out;
    const State& to = states_[1];
    const double share = to.at > from.at ? std::clamp((now_ - from.at) / (to.at - from.at), 0.0, 1.0) : 1.0;
    for (FallingCells::Look& look : out) {
        if (const FallingCells::Look* later = look_of(to.looks, look.number)) look = between(look, *later, share);
    }
    // Let loose since: its cells may be gone from the world by now.
    for (auto state = std::next(states_.begin()); state != states_.end(); ++state) {
        for (const FallingCells::Look& look : state->looks) {
            if (has_not_moved(look) && look_of(out, look.number) == nullptr) out.push_back(look);
        }
    }
    return out;
}

}  // namespace sphorex::viewer
