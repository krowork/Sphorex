#include "sphorex/procgen/deep_rivers.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <thread>

namespace sphorex::procgen {

namespace {

void require(bool ok, const char* what) {
    if (!ok) throw std::invalid_argument(std::string("deep_waters: ") + what);
}

constexpr double kInfinity = std::numeric_limits<double>::infinity();

/// Runs f(i) for i in [0, n) on the machine's threads.
template <class F>
void in_parallel(std::size_t n, F&& f) {
    const unsigned threads = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), 16u));
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) {
        pool.emplace_back([&] {
            for (std::size_t i = next++; i < n; i = next++) f(i);
        });
    }
    for (std::thread& t : pool) t.join();
}

struct Laid {
    std::vector<terrain::RiverStretch> rivers;
    std::vector<terrain::LakeArea> lakes;
};

/// The rivers and lakes, laid out (see the header).
Laid lay(const PlanetModels& models, const terrain::DeepTerrain& plain, const DeepRiverParams& params,
         std::uint64_t seed) {
    const surface::Rivers& rivers = *models.rivers;
    const terrain::VoxelPlanet& planet = rivers.planet();
    const std::vector<terrain::Column>& columns = planet.columns();
    const double radius = plain.sea_radius();
    // Only for its warp, to find where a river runs.
    const terrain::DeepWaters warp({}, {}, radius, params.shapes, seed);
    const auto centre = [&](std::size_t c) { return columns[c].surface.tri.vertex_centroid().normalized(); };

    // A stretch from each column whose water is a river to its receiver.
    std::vector<std::uint32_t> from;
    std::vector<std::int64_t> stretch_of(columns.size(), -1);
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (rivers.kind(c) == surface::WaterKind::Sea || rivers.receiver(c) == surface::Rivers::kNone) continue;
        if (rivers.discharge_m3s(c) < params.min_discharge_m3s) continue;
        stretch_of[c] = static_cast<std::int64_t>(from.size());
        from.push_back(static_cast<std::uint32_t>(c));
    }

    // The ground along each, before the levels are made to fall.
    std::vector<terrain::RiverStretch> stretches(from.size());
    in_parallel(from.size(), [&](std::size_t i) {
        const std::size_t c = from[i];
        terrain::RiverStretch& s = stretches[i];
        s.from = centre(c);
        s.to = centre(rivers.receiver(c));
        const double q = rivers.discharge_m3s(c);
        s.width_m = params.width_coefficient * std::sqrt(q);
        s.depth_m = params.depth_coefficient * std::pow(q, 0.4);
        const double length = angle_between(s.from, s.to) * radius;
        const auto n = static_cast<std::size_t>(std::ceil(length / params.step_m)) + 1;
        const Vec3 normal = s.from.cross(s.to).normalized();
        const double aside = 0.25 * s.width_m / radius;
        s.levels_m.resize(std::max<std::size_t>(n, 2));
        for (std::size_t k = 0; k < s.levels_m.size(); ++k) {
            const double t = static_cast<double>(k) / static_cast<double>(s.levels_m.size() - 1);
            const Vec3 p = warp.unwarp(slerp(s.from, s.to, t));
            double ground = plain.elevation(p, 0);
            for (const double side : {-aside, aside}) {
                ground = std::min(ground, plain.elevation((p + normal * side).normalized(), 0));
            }
            s.levels_m[k] = ground;
        }
    });

    // Downstream from the sources: never higher than upstream, the sea's
    // level in the sea, and afresh past it.
    std::vector<std::uint32_t> waiting(columns.size(), 0);  // stretches into each column not yet done
    for (const std::uint32_t c : from) {
        if (stretch_of[rivers.receiver(c)] >= 0) ++waiting[rivers.receiver(c)];
    }
    std::vector<double> arriving(columns.size(), kInfinity);
    std::vector<std::uint32_t> ready;
    for (const std::uint32_t c : from) {
        if (waiting[c] == 0) ready.push_back(c);
    }
    std::vector<bool> wet(from.size(), false);
    while (!ready.empty()) {
        const std::uint32_t c = ready.back();
        ready.pop_back();
        const std::size_t i = static_cast<std::size_t>(stretch_of[c]);
        terrain::RiverStretch& s = stretches[i];
        double upstream = arriving[c];
        bool land = false;
        for (double& level : s.levels_m) {
            if (level < 0.0) {
                level = 0.0;
                upstream = kInfinity;
                continue;
            }
            level = std::min(level, upstream);
            upstream = level;
            land = true;
        }
        wet[i] = land;
        const std::uint32_t r = rivers.receiver(c);
        if (stretch_of[r] < 0) continue;
        arriving[r] = std::min(arriving[r], upstream);
        if (--waiting[r] == 0) ready.push_back(r);
    }
    std::vector<terrain::RiverStretch> kept;
    for (std::size_t i = 0; i < stretches.size(); ++i) {
        if (wet[i]) kept.push_back(std::move(stretches[i]));
    }

    // The lakes: lake columns side by side at one level.
    std::vector<terrain::LakeArea> lakes;
    if (params.lakes) {
        const int depth = planet.terrain().grid().depth();
        std::vector<bool> seen(columns.size(), false);
        for (std::size_t c = 0; c < columns.size(); ++c) {
            if (seen[c] || rivers.kind(c) != surface::WaterKind::Lake) continue;
            const double level_km = rivers.lake_level_km(c);
            terrain::LakeArea lake;
            lake.depth = depth;
            lake.level_m = level_km * 1000.0 - plain.params().sea_level_m;
            std::vector<std::size_t> stack{c};
            seen[c] = true;
            while (!stack.empty()) {
                const std::size_t k = stack.back();
                stack.pop_back();
                lake.cells.push_back(surface_index(columns[k].surface.id));
                for (const std::uint32_t n : columns[k].neighbors) {
                    if (!seen[n] && rivers.kind(n) == surface::WaterKind::Lake && rivers.lake_level_km(n) == level_km) {
                        seen[n] = true;
                        stack.push_back(n);
                    }
                }
            }
            std::sort(lake.cells.begin(), lake.cells.end());
            if (lake.level_m > 0.5) lakes.push_back(std::move(lake));
        }
    }

    return {std::move(kept), std::move(lakes)};
}

// The cache. What the waters are laid from goes into its key: the rivers
// model column by column, the ground of the terrain at some places and its
// sea, the parameters, and kLayout, to be raised whenever lay() lays them
// otherwise. A file is the key, then the waters, all in the machine's own
// bytes (a cache is for the machine that made it).
constexpr std::uint64_t kLayout = 1;
constexpr char kMagic[] = "sphorex deep waters\n";

class Hash {
public:
    template <class T>
    void add(const T& v) {
        static_assert(std::is_arithmetic_v<T>);
        const auto* bytes = reinterpret_cast<const unsigned char*>(&v);
        for (std::size_t i = 0; i < sizeof v; ++i) {
            h_ ^= bytes[i];
            h_ *= 0x100000001b3ull;
        }
    }
    [[nodiscard]] std::uint64_t value() const { return h_; }

private:
    std::uint64_t h_ = 0xcbf29ce484222325ull;
};

/// Directions spread evenly over the sphere (a Fibonacci lattice).
std::vector<Vec3> fibonacci_directions(int count) {
    std::vector<Vec3> out;
    for (int i = 0; i < count; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / count;
        const double r = std::sqrt(1.0 - z * z);
        const double a = 2.399963229728653 * i;
        out.push_back({r * std::cos(a), r * std::sin(a), z});
    }
    return out;
}

std::uint64_t key_of(const PlanetModels& models, const terrain::DeepTerrain& plain, const DeepRiverParams& p,
                     std::uint64_t seed) {
    Hash h;
    h.add(kLayout);
    h.add(seed);
    const surface::Rivers& rivers = *models.rivers;
    const std::vector<terrain::Column>& columns = rivers.planet().columns();
    h.add(columns.size());
    for (std::size_t c = 0; c < columns.size(); ++c) {
        h.add(columns[c].surface.id.raw());
        h.add(static_cast<int>(rivers.kind(c)));
        h.add(rivers.receiver(c));
        h.add(rivers.discharge_m3s(c));
        h.add(rivers.lake_level_km(c));
    }
    h.add(plain.sea_radius());
    h.add(plain.params().sea_level_m);
    for (const Vec3& d : fibonacci_directions(256)) h.add(plain.elevation(d, 0));
    for (const double v : {p.min_discharge_m3s, p.width_coefficient, p.depth_coefficient, p.step_m}) h.add(v);
    h.add(p.lakes);
    const terrain::DeepWaterParams& s = p.shapes;
    for (const double v : {s.meander_wavelength_m, s.meander_m, s.meander_gain, s.valley_m, s.wall_slope,
                           s.levee_m, s.shore_m, s.shore_slope}) {
        h.add(v);
    }
    h.add(s.meander_octaves);
    return h.value();
}

template <class T>
void put(std::string& out, const T& v) {
    out.append(reinterpret_cast<const char*>(&v), sizeof v);
}

/// Reads values from a file's bytes; false once any is missing.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    template <class T>
    bool get(T& v) {
        if (data_.size() - at_ < sizeof v) return false;
        std::memcpy(&v, data_.data() + at_, sizeof v);
        at_ += sizeof v;
        return true;
    }
    [[nodiscard]] bool done() const { return at_ == data_.size(); }

private:
    std::string_view data_;
    std::size_t at_ = 0;
};

std::string encode(std::uint64_t key, const Laid& laid) {
    std::string out(kMagic);
    put(out, key);
    put(out, laid.rivers.size());
    for (const terrain::RiverStretch& r : laid.rivers) {
        for (const Vec3& v : {r.from, r.to}) {
            put(out, v.x);
            put(out, v.y);
            put(out, v.z);
        }
        put(out, r.width_m);
        put(out, r.depth_m);
        put(out, r.levels_m.size());
        for (const double l : r.levels_m) put(out, l);
    }
    put(out, laid.lakes.size());
    for (const terrain::LakeArea& l : laid.lakes) {
        put(out, l.depth);
        put(out, l.level_m);
        put(out, l.cells.size());
        for (const std::uint64_t c : l.cells) put(out, c);
    }
    return out;
}

/// The waters of a file, if it is one of the key.
std::optional<Laid> decode(std::string_view data, std::uint64_t key) {
    const std::string_view magic(kMagic);
    if (!data.starts_with(magic)) return std::nullopt;
    Reader in(data.substr(magic.size()));
    std::uint64_t found = 0;
    std::size_t count = 0;
    if (!in.get(found) || found != key || !in.get(count) || count > data.size()) return std::nullopt;
    Laid laid;
    laid.rivers.resize(count);
    for (terrain::RiverStretch& r : laid.rivers) {
        std::size_t levels = 0;
        if (!in.get(r.from.x) || !in.get(r.from.y) || !in.get(r.from.z) || !in.get(r.to.x) || !in.get(r.to.y) ||
            !in.get(r.to.z) || !in.get(r.width_m) || !in.get(r.depth_m) || !in.get(levels) || levels > data.size()) {
            return std::nullopt;
        }
        r.levels_m.resize(levels);
        for (double& l : r.levels_m) {
            if (!in.get(l)) return std::nullopt;
        }
    }
    if (!in.get(count) || count > data.size()) return std::nullopt;
    laid.lakes.resize(count);
    for (terrain::LakeArea& l : laid.lakes) {
        std::size_t cells = 0;
        if (!in.get(l.depth) || !in.get(l.level_m) || !in.get(cells) || cells > data.size()) return std::nullopt;
        l.cells.resize(cells);
        for (std::uint64_t& c : l.cells) {
            if (!in.get(c)) return std::nullopt;
        }
    }
    if (!in.done()) return std::nullopt;
    return laid;
}

std::optional<std::string> read_whole(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) return std::nullopt;
    return data;
}

/// Writes a file whole or not at all (to one beside it, then renamed);
/// false if it could not.
bool write_whole(const std::filesystem::path& path, const std::string& data) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::filesystem::path temporary = path;
    temporary += ".part";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out || !out.write(data.data(), static_cast<std::streamsize>(data.size())) || !out.flush()) {
            std::filesystem::remove(temporary, error);
            return false;
        }
    }
    std::filesystem::rename(temporary, path, error);
    if (error) std::filesystem::remove(temporary, error);
    return !error;
}

}  // namespace

std::shared_ptr<const terrain::DeepWaters> deep_waters(const PlanetModels& models, const terrain::DeepTerrain& plain,
                                                       const DeepRiverParams& params,
                                                       const std::filesystem::path& cache, DeepWatersSource* source) {
    require(models.rivers != nullptr, "the models have no rivers");
    require(params.min_discharge_m3s >= 0.0 && params.width_coefficient > 0.0 && params.depth_coefficient > 0.0,
            "invalid discharge or hydraulic geometry");
    require(params.step_m > 0.0, "step_m must be > 0");
    const std::uint64_t seed = derive_seed(plain.params().tectonics.seed, 211);
    char name[96];
    std::snprintf(name, sizeof name, "rivers 1 of %g m3/s", params.min_discharge_m3s);
    const auto make = [&](Laid laid) {
        return std::make_shared<const terrain::DeepWaters>(std::move(laid.rivers), std::move(laid.lakes),
                                                           plain.sea_radius(), params.shapes, seed, name);
    };
    if (source != nullptr) *source = DeepWatersSource::Laid;
    if (cache.empty()) return make(lay(models, plain, params, seed));

    const std::uint64_t key = key_of(models, plain, params, seed);
    char file[48];
    std::snprintf(file, sizeof file, "deep-waters-%016llx.bin", static_cast<unsigned long long>(key));
    const std::filesystem::path path = cache / file;
    if (const std::optional<std::string> data = read_whole(path)) {
        if (std::optional<Laid> laid = decode(*data, key)) {
            try {
                auto waters = make(std::move(*laid));
                if (source != nullptr) *source = DeepWatersSource::Cache;
                return waters;
            } catch (const std::invalid_argument&) {
                // Not sound after all: laid again, and written over.
            }
        }
    }
    Laid laid = lay(models, plain, params, seed);
    if (write_whole(path, encode(key, laid)) && source != nullptr) *source = DeepWatersSource::LaidAndCached;
    return make(std::move(laid));
}

}  // namespace sphorex::procgen
