#include "sphorex/procgen/deep_rivers.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/random.hpp"

#include <algorithm>
#include <atomic>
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

}  // namespace

std::shared_ptr<const terrain::DeepWaters> deep_waters(const PlanetModels& models, const terrain::DeepTerrain& plain,
                                                       const DeepRiverParams& params) {
    require(models.rivers != nullptr, "the models have no rivers");
    require(params.min_discharge_m3s >= 0.0 && params.width_coefficient > 0.0 && params.depth_coefficient > 0.0,
            "invalid discharge or hydraulic geometry");
    require(params.step_m > 0.0, "step_m must be > 0");
    const surface::Rivers& rivers = *models.rivers;
    const terrain::VoxelPlanet& planet = rivers.planet();
    const std::vector<terrain::Column>& columns = planet.columns();
    const double radius = plain.sea_radius();
    const std::uint64_t seed = derive_seed(plain.params().tectonics.seed, 211);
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

    char name[96];
    std::snprintf(name, sizeof name, "rivers 1 of %g m3/s", params.min_discharge_m3s);
    return std::make_shared<const terrain::DeepWaters>(std::move(kept), std::move(lakes), radius, params.shapes,
                                                       seed, name);
}

}  // namespace sphorex::procgen
