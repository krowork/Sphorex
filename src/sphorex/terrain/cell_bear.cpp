// Whether what stands bears its own weight: see cell_fall.hpp.
#include "sphorex/terrain/cell_fall.hpp"

#include "cell_fall_parts.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>

namespace sphorex::terrain {

namespace {

using namespace fall;

/// The second moment of a triangle about its middle, over its area squared.
constexpr double kOwnMoment = 0.0962;
/// Joints that give way together: those worse than this share of the worst.
constexpr double kTogether = 0.7;
/// The joints of the grid share what they bear unevenly: the worst of a beam is
/// bent some twice as much as the beam is. By where slabs of rock and of soil
/// break, held at one end and at both, against the sums for a beam.
constexpr double kUneven = 2.1;
constexpr double kMega = 1e-3 * CellFall::kGravity;  ///< from tonnes to MN

[[nodiscard]] double side_of(double area) { return std::sqrt(area * 4.0 / std::sqrt(3.0)); }

}  // namespace

void CellFall::bear(const DeepCellId& cell) {
    hang_seeds_.insert(cell);
    stand_seeds_.insert(cell);
}

void CellFall::bear_again() {
    if (hanging_) hang_seeds_.insert(hanging_->from);
    if (standing_) stand_seeds_.insert(standing_->from);
    hanging_.reset();
    standing_.reset();
    ground_.clear();
    level_.reset();
}

bool CellFall::look_bearing(std::vector<DeepCellId>& left) {
    if (level_) {
        follow_level();
        return true;
    }
    if (hanging_) {
        follow_hanging(*hanging_);
        return true;
    }
    if (standing_) {
        follow_standing(*standing_, left);
        return true;
    }
    // The highest first: what is under it is looked at with it.
    const bool hangs = !hang_seeds_.empty();
    Seeds& seeds = hangs ? hang_seeds_ : stand_seeds_;
    if (seeds.empty()) return false;
    const DeepCellId from = *seeds.rbegin();
    if (!is_firm(firmest(known(from)))) {
        seeds.erase(from);
        return true;
    }
    const std::optional<bool> ground = hangs ? false : grounded(from);
    if (!ground) return true;
    seeds.erase(from);
    if (*ground) return true;
    if (hangs) {
        Hanging h;
        h.from = from;
        const std::int32_t run = run_of(h, from);
        if (run >= 0) hanging_ = std::move(h);
    } else {
        standing_.emplace();
        standing_->from = from;
        standing_->cells.push_back(from);
        standing_->ground.push_back(0);
        standing_->joined.emplace_back();
        standing_->index.emplace(from, 0);
        standing_->next.insert(from);
    }
    return true;
}

std::int32_t CellFall::run_of(Hanging& h, const DeepCellId& cell) const {
    const auto found = h.run.find(cell);
    if (found != h.run.end()) return found->second;
    // Down to where there is nothing firm under it: if it is far, it stands.
    DeepCellId low = cell;
    for (std::uint32_t n = 0;; ++n) {
        if (n >= kFooted || is_last(low)) {
            h.run.emplace(cell, -1);
            return -1;
        }
        const DeepCellId under = FallingPiece::down(low, 1);
        if (!is_firm(firmest(known(under)))) break;
        low = under;
    }
    Hanging::Run run;
    const double cell_m = ball_.shell_thickness();
    for (DeepCellId up = low;; ++up.shell) {
        if (up.shell >= ball_.num_shells() || ball_.shell_depth(up.shell) != up.depth) break;
        const CellFill& fill = known(up);
        if (!is_firm(firmest(fill))) break;
        run.cells.push_back(up);
        run.tonnes += weight_of(fill) * area_of(ball_, up) * cell_m;
        // As thick as this, it is as good as the ground.
        if (run.cells.size() > kFooted) {
            h.run.emplace(cell, -1);
            return -1;
        }
    }
    run.place = middle_of(ball_, low).normalized() * ball_.boundary(h.from.shell);
    run.side = side_of(area_of(ball_, low));
    const auto number = static_cast<std::int32_t>(h.runs.size());
    for (const DeepCellId& its : run.cells) h.run.insert_or_assign(its, number);
    h.next.insert({(run.place - (h.runs.empty() ? run.place : h.runs.front().place)).length(), number});
    h.runs.push_back(std::move(run));
    return number;
}

void CellFall::follow_hanging(Hanging& h) {
    if (h.next.empty() || h.runs.size() > kMostRuns) {
        weigh_hanging(h);
        return;
    }
    // The nearest first: what is too far is left out, as if it bore itself.
    const std::int32_t at = h.next.begin()->second;
    h.next.erase(h.next.begin());
    const std::vector<DeepCellId> cells = h.runs[static_cast<std::size_t>(at)].cells;
    const Vec3 place = h.runs[static_cast<std::size_t>(at)].place;
    const auto first = static_cast<std::ptrdiff_t>(h.joints.size());
    for (const DeepCellId& cell : cells) {
        const double strength = matters_[firmest(known(cell))].strength;
        for (const auto& [next, holds] : joined(cell)) {
            if (next.shell != cell.shell || !is_firm(holds)) continue;
            const std::int32_t to = run_of(h, next);
            if (to >= 0 && h.runs[static_cast<std::size_t>(to)].followed) continue;  // it has it already
            const double weaker = std::min(strength, matters_[holds].strength);
            const Vec3 there = to >= 0 ? h.runs[static_cast<std::size_t>(to)].place
                                       : middle_of(ball_, next).normalized() * place.length();
            auto joint = std::find_if(h.joints.begin() + first, h.joints.end(), [&](const Hanging::Joint& j) {
                return j.b == to && (j.there - there).length_squared() < 1e-6;
            });
            if (joint == h.joints.end()) {
                h.joints.push_back({at, to, 0, 0.0, there});
                joint = std::prev(h.joints.end());
            }
            ++joint->tall;
            joint->strength += weaker;
        }
    }
    h.runs[static_cast<std::size_t>(at)].followed = true;
}

void CellFall::weigh_hanging(Hanging& h) {
    const std::size_t count = h.runs.size();
    const double cell_m = ball_.shell_thickness();
    // Those left out bear what is joined to them: the weight of all of these is
    // not for the few that stand among them.
    for (Hanging::Joint& joint : h.joints) {
        if (joint.b >= 0 && !h.runs[static_cast<std::size_t>(joint.b)].followed) joint.b = -1;
    }
    std::vector<std::vector<std::uint32_t>> of(count);
    for (std::uint32_t j = 0; j < h.joints.size(); ++j) {
        of[static_cast<std::size_t>(h.joints[j].a)].push_back(j);
        if (h.joints[j].b >= 0) of[static_cast<std::size_t>(h.joints[j].b)].push_back(j);
    }
    std::vector<char> broken(h.joints.size(), 0);
    std::vector<double> far(count);
    std::vector<char> bore(count, 0);  // by a joint, before any broke
    bool first = true;
    constexpr double kNever = std::numeric_limits<double>::infinity();
    const auto middle_between = [&](const Hanging::Joint& j) {
        return (h.runs[static_cast<std::size_t>(j.a)].place + j.there) * 0.5;
    };
    for (;;) {
        // How far each is from what stands, by the joints left.
        std::ranges::fill(far, kNever);
        std::priority_queue<std::pair<double, std::uint32_t>, std::vector<std::pair<double, std::uint32_t>>,
                            std::greater<>> next;
        const auto reach = [&](std::int32_t run, double away) {
            const auto r = static_cast<std::size_t>(run);
            if (away >= far[r]) return;
            far[r] = away;
            next.push({away, static_cast<std::uint32_t>(r)});
        };
        for (std::size_t j = 0; j < h.joints.size(); ++j) {
            const Hanging::Joint& joint = h.joints[j];
            if (joint.b < 0 && !broken[j]) {
                reach(joint.a, (h.runs[static_cast<std::size_t>(joint.a)].place - joint.there).length());
            }
        }
        std::vector<std::uint32_t> order;
        while (!next.empty()) {
            const auto [away, run] = next.top();
            next.pop();
            if (away > far[run]) continue;
            order.push_back(run);
            if (first) bore[run] = 1;
            for (const std::uint32_t j : of[run]) {
                const Hanging::Joint& joint = h.joints[j];
                if (broken[j] || joint.b < 0) continue;
                const std::int32_t to = static_cast<std::uint32_t>(joint.a) == run ? joint.b : joint.a;
                reach(to, away + (h.runs[run].place - h.runs[static_cast<std::size_t>(to)].place).length());
            }
        }
        first = false;
        // The farthest hands what it bears to those nearer to what stands, the
        // more the straighter they are on the way and the thicker they join.
        std::vector<double> tonnes(count);
        std::vector<Vec3> moment(count);
        for (std::size_t r = 0; r < count; ++r) {
            tonnes[r] = h.runs[r].tonnes;
            moment[r] = h.runs[r].place * h.runs[r].tonnes;
        }
        std::vector<double> worse(h.joints.size(), 0.0);
        double worst = 0.0;
        for (std::size_t n = order.size(); n-- > 0;) {
            const std::uint32_t run = order[n];
            const auto share_of_joint = [&](std::uint32_t j) {
                const Hanging::Joint& joint = h.joints[j];
                if (broken[j]) return 0.0;
                const bool stands = joint.b < 0;
                const std::int32_t to = static_cast<std::uint32_t>(joint.a) == run ? joint.b : joint.a;
                const Vec3 there = stands ? joint.there : h.runs[static_cast<std::size_t>(to)].place;
                const double drop = far[run] - (stands ? 0.0 : far[static_cast<std::size_t>(to)]);
                return drop <= 0.0 ? 0.0 : joint.tall * drop / (h.runs[run].place - there).length();
            };
            double all = 0.0;
            for (const std::uint32_t j : of[run]) all += share_of_joint(j);
            if (all <= 0.0) continue;
            const Vec3 middle = moment[run] / tonnes[run];
            for (const std::uint32_t j : of[run]) {
                const double share = share_of_joint(j) / all;
                if (share <= 0.0) continue;
                const Hanging::Joint& joint = h.joints[j];
                const double bears = tonnes[run] * share;
                const Vec3 at = middle_between(joint), from = middle - at;
                const Vec3 way = (h.runs[static_cast<std::size_t>(joint.a)].place - joint.there).normalized();
                const double lever = std::max(std::abs(dot(from, way)), 0.5 * from.length());
                const double tall = joint.tall * cell_m, wide = h.runs[run].side;
                const double strength = joint.strength / joint.tall;
                const double bent = 6.0 * kMega * bears * lever / (wide * tall * tall);
                const double sheared = 1.5 * kMega * bears / (wide * tall);
                worse[j] = strength > 0.0 ? std::max(bent, sheared) / (kUneven * strength) : kNever;
                worst = std::max(worst, worse[j]);
                if (joint.b < 0) continue;
                const auto to = static_cast<std::size_t>(static_cast<std::uint32_t>(joint.a) == run ? joint.b : joint.a);
                tonnes[to] += bears;
                moment[to] += middle * bears;
            }
        }
        if (worst <= 1.0) break;
        // What those bore goes round by the others, if there are any.
        const double least = std::max(1.0, std::min(worst, 1e300) * kTogether);
        for (std::size_t j = 0; j < broken.size(); ++j) {
            if (worse[j] > 1.0 && worse[j] >= least) broken[j] = 1;
        }
    }
    Search falls;
    for (std::size_t r = 0; r < count; ++r) {
        // What no joint bore is not for here: it goes with what it touches.
        if (far[r] < kNever || bore[r] == 0) continue;
        for (const DeepCellId& cell : h.runs[r].cells) falls.seen.insert(cell);
    }
    for (const Hanging::Run& run : h.runs) {
        for (const DeepCellId& cell : run.cells) {
            if (run.followed) hang_seeds_.erase(cell);
        }
    }
    hanging_.reset();
    if (falls.seen.empty()) return;
    falls.from = *falls.seen.begin();
    falls.collapses = true;
    look_for_strays(falls);
    looking_ = std::move(falls);
}

bool CellFall::is_last(const DeepCellId& cell) const {
    return cell.shell == 0 || ball_.shell_depth(cell.shell - 1) != cell.depth ||
           firmest(known(cell)) == static_cast<std::uint8_t>(DeepMaterial::SeaIce);
}

std::optional<bool> CellFall::grounded(const DeepCellId& cell) {
    const auto found = ground_.find(cell);
    if (found != ground_.end()) return found->second;
    if (is_last(cell)) return true;
    level_.emplace();
    level_->cells.push_back(cell);
    level_->in.insert(cell);
    return std::nullopt;
}

void CellFall::follow_level() {
    Level& l = *level_;
    if (l.cells.size() <= kWidest && l.looked < l.cells.size()) {
        const DeepCellId cell = l.cells[l.looked++];
        for (const auto& [next, holds] : joined(cell)) {
            if (next.shell == cell.shell && is_firm(holds) && l.in.insert(next).second) l.cells.push_back(next);
        }
        return;
    }
    // Some of them, all over: a block on a leg is as wide, but not down there.
    // A quarter of it is enough: the rest may be over a cave.
    constexpr std::size_t kSome = 16;
    if (l.cells.size() > kWidest && l.sampled < kSome) {
        DeepCellId low = l.cells[l.sampled++ * l.cells.size() / kSome];
        std::uint32_t n = 0;
        while (n < kFooted && !is_last(low) && is_firm(firmest(known(FallingPiece::down(low, 1))))) {
            low = FallingPiece::down(low, 1);
            ++n;
        }
        l.deep += n == kFooted || is_last(low);
        return;
    }
    for (const DeepCellId& id : l.cells) ground_[id] = 4 * l.deep >= kSome;
    level_.reset();
}

void CellFall::follow_standing(Standing& s, std::vector<DeepCellId>& left) {
    if (s.next.empty()) {
        weigh_standing(s, left);
        return;
    }
    if (s.cells.size() > kMostCells) {
        // Too large to tell: it is left as it is, all of it at once.
        for (const DeepCellId& cell : s.cells) ground_[cell] = true;
        standing_.reset();
        return;
    }
    const DeepCellId cell = *s.next.begin();
    const std::optional<bool> ground = grounded(cell);
    if (!ground) return;
    s.next.erase(s.next.begin());
    const std::uint32_t here = s.index.at(cell);
    if (*ground) {
        s.ground[here] = 1;
        return;
    }
    for (const auto& [next, holds] : joined(cell)) {
        if (!is_firm(holds)) continue;
        const auto [there, first] = s.index.try_emplace(next, static_cast<std::uint32_t>(s.cells.size()));
        if (first) {
            s.cells.push_back(next);
            s.ground.push_back(0);
            s.joined.emplace_back();
            s.next.insert(next);
        }
        s.joined[here].push_back(there->second);
    }
}

void CellFall::weigh_standing(Standing& s, std::vector<DeepCellId>& left) {
    const std::size_t count = s.cells.size();
    const double cell_m = ball_.shell_thickness();
    std::vector<double> tonnes(count);
    std::vector<Vec3> places(count);
    std::uint32_t lowest = s.from.shell;
    for (std::size_t i = 0; i < count; ++i) {
        tonnes[i] = weight_of(known(s.cells[i])) * area_of(ball_, s.cells[i]) * cell_m;
        places[i] = middle_of(ball_, s.cells[i]);
        if (s.ground[i] == 0) lowest = std::min(lowest, s.cells[i].shell);
    }
    // The ground does not know what is joined to it, but that does.
    for (std::uint32_t i = 0; i < count; ++i) {
        if (s.ground[i] != 0) continue;
        for (const std::uint32_t to : s.joined[i]) {
            if (s.ground[to] != 0) s.joined[to].push_back(i);
        }
    }
    std::vector<char> held(count), over(count);
    std::vector<std::uint32_t> next;
    const auto spread = [&](std::vector<char>& in, const auto& stop) {
        while (!next.empty()) {
            const std::uint32_t cell = next.back();
            next.pop_back();
            for (const std::uint32_t to : s.joined[cell]) {
                if (in[to] || stop(to)) continue;
                in[to] = 1;
                next.push_back(to);
            }
        }
    };
    double worst = 1.0;
    std::vector<DeepCellId> crushed;
    const Vec3 up = middle_of(ball_, s.from).normalized();
    for (std::uint32_t shell = s.from.shell; shell + 1 > lowest; --shell) {
        // What stands under this level, and what is over it with the seed.
        std::ranges::fill(held, 0);
        for (std::uint32_t i = 0; i < count; ++i) {
            if (s.ground[i] == 0) continue;
            held[i] = 1;
            next.push_back(i);
        }
        spread(held, [&](std::uint32_t to) { return s.cells[to].shell >= shell; });
        std::ranges::fill(over, 0);
        over[0] = 1;
        next.push_back(0);
        spread(over, [&](std::uint32_t to) { return held[to] != 0; });

        double all = 0.0, area = 0.0, strength = 0.0, crush = 0.0;
        Vec3 weight, middle;
        std::vector<std::uint32_t> soles;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!over[i]) continue;
            all += tonnes[i];
            weight += places[i] * tonnes[i];
            if (s.cells[i].shell == shell) stand_seeds_.erase(s.cells[i]);
            if (!std::ranges::any_of(s.joined[i], [&](std::uint32_t to) { return held[to] != 0; })) continue;
            const double its = area_of(ball_, s.cells[i]);
            const Matter& matter = matters_[firmest(known(s.cells[i]))];
            soles.push_back(i);
            area += its;
            middle += places[i] * its;
            strength += its * matter.strength;
            crush += its * matter.crush;
        }
        if (soles.empty()) continue;
        middle = middle / area;
        strength /= area;
        crush /= area;
        Vec3 aside = weight / all - middle;
        aside = aside - up * dot(aside, up);
        const double lever = aside.length();
        const Vec3 ahead = lever > 1e-6 ? aside / lever : Vec3{};
        double second = 0.0, farthest = 0.0;
        for (const std::uint32_t i : soles) {
            const double its = area_of(ball_, s.cells[i]), away = dot(places[i] - middle, ahead);
            second += its * away * away + kOwnMoment * its * its;
            farthest = std::max(farthest, std::abs(away) + 0.5 * std::sqrt(its));
        }
        const double pressed = kMega * all / area, bent = kMega * all * lever * farthest / second;
        const double bad = std::max(crush > 0.0 ? (bent + pressed) / crush : std::numeric_limits<double>::infinity(),
                                    strength > 0.0 ? (bent - pressed) / strength : 0.0);
        if (bad <= worst) continue;
        worst = bad;
        crushed.clear();
        for (const std::uint32_t i : soles) crushed.push_back(s.cells[i]);
    }
    standing_.reset();
    if (crushed.empty()) return;
    // What gives way crumbles, and what was over it is let down.
    std::vector<CellEdit> edits;
    for (const DeepCellId& cell : crushed) edits.push_back({cell, kAir, CellShape::Normal});
    left.insert(left.end(), crushed.begin(), crushed.end());
    write(edits);
    look_beside(crushed);
}

void CellFall::look_beside(const std::vector<DeepCellId>& gone) {
    held_.clear();
    for (const DeepCellId& cell : gone) {
        for (const DeepCellId& next : beside(cell)) {
            const std::uint8_t holds = firmest(known(next));
            if (is_open(holds)) continue;
            (is_light(holds) ? leaf_seeds_ : firm_seeds_).insert(next);
            if (is_firm(holds)) bear(next);
        }
    }
}

}  // namespace sphorex::terrain
