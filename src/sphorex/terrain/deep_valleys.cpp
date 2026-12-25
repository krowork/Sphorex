#include "sphorex/terrain/deep_valleys.hpp"
#include "../detail.hpp"
#include "../parallel.hpp"
#include "../simd.hpp"
#include "../whole_files.hpp"

#include "sphorex/random.hpp"
#include "sphorex/terrain/deep_terrain.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <numeric>
#include <optional>
#include <string_view>
#include <thread>

namespace sphorex::terrain {

namespace {

constexpr detail::Require require{"deep_valleys"};

// ---------------------------------------------------------------------------
// The faces of the cube. A direction on the face of its axis w lies at the
// angles a and b from it towards u and v; the nodes are at equal angles.

constexpr double kQuarter = kPi / 4.0;

double component(const Vec3& p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

struct OnFace {
    double u, v, w;
};
OnFace on_face(const Vec3& p, int face) {
    const int axis = face / 2;
    const double w = component(p, axis);
    return {component(p, (axis + 1) % 3), component(p, (axis + 2) % 3), face % 2 == 0 ? w : -w};
}
Vec3 off_face(const OnFace& q, int face) {
    std::array<double, 3> p{};
    const auto axis = static_cast<std::size_t>(face / 2);
    p[axis] = face % 2 == 0 ? q.w : -q.w;
    p[(axis + 1) % 3] = q.u;
    p[(axis + 2) % 3] = q.v;
    return {p[0], p[1], p[2]};
}
int face_of(const Vec3& p) {
    const double x = std::abs(p.x), y = std::abs(p.y), z = std::abs(p.z);
    if (x >= y && x >= z) return p.x >= 0.0 ? 0 : 1;
    if (y >= z) return p.y >= 0.0 ? 2 : 3;
    return p.z >= 0.0 ? 4 : 5;
}
/// The angle of node i, and where among the nodes an angle lies.
double angle_of(double i, double step) { return (i + 0.5) * step - kQuarter; }
double index_of(double angle, double step) { return (angle + kQuarter) / step - 0.5; }

Vec3 node_direction(int face, double i, double j, double step) {
    return off_face({std::tan(angle_of(i, step)), std::tan(angle_of(j, step)), 1.0}, face).normalized();
}

/// Past the edge of a face, its nodes are blended with those of the next this
/// many nodes on either side.
constexpr double kBlend = 2.0;

struct Spline {
    std::array<double, 4> value, slope;
};
/// The weights of a cubic B-spline between its second and third nodes.
Spline spline(double t) {
    const double s = 1.0 - t;
    return {{s * s * s / 6.0, (3.0 * t * t * t - 6.0 * t * t + 4.0) / 6.0,
             (-3.0 * t * t * t + 3.0 * t * t + 3.0 * t + 1.0) / 6.0, t * t * t / 6.0},
            {-0.5 * s * s, 0.5 * (3.0 * t * t - 4.0 * t), 0.5 * (-3.0 * t * t + 2.0 * t + 1.0), 0.5 * t * t}};
}

// ---------------------------------------------------------------------------
// The gullies.

/// Slopes (m/m): the gullies are all there well over the first, and stop
/// growing where they have made the ground as steep as the second.
constexpr double kGullySlope = 0.25;
constexpr double kSteepest = 0.9;
/// A gully adds from −1 to 1 of its depth, and this more: more ridge than
/// furrow, as the valleys are already cut.
constexpr double kLift = 0.3;
/// Stripes whose sums are fainter than this are not brought up to their whole
/// depth: where they cancel out, or no point is near, they would jump.
constexpr double kFaint = 0.5;
/// Squared, the slope (m/m) an octave is half as deep on as on a steep side:
/// where the wider ones leave it nearly flat, it turns about, and the furrows
/// with it, so they fade out before.
constexpr double kHalfDeep = 0.09;
/// How much the octaves together change per metre at most (m/m), with gullies
/// kShallow deep: 1.55 measured in 200,000 places of the Earth's steep ground. With deeper ones, more than in proportion, as each octave steers
/// the next: 10.7 together with 0.2.
constexpr double kGulliesChange = 2.0;
constexpr double kShallow = 0.08;

/// Sums of the cosine and the sine of the stripes of 27 points, each weighed
/// by how near it is.
SPHOREX_WIDE void stripes(const std::array<std::array<double, 27>, 3>& points, const Vec3& at, const Vec3& across,
                          std::array<double, 2>& out) noexcept {
    const double* px = points[0].data();
    const double* py = points[1].data();
    const double* pz = points[2].data();
    std::array<double, 27> cosine, sine;
    for (std::size_t i = 0; i < 27; ++i) {
        const double x = at.x - px[i], y = at.y - py[i], z = at.z - pz[i];
        const double near = std::max(0.0, 1.0 - (x * x + y * y + z * z));
        const double w = near * near * near;
        // cos and sin of 2πt, from those of πt for t within half a turn.
        double t = x * across.x + y * across.y + z * across.z;
        t -= std::floor(t + 0.5);
        const double a = kPi * t, a2 = a * a;
        const double s = a * (1.0 + a2 * (-1.0 / 6 + a2 * (1.0 / 120 + a2 * (-1.0 / 5040 + a2 / 362880))));
        const double c =
            1.0 + a2 * (-0.5 + a2 * (1.0 / 24 + a2 * (-1.0 / 720 + a2 * (1.0 / 40320 - a2 / 3628800))));
        cosine[i] = w * (1.0 - 2.0 * s * s);
        sine[i] = w * 2.0 * s * c;
    }
    out = {};
    for (std::size_t i = 0; i < 27; ++i) {
        out[0] += cosine[i];
        out[1] += sine[i];
    }
}

// ---------------------------------------------------------------------------
// The water.

constexpr std::uint32_t kNone = 0xffffffffu;
/// Times the water runs: the second goes by the valleys of the first.
constexpr int kPasses = 2;
/// Hollows this deep once the water has cut their rims are left for lakes (m).
constexpr double kLakeM = DeepValleys::kLakeM;
/// Land flatter than this (m/m) is not cut, and filled hollows slope so.
constexpr double kFlat = 0.001;
constexpr double kGentle = 0.002;
/// No node is steeper over the one it drains to (m/m).
constexpr double kTalus = 0.75;
/// The flood goes by steps of this height (m).
constexpr double kFloodStepM = 0.5;
/// How much higher each node of a flat is than the one it drains to (m).
constexpr float kFloodRise = 0.004f;

/// Runs f(i) for i in [0, n) on all the threads, reporting.
template <class F>
void each(std::size_t n, F&& f, ProgressSpan progress = {}) {
    std::atomic<std::size_t> next{0};
    std::atomic<bool> stopped{false};
    std::vector<std::thread> pool;
    for (std::size_t t = 0; t < std::min(detail::max_threads(), n); ++t) {
        pool.emplace_back([&] {
            for (std::size_t i = next++; i < n; i = next++) {
                f(i);
                if (i % 16 != 0) continue;
                progress.report(static_cast<double>(i) / static_cast<double>(n));
                try {
                    progress.check();
                } catch (const Cancelled&) {
                    stopped = true;
                    next = n;
                }
            }
        });
    }
    for (std::thread& t : pool) t.join();
    if (stopped) throw Cancelled();
}

/// The nodes under the water, in tiles as they are found.
class Nodes {
public:
    static constexpr int kTile = DeepValleys::kTile;
    static constexpr std::size_t kTileNodes = DeepValleys::kTileNodes;

    Nodes(const DeepTerrain& plain, const DeepValleyParams& params)
        : tiles_(static_cast<int>(std::max(1.0, std::ceil(0.5 * kPi * plain.sea_radius() /
                                                          (1000.0 * params.spacing_km * kTile))))),
          side_(tiles_ * kTile),
          step_(0.5 * kPi / side_),
          metres_(step_ * plain.sea_radius()),
          slots(6 * static_cast<std::size_t>(tiles_) * static_cast<std::size_t>(tiles_), kNone) {}

    /// Takes the ground wherever there is land, or sea shallower than kGoneM,
    /// near: from the tiles where a few nodes are, on to those next to them.
    void take(const DeepTerrain& plain, double shortest_m, ProgressSpan progress) {
        constexpr int kEvery = 8;
        std::vector<char> wanted(slots.size(), 0);
        each(slots.size(), [&](std::size_t t) {
            std::vector<Vec3> at;
            for (int j = 0; j <= kTile; j += kEvery) {
                for (int i = 0; i <= kTile; i += kEvery) at.push_back(direction(t, i, j));
            }
            std::vector<double> ground(at.size());
            plain.long_waves(at, shortest_m, ground);
            wanted[t] = *std::ranges::max_element(ground) >= DeepValleys::kGoneM ? 1 : 0;
        });
        std::vector<std::size_t> fresh;
        for (std::size_t t = 0; t < slots.size(); ++t) {
            if (wanted[t]) fresh.push_back(t);
        }
        while (!fresh.empty()) {
            const std::size_t before = tile.size();
            for (const std::size_t t : fresh) {
                slots[t] = static_cast<std::uint32_t>(tile.size());
                tile.push_back(static_cast<std::uint32_t>(t));
            }
            z.resize(tile.size() * kTileNodes);
            std::vector<std::vector<std::size_t>> beside(fresh.size());
            each(fresh.size(), [&](std::size_t f) {
                std::vector<Vec3> at(kTileNodes);
                std::vector<double> ground(kTileNodes);
                for (std::size_t k = 0; k < kTileNodes; ++k) {
                    at[k] = direction(fresh[f], static_cast<int>(k % kTile), static_cast<int>(k / kTile));
                }
                plain.long_waves(at, shortest_m, ground);
                for (std::size_t k = 0; k < kTileNodes; ++k) {
                    z[(before + f) * kTileNodes + k] = static_cast<float>(std::max(ground[k], DeepValleys::kLowestM));
                    const int i = static_cast<int>(k % kTile), j = static_cast<int>(k / kTile);
                    if (ground[k] < DeepValleys::kGoneM ||
                        (std::min(i, j) >= kEvery && std::max(i, j) < kTile - kEvery)) {
                        continue;
                    }
                    for (const int dj : {-kEvery, 0, kEvery}) {
                        for (const int di : {-kEvery, 0, kEvery}) {
                            const std::size_t other = tile_at(direction(fresh[f], i + di, j + dj));
                            if (other != fresh[f] && (beside[f].empty() || beside[f].back() != other)) {
                                beside[f].push_back(other);
                            }
                        }
                    }
                }
            }, before == 0 ? progress : ProgressSpan{});
            fresh.clear();
            for (const std::vector<std::size_t>& some : beside) {
                for (const std::size_t t : some) {
                    if (slots[t] == kNone && !(wanted[t] & 2)) {
                        wanted[t] = static_cast<char>(wanted[t] | 2);
                        fresh.push_back(t);
                    }
                }
            }
        }
    }

    /// The nodes of valleys already carved.
    explicit Nodes(const DeepValleys& valleys)
        : tiles_(valleys.tiles()),
          side_(tiles_ * kTile),
          step_(0.5 * kPi / side_),
          metres_(step_ * valleys.sea_radius()),
          slots(valleys.slots()),
          tile(valleys.kept_tiles()),
          z(valleys.node_count()) {
        std::ranges::transform(valleys.heights(), z.begin(), [](std::uint16_t h) {
            return static_cast<float>(DeepValleys::kLowestM + DeepValleys::kStepM * h);
        });
    }

    /// The way of the water: a flood from the sea.
    [[nodiscard]] DeepValleys::Drainage flood(ProgressSpan progress) const {
        const std::size_t n = z.size();
        constexpr float kFar = std::numeric_limits<float>::infinity();
        DeepValleys::Drainage d;
        std::vector<float>& level = d.level_m;
        level.assign(n, kFar);
        d.to.assign(n, kNone);
        d.order.reserve(n);
        std::vector<char> out(n, 0);  // come out of the flood
        std::vector<std::vector<std::uint32_t>> waiting(1);
        const auto reach = [&](std::uint32_t k, float h) {
            level[k] = h;
            const auto b = static_cast<std::size_t>(std::max(0.0, static_cast<double>(h) / kFloodStepM));
            if (b >= waiting.size()) waiting.resize(b + 1);
            waiting[b].push_back(k);
        };
        float lowest = kFar;
        std::uint32_t at_lowest = 0;
        for (std::uint32_t k = 0; k < n; ++k) {
            if (z[k] < lowest) {
                lowest = z[k];
                at_lowest = k;
            }
            if (z[k] <= 0.0f) reach(k, z[k]);
        }
        if (waiting[0].empty() && n > 0) reach(at_lowest, lowest);  // a planet without a sea
        std::array<std::uint32_t, 8> near{};
        for (std::size_t b = 0; b < waiting.size(); ++b) {
            for (std::size_t q = 0; q < waiting[b].size(); ++q) {
                if ((d.order.size() & 0xfffff) == 0) {
                    progress.report(static_cast<double>(d.order.size()) / static_cast<double>(n));
                    progress.check();
                }
                const std::uint32_t k = waiting[b][q];
                out[k] = 1;
                d.order.push_back(k);
                neighbors(k, near);
                double steepest = 0.0;
                const bool land = z[k] > 0.0f;
                for (std::size_t e = 0; e < 8; ++e) {
                    const std::uint32_t m = near[e];
                    if (m == kNone) continue;
                    if (level[m] == kFar) {
                        reach(m, std::max(z[m], level[k] + kFloodRise));
                    } else if (land && out[m]) {
                        // Down the steepest way, of those the water knows.
                        const double fall = static_cast<double>(level[k] - level[m]) * (e < 4 ? 1.0 : std::sqrt(0.5));
                        if (fall > steepest) {
                            steepest = fall;
                            d.to[k] = m;
                        }
                    }
                }
            }
            waiting[b] = {};
        }
        progress.report(1.0);
        return d;
    }

    /// The water runs, once, a `cut` of the whole.
    void run(double cut, ProgressSpan progress) {
        const std::size_t n = z.size();
        DeepValleys::Drainage d = flood(progress.part(0.0, 0.8));
        std::vector<float>& level = d.level_m;
        // The hollows, each by its exit (the node its water leaves by), and
        // how deep each is.
        std::vector<std::uint32_t> exit(n, kNone);
        std::vector<float> depth(n, 0.0f);  // by the exits; then, how far each was cut
        for (const std::uint32_t k : d.order) {
            if (d.to[k] == kNone || !(z[k] < level[k])) continue;
            exit[k] = exit[d.to[k]] == kNone ? k : exit[d.to[k]];
            depth[exit[k]] = std::max(depth[exit[k]], level[k] - z[k]);
        }
        // The land upstream of each, in nodes; then the cut, downstream first.
        std::vector<float> land(n, 1.0f);
        for (std::size_t o = d.order.size(); o-- > 0;) {
            const std::uint32_t k = d.order[o];
            if (d.to[k] != kNone) land[d.to[k]] += land[k];
        }
        const double node_km2 = metres_ * metres_ / 1e6;
        for (const std::uint32_t k : d.order) {
            const std::uint32_t r = d.to[k];
            if (r == kNone) continue;
            const double length = metres_ * (straight(k, r) ? 1.0 : std::sqrt(2.0));
            const double down = static_cast<double>(level[r]);
            const double ground = static_cast<double>(z[k]);
            // Its rim is cut lower than the flood had it.
            if (exit[k] == k) depth[k] -= std::max(0.0f, level[k] - level[r]);
            if (ground < down) {
                // A hollow: filled, or left for a lake as high as its rim.
                if (exit[k] != kNone && static_cast<double>(depth[exit[k]]) >= kLakeM) {
                    level[k] = level[r];
                } else {
                    level[k] = static_cast<float>(down + kFlat * length);
                    z[k] = level[k];
                }
                continue;
            }
            const double upstream = std::max(0.0, static_cast<double>(land[k]) - 1.5) * node_km2;
            const double pull = cut * std::sqrt(upstream) / (length / 1000.0);
            double h = (ground + pull * down) / (1.0 + pull);
            h = std::max(h, std::min(ground, down + kGentle * length));
            h = std::min(h, down + kTalus * length);
            z[k] = static_cast<float>(h);
            level[k] = z[k];
        }
        progress.report(1.0);
    }

    [[nodiscard]] int tiles() const { return tiles_; }

private:
    const int tiles_;
    const int side_;
    const double step_;
    const double metres_;

public:
    std::vector<std::uint32_t> slots;  ///< as DeepValleys has them
    std::vector<std::uint32_t> tile;   ///< of each kept, its place among them all
    std::vector<float> z;

private:
    struct At {
        int face, i, j;
    };
    [[nodiscard]] At place(std::size_t t, int i, int j) const {
        const auto per = static_cast<std::size_t>(tiles_);
        return {static_cast<int>(t / (per * per)), static_cast<int>(t % per) * kTile + i,
                static_cast<int>(t / per % per) * kTile + j};
    }
    [[nodiscard]] Vec3 direction(std::size_t t, int i, int j) const {
        const At p = place(t, i, j);
        return node_direction(p.face, p.i, p.j, step_);
    }
    [[nodiscard]] At nearest(const Vec3& dir) const {
        const int face = face_of(dir);
        const OnFace q = on_face(dir, face);
        const auto at = [&](double c) {
            return std::clamp(static_cast<int>(std::lround(index_of(std::atan2(c, q.w), step_))), 0, side_ - 1);
        };
        return {face, at(q.u), at(q.v)};
    }
    [[nodiscard]] std::size_t tile_of(const At& p) const {
        const auto per = static_cast<std::size_t>(tiles_);
        return (static_cast<std::size_t>(p.face) * per + static_cast<std::size_t>(p.j / kTile)) * per +
               static_cast<std::size_t>(p.i / kTile);
    }
    [[nodiscard]] std::size_t tile_at(const Vec3& dir) const { return tile_of(nearest(dir)); }

    /// The eight nodes around one, those across its sides first; kNone for
    /// those not kept.
    static constexpr std::array<std::array<int, 2>, 8> kAround{
        {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}}};
    void neighbors(std::uint32_t k, std::array<std::uint32_t, 8>& near) const {
        const auto in = static_cast<int>(k % kTileNodes);
        const int i = in % kTile, j = in / kTile;
        if (i > 0 && j > 0 && i < kTile - 1 && j < kTile - 1) {
            for (std::size_t e = 0; e < 8; ++e) {
                near[e] = static_cast<std::uint32_t>(static_cast<int>(k) + kAround[e][0] + kAround[e][1] * kTile);
            }
            return;
        }
        const std::size_t t = tile[k / kTileNodes];
        for (std::size_t e = 0; e < 8; ++e) {
            At p = place(t, i + kAround[e][0], j + kAround[e][1]);
            if (p.i < 0 || p.j < 0 || p.i >= side_ || p.j >= side_) {
                p = nearest(node_direction(p.face, p.i, p.j, step_));
            }
            const std::uint32_t slot = slots[tile_of(p)];
            near[e] = slot == kNone ? kNone
                                    : static_cast<std::uint32_t>(slot * kTileNodes +
                                                                 static_cast<std::size_t>(p.j % kTile * kTile + p.i % kTile));
        }
    }
    /// Whether two nodes next to each other are so across a side.
    [[nodiscard]] bool straight(std::uint32_t a, std::uint32_t b) const {
        std::array<std::uint32_t, 8> near{};
        neighbors(a, near);
        return std::find(near.begin(), near.begin() + 4, b) != near.begin() + 4;
    }
};

// ---------------------------------------------------------------------------
// The cache: a key of what the valleys are carved from, and kCarving, to be
// raised whenever they are carved otherwise; then the tiles and their nodes,
// in the machine's own bytes.
constexpr std::uint64_t kCarving = 2;
constexpr std::string_view kMagic = "sphorex deep valleys\n";

std::uint64_t key_of(const DeepTerrain& plain, const DeepValleyParams& p) {
    detail::Fnv1a h;
    h.add(kCarving);
    h.add(plain.sea_radius());
    h.add(p.spacing_km);
    h.add(p.cut);
    std::vector<Vec3> at;
    for (int i = 0; i < 1024; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / 1024;
        const double r = std::sqrt(1.0 - z * z), a = 2.399963229728653 * i;
        at.push_back({r * std::cos(a), r * std::sin(a), z});
    }
    std::vector<double> ground(at.size());
    plain.long_waves(at, DeepValleys::long_wave_m_of(p), ground);
    for (const double g : ground) h.add(g);
    return h.value();
}

struct Kept {
    int tiles = 0;
    std::vector<std::uint32_t> slots;
    std::vector<std::uint16_t> heights;
};

std::string encode(std::uint64_t key, const Kept& kept) {
    std::string out(kMagic);
    const auto put = [&](const void* data, std::size_t size) { out.append(static_cast<const char*>(data), size); };
    const std::uint64_t count = kept.heights.size();
    out.reserve(out.size() + 64 + kept.slots.size() * 4 + kept.heights.size() * 2);
    put(&key, sizeof key);
    put(&kept.tiles, sizeof kept.tiles);
    put(&count, sizeof count);
    put(kept.slots.data(), kept.slots.size() * sizeof(std::uint32_t));
    put(kept.heights.data(), kept.heights.size() * sizeof(std::uint16_t));
    return out;
}

std::optional<Kept> decode(std::string_view data, std::uint64_t key, int tiles) {
    if (!data.starts_with(kMagic)) return std::nullopt;
    data.remove_prefix(kMagic.size());
    const auto get = [&](void* to, std::size_t size) {
        if (data.size() < size) return false;
        std::memcpy(to, data.data(), size);
        data.remove_prefix(size);
        return true;
    };
    Kept kept;
    std::uint64_t found = 0, count = 0;
    if (!get(&found, sizeof found) || found != key || !get(&kept.tiles, sizeof kept.tiles) || kept.tiles != tiles ||
        !get(&count, sizeof count)) {
        return std::nullopt;
    }
    kept.slots.resize(6 * static_cast<std::size_t>(tiles) * static_cast<std::size_t>(tiles));
    if (data.size() != kept.slots.size() * sizeof(std::uint32_t) + count * sizeof(std::uint16_t)) return std::nullopt;
    kept.heights.resize(count);
    get(kept.slots.data(), kept.slots.size() * sizeof(std::uint32_t));
    get(kept.heights.data(), count * sizeof(std::uint16_t));
    return kept;
}

}  // namespace

DeepValleys::DeepValleys(const DeepValleyParams& params, double sea_radius_m, int tiles,
                         std::vector<std::uint32_t> slots, std::vector<std::uint16_t> heights, std::uint64_t seed)
    : params_(params),
      sea_radius_(sea_radius_m),
      tiles_(tiles),
      nodes_(tiles * kTile),
      step_(0.5 * kPi / (tiles * kTile)),
      slots_(std::move(slots)),
      heights_(std::move(heights)),
      seed_(seed) {
    require(params.spacing_km > 0.0 && std::isfinite(params.spacing_km), "spacing_km must be > 0");
    require(params.cut >= 0.0 && std::isfinite(params.cut), "cut must be >= 0");
    require(params.gullies >= 0.0 && params.gullies <= 0.2, "gullies must be in [0, 0.2]");
    require(params.rough >= 0.0 && params.rough <= 1.0, "rough must be in [0, 1]");
    require(sea_radius_m > 0.0 && tiles > 0, "a planet and its tiles must be larger than 0");
    require(slots_.size() == 6 * static_cast<std::size_t>(tiles) * static_cast<std::size_t>(tiles) &&
                heights_.size() % kTileNodes == 0,
            "the tiles must be whole");
    const std::size_t count = heights_.size() / kTileNodes;
    require(std::ranges::all_of(slots_, [&](std::uint32_t s) { return s == kNoTile || s < count; }),
            "a tile must be one of those kept");
    kept_.assign(count, 0);
    for (std::size_t t = 0; t < slots_.size(); ++t) {
        if (slots_[t] != kNoTile) kept_[slots_[t]] = static_cast<std::uint32_t>(t);
    }
    detail::Fnv1a h;
    h.add(heights_.data(), heights_.size() * sizeof(std::uint16_t));
    whole_ = {kGoneM, kGoneM, std::numeric_limits<double>::infinity()};
    for (std::size_t t = 0; t < count; ++t) {
        const auto [low, high] = std::minmax_element(heights_.begin() + static_cast<std::ptrdiff_t>(t * kTileNodes),
                                                     heights_.begin() + static_cast<std::ptrdiff_t>((t + 1) * kTileNodes));
        spans_.emplace_back(*low, *high);
        whole_.low = std::min(whole_.low, kLowestM + kStepM * *low);
        whole_.high = std::max(whole_.high, kLowestM + kStepM * *high);
    }
    char text[160];
    std::snprintf(text, sizeof text, "valleys 2 %a %a %a %a %016llx", params.spacing_km, params.cut, params.gullies,
                  params.rough, static_cast<unsigned long long>(h.value()));
    name_ = text;
}

Vec3 DeepValleys::node_direction(std::uint32_t node) const {
    const std::uint32_t t = kept_[node / kTileNodes];
    const auto per = static_cast<std::uint32_t>(tiles_);
    const auto in = static_cast<std::uint32_t>(node % kTileNodes);
    return terrain::node_direction(static_cast<int>(t / (per * per)),
                                   static_cast<double>(t % per * kTile + in % kTile),
                                   static_cast<double>(t / per % per * kTile + in / kTile), step_);
}

std::uint32_t DeepValleys::node_at(const Vec3& dir) const {
    const int face = face_of(dir);
    const OnFace q = on_face(dir, face);
    const auto at = [&](double c) {
        return std::clamp(static_cast<int>(std::lround(index_of(std::atan2(c, q.w), step_))), 0, nodes_ - 1);
    };
    const int i = at(q.u), j = at(q.v);
    const std::uint32_t slot = slots_[static_cast<std::size_t>((face * tiles_ + j / kTile) * tiles_ + i / kTile)];
    if (slot == kNoTile) return kNoNode;
    return static_cast<std::uint32_t>(slot * kTileNodes + static_cast<std::size_t>(j % kTile * kTile + i % kTile));
}

DeepValleys::Drainage DeepValleys::drainage(ProgressSpan progress) const { return Nodes(*this).flood(progress); }

double DeepValleys::kept(int face, int i, int j) const {
    const std::uint32_t slot = slots_[static_cast<std::size_t>((face * tiles_ + j / kTile) * tiles_ + i / kTile)];
    if (slot == kNoTile) return kGoneM;
    return kLowestM + kStepM * heights_[slot * kTileNodes + static_cast<std::size_t>(j % kTile * kTile + i % kTile)];
}

double DeepValleys::node(int face, int i, int j) const {
    if (i >= 0 && j >= 0 && i < nodes_ && j < nodes_) return kept(face, i, j);
    // Past the edge: between the nodes of the face that is there.
    const Vec3 dir = terrain::node_direction(face, i, j, step_);
    const int other = face_of(dir);
    const OnFace q = on_face(dir, other);
    const double x = std::clamp(index_of(std::atan2(q.u, q.w), step_), 0.0, nodes_ - 1.0);
    const double y = std::clamp(index_of(std::atan2(q.v, q.w), step_), 0.0, nodes_ - 1.0);
    const int x0 = std::min(static_cast<int>(x), nodes_ - 2), y0 = std::min(static_cast<int>(y), nodes_ - 2);
    const double s = x - x0, t = y - y0;
    return (1.0 - t) * ((1.0 - s) * kept(other, x0, y0) + s * kept(other, x0 + 1, y0)) +
           t * ((1.0 - s) * kept(other, x0, y0 + 1) + s * kept(other, x0 + 1, y0 + 1));
}

double DeepValleys::share_at(double height_m) noexcept { return detail::smoothstep(kGoneM, kShoreM, height_m); }

DeepValleys::Place DeepValleys::at(const Vec3& dir) const {
    Place out;
    double total = 0.0;
    const int home = face_of(dir);
    const double edge = nodes_ - 0.5 + kBlend;  // where a face ends, blended
    const auto add = [&](int face) {
        const OnFace q = on_face(dir, face);
        if (q.w <= 0.0) return true;
        const double x = index_of(std::atan2(q.u, q.w), step_);
        const double y = index_of(std::atan2(q.v, q.w), step_);
        const double inside_x = std::min(x + 0.5 + kBlend, edge - x), inside_y = std::min(y + 0.5 + kBlend, edge - y);
        if (inside_x <= 0.0 || inside_y <= 0.0) return true;
        const double weight =
            detail::smoothstep(0.0, 2.0 * kBlend, inside_x) * detail::smoothstep(0.0, 2.0 * kBlend, inside_y);
        const double fx = std::floor(x), fy = std::floor(y);
        const int i = static_cast<int>(fx) - 1, j = static_cast<int>(fy) - 1;
        const Spline sx = spline(x - fx), sy = spline(y - fy);
        std::array<double, 16> h;
        if (i >= 0 && j >= 0 && i + 3 < nodes_ && j + 3 < nodes_ && i % kTile < kTile - 3 && j % kTile < kTile - 3) {
            // All in one tile.
            const std::uint32_t slot =
                slots_[static_cast<std::size_t>((face * tiles_ + j / kTile) * tiles_ + i / kTile)];
            if (slot == kNoTile) {
                h.fill(kGoneM);
            } else {
                const std::uint16_t* from =
                    &heights_[slot * kTileNodes + static_cast<std::size_t>(j % kTile * kTile + i % kTile)];
                for (std::size_t n = 0; n < 16; ++n) h[n] = kLowestM + kStepM * from[n / 4 * kTile + n % 4];
            }
        } else {
            for (int n = 0; n < 16; ++n) h[static_cast<std::size_t>(n)] = node(face, i + n % 4, j + n / 4);
        }
        double value = 0.0, along_x = 0.0, along_y = 0.0;
        for (std::size_t b = 0; b < 4; ++b) {
            double row = 0.0, change = 0.0;
            for (std::size_t a = 0; a < 4; ++a) {
                row += sx.value[a] * h[4 * b + a];
                change += sx.slope[a] * h[4 * b + a];
            }
            value += sy.value[b] * row;
            along_x += sy.value[b] * change;
            along_y += sy.slope[b] * row;
        }
        // The angles' own slopes over the sphere, per metre.
        const double per = 1.0 / (step_ * sea_radius_);
        const double uw = along_x * per / (q.u * q.u + q.w * q.w), vw = along_y * per / (q.v * q.v + q.w * q.w);
        out.height_m += weight * value;
        out.slope += off_face({q.w * uw, q.w * vw, -q.u * uw - q.v * vw}, face) * weight;
        total += weight;
        // Well inside its face, no other is near.
        return std::min(inside_x, inside_y) < 2.0 * kBlend;
    };
    if (add(home)) {
        for (int face = 0; face < 6; ++face) {
            if (face / 2 != home / 2) (void)add(face);
        }
    }
    if (total != 1.0) {
        out.height_m /= total;
        out.slope = out.slope / total;
    }
    out.share = share_at(out.height_m);
    return out;
}

DeepValleys::Cells::Cells() noexcept {
    for (auto& c : cell) c.fill(std::numeric_limits<std::int64_t>::min());
}

int DeepValleys::gullies_over(double width_m) const noexcept {
    int count = 0;
    if (params_.gullies == 0.0) return 0;
    while (count < kGullies && std::ldexp(gully_m(), -count) >= width_m) ++count;
    return count;
}

std::pair<double, double> DeepValleys::gully_bounds(int octave) const noexcept {
    const double depth = params_.gullies * std::ldexp(gully_m(), -octave);
    return {-(1.0 - kLift) * depth, (1.0 + kLift) * depth};
}

double DeepValleys::gullies_slope() const noexcept {
    const double over = params_.gullies / kShallow;
    return kGulliesChange * over * std::max(1.0, over);
}

void DeepValleys::gullies(const Vec3& dir, const Place& place, std::span<double> out, Cells* cells) const {
    Cells own;
    if (cells == nullptr) cells = &own;
    Vec3 slope = place.slope;
    const double all = 1.0 - std::exp(-2.0 * slope.length() / kGullySlope);
    double width = gully_m();
    for (std::size_t k = 0; k < out.size(); ++k, width *= 0.5) {
        const double steep = slope.length();
        if (!(steep > 1e-9)) {
            out[k] = 0.0;
            continue;
        }
        const Vec3 shift{17.3 * static_cast<double>(k), -9.1 * static_cast<double>(k), 4.7 * static_cast<double>(k)};
        const Vec3 p = dir * (sea_radius_ / width) + shift;
        const std::array<std::int64_t, 3> cell{static_cast<std::int64_t>(std::floor(p.x)),
                                               static_cast<std::int64_t>(std::floor(p.y)),
                                               static_cast<std::int64_t>(std::floor(p.z))};
        auto& points = cells->points[k];
        if (cells->cell[k] != cell) {
            cells->cell[k] = cell;
            // Hashed by z, then y, then x: what a plane and a row share, once.
            const std::uint64_t octave = mix64(seed_ + k);
            std::size_t n = 0;
            for (std::int64_t z = cell[2] - 1; z <= cell[2] + 1; ++z) {
                const std::uint64_t plane = mix64(octave ^ static_cast<std::uint64_t>(z));
                for (std::int64_t y = cell[1] - 1; y <= cell[1] + 1; ++y) {
                    const std::uint64_t row = mix64(plane ^ static_cast<std::uint64_t>(y));
                    for (std::int64_t x = cell[0] - 1; x <= cell[0] + 1; ++x, ++n) {
                        const std::uint64_t h = mix64(row ^ static_cast<std::uint64_t>(x));
                        const auto within = [&](int from) {
                            return static_cast<double>(h >> from & 0x1fffff) / 2097152.0;
                        };
                        points[0][n] = static_cast<double>(x) + within(0);
                        points[1][n] = static_cast<double>(y) + within(21);
                        points[2][n] = static_cast<double>(z) + within(42);
                    }
                }
            }
        }
        const Vec3 across = cross(dir, slope) / steep;
        std::array<double, 2> sums{};
        stripes(points, p, across, sums);
        const double norm = std::max(std::sqrt(sums[0] * sums[0] + sums[1] * sums[1]), kFaint);
        const double ratio = steep / kSteepest;
        const double depth = params_.gullies * width * all * (steep * steep / (steep * steep + kHalfDeep)) /
                             (1.0 + ratio * ratio * ratio * ratio);
        out[k] = depth * (sums[0] / norm + kLift);
        slope += across * (-depth * sums[1] / norm * 2.0 * kPi / width);
    }
}

DeepValleys::Range DeepValleys::range(const Vec3& centre, double angle) const {
    if (angle > 0.05 || nodes_ < 2 * kTile) return whole_;
    Range out{std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), 0.0};
    // An angle of a face changes at most this much faster than the direction
    // (√1.5 at the corners of the cube), with a margin past them.
    const double reach = 1.35 * angle / step_;
    for (int face = 0; face < 6; ++face) {
        const OnFace q = on_face(centre, face);
        if (q.w <= 0.0) continue;
        const double x = index_of(std::atan2(q.u, q.w), step_), y = index_of(std::atan2(q.v, q.w), step_);
        const double past = reach + kBlend + 0.5;
        if (x < -past || y < -past || x > nodes_ - 1 + past || y > nodes_ - 1 + past) continue;
        const auto first = [&](double c) { return std::max(static_cast<int>(std::floor(c - reach)) - 1, -5); };
        const auto last = [&](double c) { return std::min(static_cast<int>(std::floor(c + reach)) + 2, nodes_ + 4); };
        const int i0 = first(x), i1 = last(x), j0 = first(y), j1 = last(y);
        if (i1 - i0 > kTile / 2) {
            // Wide: by whole tiles. Past the edges, the other faces' tiles.
            if (i0 < 0 || j0 < 0 || i1 >= nodes_ || j1 >= nodes_) return whole_;
            for (int j = j0 / kTile; j <= j1 / kTile; ++j) {
                for (int i = i0 / kTile; i <= i1 / kTile; ++i) {
                    const std::uint32_t slot = slots_[static_cast<std::size_t>((face * tiles_ + j) * tiles_ + i)];
                    const bool none = slot == kNoTile;
                    out.low = std::min(out.low, none ? kGoneM : kLowestM + kStepM * spans_[slot].first);
                    out.high = std::max(out.high, none ? kGoneM : kLowestM + kStepM * spans_[slot].second);
                }
            }
            out.slope = std::numeric_limits<double>::infinity();
            continue;
        }
        double steepest = 0.0;
        std::vector<double> row(static_cast<std::size_t>(i1 - i0 + 1));
        for (int j = j0; j <= j1; ++j) {
            double before = 0.0;
            for (int i = i0; i <= i1; ++i) {
                const double h = node(face, i, j);
                out.low = std::min(out.low, h);
                out.high = std::max(out.high, h);
                if (i > i0) steepest = std::max(steepest, std::abs(h - before));
                double& below = row[static_cast<std::size_t>(i - i0)];
                if (j > j0) steepest = std::max(steepest, std::abs(h - below));
                before = below = h;
            }
        }
        // Along both angles at once, each at most 1.35 times as fast.
        out.slope = std::max(out.slope, 2.0 * 1.35 * steepest / (step_ * sea_radius_));
        // Blended with another face, the weights change too.
        if (std::min(x, y) - reach < kBlend + 1.0 || std::max(x, y) + reach > nodes_ - 2.0 - kBlend) {
            out.slope = std::numeric_limits<double>::infinity();
        }
    }
    return out;
}

double carve_valleys_cost(double radius_km, const DeepValleyParams& params) {
    // The nodes of the whole sphere, of which about a third are kept: on the
    // Earth's 120 million, 27 s.
    const double side = 0.5 * kPi * radius_km / params.spacing_km;
    return 0.22e-3 * 6.0 * side * side;
}

std::shared_ptr<const DeepValleys> carve_valleys(const DeepTerrain& plain, const DeepValleyParams& params,
                                                 const std::filesystem::path& cache, DeepValleysSource* source,
                                                 ProgressSpan progress) {
    require(params.spacing_km > 0.0 && std::isfinite(params.spacing_km), "spacing_km must be > 0");
    require(params.cut >= 0.0 && std::isfinite(params.cut), "cut must be >= 0");
    require(!plain.valleys() && !plain.waters(), "the terrain must have no valleys or waters yet");
    Nodes nodes(plain, params);
    const std::uint64_t seed = derive_seed(plain.params().tectonics.seed, 131);
    const auto make = [&](Kept kept) {
        return std::make_shared<const DeepValleys>(params, plain.sea_radius(), kept.tiles, std::move(kept.slots),
                                                   std::move(kept.heights), seed);
    };
    if (source != nullptr) *source = DeepValleysSource::Carved;
    progress.stage("deep valleys");
    const double shortest = DeepValleys::long_wave_m_of(params);
    std::uint64_t key = 0;
    std::filesystem::path path;
    if (!cache.empty()) {
        key = key_of(plain, params);
        char file[48];
        std::snprintf(file, sizeof file, "deep-valleys-%016llx.bin", static_cast<unsigned long long>(key));
        path = cache / file;
        if (const std::optional<std::string> data = detail::read_whole_file(path)) {
            if (std::optional<Kept> kept = decode(*data, key, nodes.tiles())) {
                try {
                    auto valleys = make(std::move(*kept));
                    if (source != nullptr) *source = DeepValleysSource::Cache;
                    progress.report(1.0);
                    return valleys;
                } catch (const std::invalid_argument&) {
                    // Not sound after all: carved again, and written over.
                }
            }
        }
    }
    nodes.take(plain, shortest, progress.part(0.0, 0.3));
    for (int pass = 0; pass < kPasses; ++pass) {
        nodes.run(params.cut / kPasses, progress.part(0.3 + 0.65 * pass / kPasses, 0.3 + 0.65 * (pass + 1) / kPasses));
    }
    Kept kept{nodes.tiles(), std::move(nodes.slots), {}};
    kept.heights.resize(nodes.z.size());
    std::ranges::transform(nodes.z, kept.heights.begin(), [](float h) {
        const double v = std::round((static_cast<double>(h) - DeepValleys::kLowestM) / DeepValleys::kStepM);
        return static_cast<std::uint16_t>(std::clamp(v, 0.0, 65535.0));
    });
    nodes.z = {};
    if (!cache.empty() && detail::write_whole_file(path, encode(key, kept)) && source != nullptr) {
        *source = DeepValleysSource::CarvedAndCached;
    }
    auto valleys = make(std::move(kept));
    progress.report(1.0);
    return valleys;
}

}  // namespace sphorex::terrain
