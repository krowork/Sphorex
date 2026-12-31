// Whether what falls breaks as it stops, and where: see cell_pieces.hpp.
#include "cell_pieces.hpp"

#include "../parallel.hpp"
#include "cell_mechanics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace sphorex::terrain::fall {

namespace {

/// Of the energy it stops with, what goes into bending it where it breaks; the
/// rest goes into the ground, and into bending all the rest of it.
constexpr double kIntoCrack = 0.25;
/// The halves of what turned over come this far apart, if there is room, in
/// cells: less, and they would lie joined again.
constexpr double kApart = 1.25;
/// Turned by less than this (radians), they do not.
constexpr double kApartTurn = 0.5;
/// Straight down, the ways cracks may run, all around.
constexpr std::size_t kCrackWays = 12;

/// A cell of the piece, where it came down to.
struct Bit {
    Vec3 place;
    double tonnes = 0.0;
    double area = 0.0;  ///< of its cell on the ground (m²)
    bool firm = false;
    const Body::Lump* lump = nullptr;  ///< or a block of it
};

/// Two of its cells joined to each other, both firm.
struct Joint {
    std::uint32_t a = 0, b = 0;
    double area = 0.0;  ///< of the side they share (m²)
    double tall = 0.0;  ///< how high it is, or how deep if one is over the other (m)
    const Matter* matter = nullptr;  ///< the weaker's
};

/// What would have to break between two slices of it.
struct Cut {
    double at = 0.0;  ///< how far along (m)
    double area = 0.0, first = 0.0, second = 0.0;
    double low = std::numeric_limits<double>::infinity(), high = -low;
    double strength = 0.0, bend = 0.0;
    double beyond = 0.0, moment = 0.0, moment2 = 0.0;  ///< tonnes past it, by how far along they are, and its square
};

/// A piece cut into slices one cell thick along a way, bent across it.
struct Beam {
    Vec3 along;
    double from = 0.0, to = 0.0, width = 0.0;
    std::vector<Cut> cuts;  ///< the first before slice 1

    [[nodiscard]] std::size_t slice(const Vec3& place) const {
        return static_cast<std::size_t>(std::max(0.0, std::floor((dot(place, along) - from) / width + 0.5)));
    }
};

Beam beam_of(const std::vector<Bit>& bits, const std::vector<Joint>& joints, const Vec3& along, const Vec3& across,
             double width) {
    Beam beam;
    beam.along = along;
    beam.width = width;
    beam.from = std::numeric_limits<double>::infinity();
    beam.to = -beam.from;
    for (const Bit& bit : bits) {
        if (!bit.firm) continue;
        const double s = dot(bit.place, along);
        beam.from = std::min(beam.from, s);
        beam.to = std::max(beam.to, s);
    }
    const auto last = static_cast<std::size_t>(std::floor((beam.to - beam.from) / width + 0.5));
    beam.cuts.resize(last);
    for (std::size_t k = 0; k < last; ++k) beam.cuts[k].at = beam.from + (static_cast<double>(k) + 0.5) * width;
    if (last == 0) return beam;
    for (const Bit& bit : bits) {
        const std::size_t in = std::min(last, beam.slice(bit.place));
        if (in == 0) continue;
        const double s = dot(bit.place, along);
        Cut& cut = beam.cuts[in - 1];
        cut.beyond += bit.tonnes;
        cut.moment += bit.tonnes * s;
        cut.moment2 += bit.tonnes * s * s;
    }
    for (std::size_t k = last - 1; k-- > 0;) {
        beam.cuts[k].beyond += beam.cuts[k + 1].beyond;
        beam.cuts[k].moment += beam.cuts[k + 1].moment;
        beam.cuts[k].moment2 += beam.cuts[k + 1].moment2;
    }
    // Of blocks, what is firm in them is spread over the cuts beside each: as much
    // of it as there is in a slice, over how wide that is.
    for (const Bit& bit : bits) {
        if (!bit.lump || !bit.firm) continue;
        const Body::Lump& lump = *bit.lump;
        const double at = (dot(bit.place, along) - beam.from) / width - 0.5, y = dot(bit.place, across);
        const double tall = std::cbrt(lump.volume);
        const double before = std::floor(at);
        for (const auto& [k, share] : {std::pair{before, before + 1.0 - at}, std::pair{before + 1.0, at - before}}) {
            if (k < 0.0 || k >= static_cast<double>(last) || share <= 0.0) continue;
            Cut& cut = beam.cuts[static_cast<std::size_t>(k)];
            const double area = share * lump.volume / width;
            cut.area += area;
            cut.first += area * y;
            cut.second += area * (y * y + tall * tall / 12.0);
            cut.low = std::min(cut.low, y - 0.5 * tall);
            cut.high = std::max(cut.high, y + 0.5 * tall);
            cut.strength += share * lump.strength / width;
            cut.bend += share * lump.bend / width;
        }
    }
    for (const Joint& joint : joints) {
        const Vec3 &a = bits[joint.a].place, &b = bits[joint.b].place;
        const auto [low, high] = std::minmax({beam.slice(a), beam.slice(b)});
        if (low == high) continue;
        const double area = joint.area * std::abs(dot((b - a).normalized(), along));
        const double y = 0.5 * dot(a + b, across);
        for (std::size_t k = low; k < std::min(high, last); ++k) {
            Cut& cut = beam.cuts[k];
            cut.area += area;
            cut.first += area * y;
            cut.second += area * (y * y + joint.tall * joint.tall / 12.0);
            cut.low = std::min(cut.low, y - 0.5 * joint.tall);
            cut.high = std::max(cut.high, y + 0.5 * joint.tall);
            cut.strength += area * joint.matter->strength;
            cut.bend += area * joint.matter->bend;
        }
    }
    return beam;
}

/// The place that is bent most for what it holds, of those that break.
struct Crack {
    double worst = 0.0;
    double share = 0.0;  ///< of its speed, what is left of it
    Vec3 along;
    double at = 0.0;

    /// Bent by that much (for the same blow, in all), with so much energy (kJ).
    void look(const Beam& beam, const Cut& cut, double bent, double energy) {
        if (cut.area <= 0.0 || bent <= 0.0) return;
        const double middle = cut.first / cut.area;
        const double farthest = std::max(cut.high - middle, middle - cut.low);
        const double depth = cut.high - cut.low;
        // Shorter than thick, it is crushed or pushed, not bent.
        if (cut.at - beam.from < depth || beam.to - cut.at < depth) return;
        const double modulus = (cut.second - cut.area * middle * middle) / farthest;
        const double strength = cut.strength / cut.area;
        const double holds = strength * modulus;
        if (holds <= 0.0 || bent / holds <= worst) return;
        const double takes = 1000.0 * holds * cut.bend / cut.area;
        if (kIntoCrack * energy <= takes) return;
        worst = bent / holds;
        share = std::sqrt(1.0 - takes / energy);
        along = beam.along;
        at = cut.at;
    }
};

}  // namespace

bool Pieces::breaks(FallingPiece& piece, const Contact* contact) {
    if (piece.light_ || crowded(broken_.size())) return false;
    const FallingPiece::Tipping& t = *piece.tipping_;
    const Vec3 up = t.middle.normalized();
    const Body* body = piece.body_.get();
    const double cell_m = body ? body->block_m : ball_.shell_thickness();

    std::vector<Bit> bits;
    std::unordered_map<DeepCellId, std::uint32_t> index;
    if (body) {
        for (const Body::Lump& lump : body->lumps) {
            const Vec3& at = lump.is_firm() ? lump.firm_middle : lump.middle;
            bits.push_back({come_down(ball_, at, piece.room), lump.tonnes, cell_m * cell_m, lump.is_firm(), &lump});
        }
    }
    for (const FallingPiece::Part& part : body ? std::span<const FallingPiece::Part>{} : std::span(piece.parts)) {
        const DeepCellId cell = FallingPiece::down(part.cell, piece.room);
        const double area = cells_.area_of(cell);
        if (is_firm(part.contents)) index.emplace(part.cell, static_cast<std::uint32_t>(bits.size()));
        bits.push_back({cells_.middle_of(cell), cells_.tonnes_of(cell, part.contents), area, is_firm(part.contents), nullptr});
    }
    // Along a way, how far what it stands on goes, and where that holds it.
    struct Stand {
        double edge = -std::numeric_limits<double>::infinity();
        std::vector<double> held;
    };
    const auto stands_on = [&](const Vec3& ahead) {
        Stand out;
        for (const Vec3& corner : t.corners) out.edge = std::max(out.edge, dot(corner, ahead));
        for (const Vec3& foot : t.feet) out.held.push_back(dot(foot, ahead));
        std::ranges::sort(out.held);
        return out;
    };
    // What it stops on may leave none of it unheld: most of those that fall.
    std::vector<Vec3> ways;
    if (!contact) {
        for (std::size_t n = 0; n < kCrackWays; ++n) {
            const Vec3 ahead = way_ahead(t, n, kCrackWays);
            const auto [edge, held] = stands_on(ahead);
            double end = -std::numeric_limits<double>::infinity();
            for (const Bit& bit : bits) {
                if (bit.firm) end = std::max(end, dot(bit.place, ahead));
            }
            bool open = end > edge + 2.0 * cell_m;
            for (std::size_t i = 1; i < held.size(); ++i) open = open || held[i] - held[i - 1] > 3.0 * cell_m;
            if (open) ways.push_back(ahead);
        }
        if (ways.empty()) return false;
    }

    std::vector<std::vector<Joint>> found(detail::block_count(bits.size()));
    if (!body) detail::in_parallel(bits.size(), [&](const detail::Part& share) {
        for (std::size_t block = share.first_block(); block < share.end_block(); ++block) {
            const std::size_t end = std::min(bits.size(), (block + 1) * detail::kBlockCells);
            for (std::size_t i = block * detail::kBlockCells; i < end; ++i) {
                if (!bits[i].firm) continue;
                const FallingPiece::Part& part = piece.parts[i];
                for (const DeepCellId& next : cells_.beside(part.cell)) {
                    const auto other = index.find(next);
                    if (other == index.end() || other->second <= i || !bits[other->second].firm) continue;
                    const FallingPiece::Part& there = piece.parts[other->second];
                    if (material_bond(part.contents, there.contents) == Bond::None) continue;
                    const Matter &one = matters_[part.contents], &two = matters_[there.contents];
                    const bool over = next.shell != part.cell.shell;
                    found[block].push_back({static_cast<std::uint32_t>(i), other->second,
                                            over ? bits[i].area : side_of(bits[i].area) * cell_m, over ? std::sqrt(bits[i].area) : cell_m,
                                            one.strength < two.strength ? &one : &two});
                }
            }
        }
    });
    std::vector<Joint> joints;
    for (const std::vector<Joint>& some : found) joints.insert(joints.end(), some.begin(), some.end());

    Crack crack;
    if (contact) {
        // It turns no more: held by the edge it turned over and by what it met,
        // and the farther a part is from the edge, the harder it is stopped.
        const Turn& turn = *piece.turn;
        const Vec3 ahead = cross(turn.axis, turn.pivot.normalized());
        const Vec3 met = turn.turned(contact->place, -turn.angle) - turn.pivot;
        const double far = dot(met, up) * dot(met, up) + dot(met, ahead) * dot(met, ahead);
        const double all = t.moment();
        const double energy = t.energy(turn.speed);
        const double wide = std::sqrt(bits.front().area);
        for (const bool high : {true, false}) {
            const Vec3 along = high ? up : ahead;
            const Beam beam = beam_of(bits, joints, along, high ? ahead : up, high ? cell_m : wide);
            const double edge = dot(turn.pivot, along), there = dot(met, along);
            for (const Cut& cut : beam.cuts) {
                const double c = cut.at - edge;
                if (c <= 0.0) continue;
                // Of those past it, by how far they are from the edge and from it.
                const double first = cut.moment - edge * cut.beyond;
                const double second = cut.moment2 - 2.0 * edge * cut.moment + edge * edge * cut.beyond;
                double bent = second - c * first;
                if (there > c) bent -= all * there / far * (there - c);
                crack.look(beam, cut, std::abs(bent), energy);
            }
        }
    } else {
        const double lively = 0.5 * piece.speed * piece.speed;
        const auto look_along = [&](const Vec3& ahead, Crack& worst) {
            const Beam beam = beam_of(bits, joints, ahead, up, std::sqrt(bits.front().area));
            const auto [edge, held] = stands_on(ahead);
            for (const Cut& cut : beam.cuts) {
                if (cut.at >= edge - 0.5 * beam.width) {
                    // What sticks out past all it stands on.
                    worst.look(beam, cut, cut.moment - cut.at * cut.beyond, lively * cut.beyond);
                    continue;
                }
                const auto after = std::ranges::upper_bound(held, cut.at);
                if (after == held.begin() || after == held.end()) continue;
                // Over a gap, held at both its ends.
                const double one = *(after - 1), two = *after;
                if (two - one <= 3.0 * cell_m) continue;
                double tonnes = 0.0;
                for (const Bit& bit : bits) {
                    const double s = dot(bit.place, ahead);
                    if (s > one && s < two) tonnes += bit.tonnes;
                }
                worst.look(beam, cut, 0.5 * tonnes / (two - one) * (cut.at - one) * (two - cut.at), lively * tonnes);
            }
        };
        std::vector<Crack> cracks(ways.size());
        detail::for_each_item(ways.size(), [&](std::size_t i) { look_along(ways[i], cracks[i]); });
        for (const Crack& other : cracks) {
            if (other.worst > crack.worst) crack = other;
        }
    }
    if (crack.worst <= 0.0) return false;

    std::vector<FallingPiece::Part> near, far;
    std::shared_ptr<const Body> near_body, far_body;
    if (body) {
        // Block by block: each half has those of the whole.
        std::vector<char> is_far;
        for (const Bit& bit : bits) is_far.push_back(dot(bit.place, crack.along) < crack.at ? 0 : 1);
        for (const bool other : {false, true}) {
            Body::Half half = body->half(piece.parts, is_far, other ? 1 : 0);
            (other ? far : near) = std::move(half.parts);
            (other ? far_body : near_body) = std::move(half.body);
        }
    }
    for (std::size_t i = 0; !body && i < bits.size(); ++i) {
        (dot(bits[i].place, crack.along) < crack.at ? near : far).push_back(piece.parts[i]);
    }
    blows_.erase(piece.number);
    FallingPiece other = part_of(piece, std::move(far), std::move(far_body), crack.share);
    if (contact && other.turn->angle > kApartTurn) {
        // To turn as far about another pivot is to turn about this one and move.
        const Turn& turn = *other.turn;
        const Vec3 moved = (turn.turned(turn.pivot + crack.along, turn.angle) - turn.pivot) * (kApart * ball_.shell_thickness());
        Turn apart = turn;
        apart.pivot += moved * 0.5 + cross(turn.axis, moved) * (0.5 / std::tan(0.5 * turn.angle));
        Turn whole = apart;
        whole.angle = 0.0;  // all that is there counts
        if (!meets(*other.tipping_, whole, apart.angle, 1)) {
            other.tipping_->reach = 0.0;
            set_way(other, apart);
        }
    }
    broken_.push_back(std::move(other));
    piece = part_of(piece, std::move(near), std::move(near_body), crack.share);
    return true;
}

FallingPiece Pieces::part_of(const FallingPiece& whole, std::vector<FallingPiece::Part> parts,
                             std::shared_ptr<const Body> body, double share) {
    FallingPiece piece;
    piece.number = ++number_;
    piece.parts = std::move(parts);
    piece.fallen = whole.fallen;
    piece.room = whole.room;
    piece.away_ = whole.away_;
    piece.speed = whole.speed * share;
    piece.body_ = std::move(body);
    find_soles(piece);
    if (whole.turn) {
        begin_tipping(piece);
        set_way(piece, *whole.turn);
        piece.turn->speed *= share;
    }
    return piece;
}

}  // namespace sphorex::terrain::fall
