// Whether what falls breaks as it stops, and where: see cell_pieces.hpp.
#include "cell_pieces.hpp"

#include "../parallel.hpp"
#include "cell_mechanics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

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

/// Along a way, how far what it stands on goes, and where that holds it.
struct Stand {
    double edge = -std::numeric_limits<double>::infinity();
    std::vector<double> held;
};

/// What is on each side of a crack.
struct Halves {
    std::vector<FallingPiece::Part> near, far;
    std::shared_ptr<const Body> near_body, far_body;
};

}  // namespace

/// A piece that stops, and where it would break.
class Pieces::Breaking {
public:
    Breaking(const Cells& cells, const FallingPiece& piece);

    /// Does what it stops on leave any of it unheld along a way: past its edge,
    /// or over a gap?
    [[nodiscard]] bool is_unheld(const Vec3& ahead) const;
    /// Where it breaks as it turns over and meets something there.
    [[nodiscard]] Crack crack_turning(const Vec3& met_at) const;
    /// Where it breaks as it stops straight down, along any of the ways that
    /// leave some of it unheld.
    [[nodiscard]] Crack crack_falling(const std::vector<Vec3>& ways) const;
    [[nodiscard]] Halves halves(const Crack& crack) const;

private:
    [[nodiscard]] std::vector<Bit> find_bits() const;
    /// None of one with a body_: its blocks tell what is firm in them.
    [[nodiscard]] std::vector<Joint> find_joints() const;
    [[nodiscard]] Stand stands_on(const Vec3& ahead) const;

    const Cells& cells_;
    const FallingPiece& piece_;
    const FallingPiece::Tipping& tipping_;
    Vec3 up_;
    double cell_m_;  ///< or of a block
    std::vector<Bit> bits_;  ///< its cells, or the blocks of its body_
};

Pieces::Breaking::Breaking(const Cells& cells, const FallingPiece& piece)
    : cells_(cells), piece_(piece), tipping_(*piece.tipping_), up_(tipping_.middle.normalized()),
      cell_m_(piece.body_ ? piece.body_->block_m : cells.ball().shell_thickness()), bits_(find_bits()) {}

std::vector<Bit> Pieces::Breaking::find_bits() const {
    std::vector<Bit> bits;
    if (const Body* body = piece_.body_.get()) {
        for (const Body::Lump& lump : body->lumps) {
            const Vec3& at = lump.is_firm() ? lump.firm_middle : lump.middle;
            bits.push_back({come_down(cells_.ball(), at, piece_.room), lump.tonnes, body->block_m * body->block_m,
                            lump.is_firm(), &lump});
        }
        return bits;
    }
    for (const FallingPiece::Part& part : piece_.parts) {
        const DeepCellId cell = FallingPiece::down(part.cell, piece_.room);
        bits.push_back({cells_.middle_of(cell), cells_.tonnes_of(cell, part.contents), cells_.area_of(cell),
                        is_firm(part.contents), nullptr});
    }
    return bits;
}

std::vector<Joint> Pieces::Breaking::find_joints() const {
    if (piece_.body_) return {};
    const Matters& matters = cells_.matters();
    std::unordered_map<DeepCellId, std::uint32_t> index;
    for (std::size_t i = 0; i < bits_.size(); ++i) {
        if (bits_[i].firm) index.emplace(piece_.parts[i].cell, static_cast<std::uint32_t>(i));
    }
    std::vector<std::vector<Joint>> found(detail::block_count(bits_.size()));
    detail::in_parallel(bits_.size(), [&](const detail::Part& share) {
        for (std::size_t block = share.first_block(); block < share.end_block(); ++block) {
            const std::size_t end = std::min(bits_.size(), (block + 1) * detail::kBlockCells);
            for (std::size_t i = block * detail::kBlockCells; i < end; ++i) {
                if (!bits_[i].firm) continue;
                const FallingPiece::Part& part = piece_.parts[i];
                for (const DeepCellId& next : cells_.beside(part.cell)) {
                    const auto other = index.find(next);
                    if (other == index.end() || other->second <= i || !bits_[other->second].firm) continue;
                    const FallingPiece::Part& there = piece_.parts[other->second];
                    if (material_bond(part.contents, there.contents) == Bond::None) continue;
                    const Matter &one = matters[part.contents], &two = matters[there.contents];
                    const bool over = next.shell != part.cell.shell;
                    found[block].push_back({static_cast<std::uint32_t>(i), other->second,
                                            over ? bits_[i].area : side_of(bits_[i].area) * cell_m_,
                                            over ? std::sqrt(bits_[i].area) : cell_m_,
                                            one.strength < two.strength ? &one : &two});
                }
            }
        }
    });
    std::vector<Joint> joints;
    for (const std::vector<Joint>& some : found) joints.insert(joints.end(), some.begin(), some.end());
    return joints;
}

Stand Pieces::Breaking::stands_on(const Vec3& ahead) const {
    Stand out;
    for (const Vec3& corner : tipping_.corners) out.edge = std::max(out.edge, dot(corner, ahead));
    for (const Vec3& foot : tipping_.feet) out.held.push_back(dot(foot, ahead));
    std::ranges::sort(out.held);
    return out;
}

bool Pieces::Breaking::is_unheld(const Vec3& ahead) const {
    const auto [edge, held] = stands_on(ahead);
    double end = -std::numeric_limits<double>::infinity();
    for (const Bit& bit : bits_) {
        if (bit.firm) end = std::max(end, dot(bit.place, ahead));
    }
    bool open = end > edge + 2.0 * cell_m_;
    for (std::size_t i = 1; i < held.size(); ++i) open = open || held[i] - held[i - 1] > 3.0 * cell_m_;
    return open;
}

Crack Pieces::Breaking::crack_turning(const Vec3& met_at) const {
    const std::vector<Joint> joints = find_joints();
    Crack crack;
    // It turns no more: held by the edge it turned over and by what it met,
    // and the farther a part is from the edge, the harder it is stopped.
    const Turn& turn = *piece_.turn;
    const Vec3 ahead = cross(turn.axis, turn.pivot.normalized());
    const Vec3 met = turn.turned(met_at, -turn.angle) - turn.pivot;
    const double far = dot(met, up_) * dot(met, up_) + dot(met, ahead) * dot(met, ahead);
    const double all = tipping_.moment();
    const double energy = tipping_.energy(turn.speed);
    const double wide = std::sqrt(bits_.front().area);
    for (const bool high : {true, false}) {
        const Vec3 along = high ? up_ : ahead;
        const Beam beam = beam_of(bits_, joints, along, high ? ahead : up_, high ? cell_m_ : wide);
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
    return crack;
}

Crack Pieces::Breaking::crack_falling(const std::vector<Vec3>& ways) const {
    const std::vector<Joint> joints = find_joints();
    Crack crack;
    const double lively = 0.5 * piece_.speed * piece_.speed;
    const auto look_along = [&](const Vec3& ahead, Crack& worst) {
        const Beam beam = beam_of(bits_, joints, ahead, up_, std::sqrt(bits_.front().area));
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
            if (two - one <= 3.0 * cell_m_) continue;
            double tonnes = 0.0;
            for (const Bit& bit : bits_) {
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
    return crack;
}

Halves Pieces::Breaking::halves(const Crack& crack) const {
    const Body* body = piece_.body_.get();
    Halves out;
    if (body) {
        // Block by block: each half has those of the whole.
        std::vector<char> is_far;
        for (const Bit& bit : bits_) is_far.push_back(dot(bit.place, crack.along) < crack.at ? 0 : 1);
        for (const bool other : {false, true}) {
            Body::Half half = body->half(piece_.parts, is_far, other ? 1 : 0);
            (other ? out.far : out.near) = std::move(half.parts);
            (other ? out.far_body : out.near_body) = std::move(half.body);
        }
    }
    for (std::size_t i = 0; !body && i < bits_.size(); ++i) {
        (dot(bits_[i].place, crack.along) < crack.at ? out.near : out.far).push_back(piece_.parts[i]);
    }
    return out;
}

bool Pieces::breaks(FallingPiece& piece, const Contact* contact) {
    if (piece.light_ || crowded(broken_.size())) return false;
    const Breaking breaking(cells_, piece);
    // What it stops on may leave none of it unheld: most of those that fall.
    std::vector<Vec3> ways;
    if (!contact) {
        for (std::size_t n = 0; n < kCrackWays; ++n) {
            const Vec3 ahead = way_ahead(*piece.tipping_, n, kCrackWays);
            if (breaking.is_unheld(ahead)) ways.push_back(ahead);
        }
        if (ways.empty()) return false;
    }
    const Crack crack = contact ? breaking.crack_turning(contact->place) : breaking.crack_falling(ways);
    if (crack.worst <= 0.0) return false;

    Halves halves = breaking.halves(crack);
    blows_.erase(piece.number);
    FallingPiece other = part_of(piece, std::move(halves.far), std::move(halves.far_body), crack.share);
    if (contact && other.turn->angle > kApartTurn) set_apart(other, crack.along);
    broken_.push_back(std::move(other));
    piece = part_of(piece, std::move(halves.near), std::move(halves.near_body), crack.share);
    return true;
}

void Pieces::set_apart(FallingPiece& half, const Vec3& along) const {
    // To turn as far about another pivot is to turn about this one and move.
    const Turn& turn = *half.turn;
    const Vec3 moved = (turn.turned(turn.pivot + along, turn.angle) - turn.pivot) * (kApart * ball_.shell_thickness());
    Turn apart = turn;
    apart.pivot += moved * 0.5 + cross(turn.axis, moved) * (0.5 / std::tan(0.5 * turn.angle));
    Turn whole = apart;
    whole.angle = 0.0;  // all that is there counts
    if (!meets(*half.tipping_, whole, apart.angle, 1)) {
        half.tipping_->reach = 0.0;
        set_way(half, apart);
    }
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
