#include "sphorex/procgen/planet_cells.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace sphorex::procgen {

namespace {

constexpr std::array<CellKindInfo, kCellKindCount> kInfo{{
    {"air", Phase::Gas, false, false},
    {"rock", Phase::Solid, true, false},
    {"sea water", Phase::Liquid, true, false},
    {"river", Phase::Liquid, true, false},
    {"lake", Phase::Liquid, true, false},
    {"dry lake bed", Phase::Solid, true, false},
    {"cloud", Phase::Gas, false, true},
    {"ice sheet", Phase::Solid, true, false},
    {"sea ice", Phase::Solid, true, true},
    {"rain", Phase::Gas, false, true},
    {"snowfall", Phase::Gas, false, true},
}};

}  // namespace

const CellKindInfo& info(CellKind kind) { return kInfo[static_cast<std::size_t>(kind)]; }

const char* to_string(CellKind kind) { return info(kind).name; }

PlanetCells::PlanetCells(std::shared_ptr<const terrain::VoxelPlanet> planet,
                         std::shared_ptr<const surface::Rivers> rivers,
                         std::shared_ptr<const clouds::CloudField> clouds,
                         std::shared_ptr<const climate::ClimateMap> climate)
    : planet_(std::move(planet)), rivers_(std::move(rivers)), clouds_(std::move(clouds)), climate_(std::move(climate)) {
    if (!planet_) throw std::invalid_argument("planet cells: a planet is required");
    if (rivers_ && rivers_->planet() != *planet_) {
        throw std::invalid_argument("planet cells: the rivers are of another planet");
    }
    if (climate_ && climate_->column_count() != planet_->columns().size()) {
        throw std::invalid_argument("planet cells: the climate is of another planet");
    }
    const auto& cols = planet_->columns();
    columns_ = cols.size();
    shells_ = planet_->grid().layers().num_shells();
    kinds_.assign(columns_ * shells_, CellKind::Air);

    // The planet's rock, sea and air.
    for (std::size_t c = 0; c < columns_; ++c) {
        for (std::uint32_t s = 0; s < shells_; ++s) {
            const terrain::Material m = planet_->material(cols[c], s);
            at(c, s) = m == terrain::Material::Rock    ? CellKind::Rock
                       : m == terrain::Material::Water ? CellKind::Sea
                                                       : CellKind::Air;
        }
    }
    // Its rivers and lakes take over their columns' top cells.
    if (rivers_) {
        for (std::size_t c = 0; c < columns_; ++c) {
            const std::uint32_t top = cols[c].rock_shells - 1;  // a column has at least one rock shell
            switch (rivers_->kind(c)) {
                case surface::WaterKind::River: at(c, top) = CellKind::River; break;
                case surface::WaterKind::DryLake: at(c, top) = CellKind::DryLake; break;
                case surface::WaterKind::Lake:
                    for (std::uint32_t s = top; s <= top + rivers_->lake_shells(c) && s < shells_; ++s) {
                        at(c, s) = CellKind::Lake;
                    }
                    break;
                default: break;
            }
        }
    }
    // The ice sheets over the ground (rock, river, lake...) of the land.
    ice_sheet_shells_.assign(columns_, {0u, 0u});
    if (climate_) {
        for (std::size_t c = 0; c < columns_; ++c) {
            if (planet_->water_shells(cols[c]) > 0) continue;
            const double ice_m = climate_->land_ice_m(climate_->column_cell(c));
            if (ice_m <= 0.0) continue;
            std::uint32_t ground = 0;
            while (ground < shells_ && at(c, ground) != CellKind::Air) ++ground;
            const double top_r = planet_->terrain().radius_of(cols[c].terrain.elevation_km + ice_m / 1000.0);
            std::uint32_t end = ground;
            while (end < shells_) {
                const auto [ri, ro] = planet_->grid().layers().shell_interval(end);
                if (0.5 * (ri + ro) >= top_r) break;
                ++end;
            }
            for (std::uint32_t s = ground; s < end; ++s) at(c, s) = CellKind::IceSheet;
            if (ground < end) ice_sheet_shells_[c] = {ground, end};
        }
    }
    for (const CellKind k : kinds_) ++counts_[static_cast<std::size_t>(k)];
    // The top of what fills each column: clouds only come over it, and the sea
    // ice only takes over the sea, so it stays where it is.
    ground_.assign(columns_, 0u);
    for (std::size_t c = 0; c < columns_; ++c) {
        while (ground_[c] < shells_ && at(c, ground_[c]) != CellKind::Air) ++ground_[c];
    }
    sea_ice_shell_.assign(columns_, shells_);

    // Room for the clouds.
    cloud_shells_.assign(columns_, {0u, 0u});
    high_shells_.assign(columns_, {0u, 0u});
    falling_.assign(columns_, CellKind::Air);
    samples_.assign(columns_, clouds::CloudField::Sample{});
    if (clouds_) {
        probes_.reserve(columns_);
        for (const terrain::Column& col : cols) {
            probes_.push_back(clouds_->probe(col.surface.tri.vertex_centroid().normalized()));
        }
        // The rise of a cloud's top from one column to the next: kCloudSlope
        // of the mean distance between their centres, at the tropopause, in
        // the shells there.
        double angles = 0.0;
        std::size_t pairs = 0;
        for (std::size_t c = 0; c < columns_; ++c) {
            const Vec3 here = cols[c].surface.tri.vertex_centroid().normalized();
            for (const std::uint32_t n : cols[c].neighbors) {
                if (n <= c) continue;
                const Vec3 there = cols[n].surface.tri.vertex_centroid().normalized();
                angles += std::acos(std::clamp(here.dot(there), -1.0, 1.0));
                ++pairs;
            }
        }
        const RadialLayers& layers = planet_->grid().layers();
        const std::uint32_t top = std::clamp<std::uint32_t>(shell_above(ceiling_km()), 1u, shells_);
        const double shell = layers.boundary(top) - layers.boundary(top - 1);
        const double spacing = pairs > 0 ? angles / static_cast<double>(pairs) * layers.boundary(top) : 0.0;
        cloud_step_shells_ =
            static_cast<std::uint32_t>(std::max(1.0, std::round(kCloudSlope * spacing / std::max(shell, 1e-12))));
    }
}

CellKind PlanetCells::kind(CellId id) const {
    const auto column = planet_->column_index(id);
    if (!column || id.shell() >= shells_) throw std::out_of_range("PlanetCells::kind: cell outside the grid");
    return kind(*column, id.shell());
}

void PlanetCells::set(std::size_t column, std::uint32_t shell, CellKind k) {
    CellKind& cell = at(column, shell);
    --counts_[static_cast<std::size_t>(cell)];
    cell = k;
    ++counts_[static_cast<std::size_t>(k)];
}

void PlanetCells::clear_clouds() {
    for (std::size_t c = 0; c < columns_; ++c) {
        const auto [rain_first, rain_end] = rain_shells(c);
        for (std::uint32_t s = rain_first; s < rain_end; ++s) set(c, s, CellKind::Air);
        falling_[c] = CellKind::Air;
        for (auto* run : {&cloud_shells_[c], &high_shells_[c]}) {
            auto& [first, end] = *run;
            for (std::uint32_t s = first; s < end; ++s) set(c, s, CellKind::Air);
            first = end = 0;
        }
        samples_[c] = clouds::CloudField::Sample{};
    }
}

std::uint32_t PlanetCells::shell_above(double km) const {
    const RadialLayers& layers = planet_->grid().layers();
    const double r = planet_->terrain().radius_of(km);
    // By bisection: every cloud looks up its base and its top.
    std::uint32_t first = 0;
    std::uint32_t end = shells_;
    while (first < end) {
        const std::uint32_t middle = first + (end - first) / 2;
        if (layers.boundary(middle) < r - 1e-12) first = middle + 1;
        else end = middle;
    }
    return first;
}

double PlanetCells::ceiling_km() const { return planet_->sea_level_km() + clouds_->params().tropopause_km; }

PlanetCells::CloudRun PlanetCells::cloud_run(std::size_t column, const clouds::CloudField::Sample& sample,
                                             const clouds::CloudField::Probe& probe, double t_days) const {
    const terrain::VoxelPlanet& planet = *planet_;
    const clouds::CloudField& clouds = *clouds_;
    const double highest_km = ceiling_km();
    const std::uint32_t ceiling = shell_above(highest_km);
    const std::uint32_t ground = ground_.at(column);
    CloudRun run;
    if (ground >= ceiling) return run;
    const double around_km = planet.sea_level_km() + clouds.ground_km(probe);
    // The cloud: from the condensation level over the land or sea around, as
    // deep as its water, under the tropopause. The column's own ground may
    // reach into the cloud, or stand above it.
    if (sample.cover >= kMinCloudCover) {
        const double surface_km = planet.terrain().boundary_elevation_km(ground);
        const double base_km = around_km + clouds.genera().local_base_km(sample);
        const double top_km = std::min(planet.sea_level_km() + clouds.genera().top_km(sample, base_km - planet.sea_level_km()),
                                       highest_km);
        if (top_km > std::max(base_km, surface_km)) {
            const std::uint32_t first = std::max(ground, shell_above(base_km));
            const std::uint32_t end = std::min(std::max(first + 1, shell_above(top_km)), ceiling);
            if (first < end) run.cloud = {first, end};
        }
    }
    // The high clouds, above it and the ground, with at least one cell.
    if (sample.high_cover >= kMinCloudCover) {
        const double base_km = around_km + clouds.genera().high_base_km(sample);
        const double top_km = std::min(base_km + clouds.genera().high_depth_km(sample), highest_km);
        if (top_km > base_km) {
            const auto [low_first, low_end] = run.cloud;
            const std::uint32_t over = std::max(ground, low_first < low_end ? low_end : 0u);
            const std::uint32_t first = std::max(over, shell_above(base_km));
            const std::uint32_t end = std::min(std::max(first + 1, shell_above(top_km)), ceiling);
            if (first < end) run.high = {first, end};
        }
    }
    // The rain forms in the cloud: its lowest cell is rain already (all of it
    // if it has no other).
    if (run.cloud[0] < run.cloud[1]) {
        const double mm = clouds.genera().local_rain_mm_day(sample);
        if (mm > 0.0 && mm >= clouds.params().rain_from_mm_day) {
            ++run.cloud[0];
            const climate::SnowParams& rule = clouds.precipitation().params().snow;
            const bool snow = climate_ && rule.snows(climate_->surface_temperature(t_days, column) + sample.warmth_k);
            run.falling = snow ? CellKind::Snow : CellKind::Rain;
        }
    } else {
        run.cloud = {0u, 0u};
    }
    return run;
}

PlanetCells::CloudCells PlanetCells::set_clouds(CloudCells clouds) {
    auto& [samples, shells, falling, high] = clouds;
    if (!clouds_ || samples.size() != columns_ || shells.size() != columns_ || falling.size() != columns_ ||
        high.size() != columns_) {
        throw std::invalid_argument("PlanetCells::set_clouds: one sample per column of a planet with clouds");
    }
    // On every thread: the viewer does it while the clouds are on screen.
    // First all is checked, so that nothing changes when it throws.
    enum Fault : int { kNone, kClouds, kHigh, kRain };
    std::atomic<int> fault = kNone;  // of any wrong column, should there be several
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        for (std::size_t c = part.first(); c < part.last(); ++c) {
            const auto [first, end] = shells[c];
            if (first < end && (first < ground_[c] || end > shells_)) {
                fault.store(kClouds, std::memory_order_relaxed);
                return;
            }
            if (high[c][0] >= high[c][1]) {
                high[c] = {0u, 0u};
            } else if (high[c][0] < ground_[c] || high[c][1] > shells_ || (first < end && high[c][0] < end)) {
                fault.store(kHigh, std::memory_order_relaxed);
                return;
            }
            if (falling[c] == CellKind::Air) {
                if (first >= end) shells[c] = {0u, 0u};  // clear
                continue;
            }
            if ((falling[c] != CellKind::Rain && falling[c] != CellKind::Snow) || first <= ground_[c] ||
                first > shells_) {
                fault.store(kRain, std::memory_order_relaxed);
                return;
            }
        }
    });
    switch (fault.load()) {
        case kClouds: throw std::invalid_argument("PlanetCells::set_clouds: clouds outside the air");
        case kHigh: throw std::invalid_argument("PlanetCells::set_clouds: high clouds outside the air over the clouds");
        case kRain: throw std::invalid_argument("PlanetCells::set_clouds: no room for the rain");
        default: break;
    }
    // Each column has cells of its own; only the counts are shared, summed
    // by each thread apart and then together.
    std::mutex counting;
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        std::array<std::ptrdiff_t, kCellKindCount> moved{};
        auto fill = [&](std::size_t c, const std::array<std::uint32_t, 2>& run, CellKind kind) {
            for (std::uint32_t s = run[0]; s < run[1]; ++s) {
                CellKind& cell = at(c, s);
                --moved[static_cast<std::size_t>(cell)];
                cell = kind;
                ++moved[static_cast<std::size_t>(kind)];
            }
        };
        for (std::size_t c = part.first(); c < part.last(); ++c) {
            if (shells[c] == cloud_shells_[c] && falling[c] == falling_[c] && high[c] == high_shells_[c]) continue;
            fill(c, rain_shells(c), CellKind::Air);
            fill(c, cloud_shells_[c], CellKind::Air);
            fill(c, high_shells_[c], CellKind::Air);
            fill(c, shells[c], CellKind::Cloud);
            fill(c, high[c], CellKind::Cloud);
            fill(c, rain_shells(c, falling[c], shells[c]), falling[c]);
        }
        const std::scoped_lock lock(counting);
        for (std::size_t k = 0; k < kCellKindCount; ++k) {
            counts_[k] = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(counts_[k]) + moved[k]);
        }
    });
    std::swap(samples_, samples);
    std::swap(cloud_shells_, shells);
    std::swap(falling_, falling);
    std::swap(high_shells_, high);
    return clouds;
}

PlanetCells::CloudCells PlanetCells::cloud_cells(double t_days, double weather_days) const {
    if (!clouds_) throw std::invalid_argument("PlanetCells::cloud_cells: no clouds");
    return cloud_cells(clouds_->frame(t_days, weather_days));
}

PlanetCells::CloudCells PlanetCells::cloud_cells(const clouds::CloudField::Frame& frame) const {
    if (!clouds_) throw std::invalid_argument("PlanetCells::cloud_cells: no clouds");
    std::vector<clouds::CloudField::Sample> samples(columns_);
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        for (std::size_t c = part.first(); c < part.last(); ++c) samples[c] = clouds_->sample(probes_[c], frame);
    });
    return cloud_cells(std::move(samples), frame.t_days);
}

PlanetCells::CloudCells PlanetCells::cloud_cells(std::vector<clouds::CloudField::Sample> samples,
                                                 double t_days) const {
    if (!clouds_ || samples.size() != columns_) {
        throw std::invalid_argument("PlanetCells::cloud_cells: one sample per column of a planet with clouds");
    }
    CloudCells out;
    out.samples = std::move(samples);
    out.shells.assign(columns_, {0u, 0u});
    out.high.assign(columns_, {0u, 0u});
    out.falling.assign(columns_, CellKind::Air);
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        for (std::size_t c = part.first(); c < part.last(); ++c) {
            const CloudRun run = cloud_run(c, out.samples[c], probes_[c], t_days);
            out.shells[c] = run.cloud;
            out.high[c] = run.high;
            out.falling[c] = run.falling;
        }
    });
    shape_clouds(out);
    return out;
}

void PlanetCells::shape_clouds(CloudCells& clouds) const {
    // The highest top each column may keep (`cap`): the least, over every
    // path from clear sky, of the base at its edge plus a step for each
    // column along it. Worked out from the lowest up (Dijkstra's, with a
    // bucket for each shell), as a column takes its top from its lowest
    // neighbour.
    const auto& cols = planet_->columns();
    auto& [samples, shells, falling, high] = clouds;
    const std::uint32_t step = cloud_step_shells_;
    // Where it rains with no cell of cloud left, the rain's top cell is the cloud.
    auto cloudy = [&](std::size_t c) { return shells[c][0] < shells[c][1] || falling[c] != CellKind::Air; };
    std::vector<std::uint32_t> cap(columns_, 0u);
    std::vector<std::vector<std::uint32_t>> buckets(shells_ + 1);
    for (std::size_t c = 0; c < columns_; ++c) {
        if (!cloudy(c)) continue;
        const auto [first, end] = shells[c];
        const std::uint32_t base = falling[c] != CellKind::Air ? first - 1 : first;
        cap[c] = end;
        for (const std::uint32_t n : cols[c].neighbors) {
            if (!cloudy(n)) cap[c] = std::min(cap[c], base + step);
        }
        buckets[cap[c]].push_back(static_cast<std::uint32_t>(c));
    }
    std::vector<bool> done(columns_, false);
    for (std::uint32_t h = 0; h <= shells_; ++h) {
        for (const std::uint32_t c : buckets[h]) {
            if (done[c] || cap[c] != h) continue;  // reached lower by another path
            done[c] = true;
            auto& [first, end] = shells[c];
            // It keeps its lowest cell, and so may stand higher than its cap.
            end = std::max(std::min(end, h), first < end ? first + 1 : first);
            for (const std::uint32_t n : cols[c].neighbors) {
                if (!cloudy(n) || done[n] || end + step >= cap[n]) continue;
                cap[n] = end + step;
                buckets[cap[n]].push_back(n);
            }
        }
    }
}

void PlanetCells::clear_sea_ice() {
    for (std::size_t c = 0; c < columns_; ++c) {
        std::uint32_t& shell = sea_ice_shell_[c];
        if (shell < shells_) set(c, shell, CellKind::Sea);
        shell = shells_;
    }
}

std::vector<std::uint32_t> PlanetCells::sea_ice_changes(double t_days) const {
    if (!climate_) throw std::invalid_argument("PlanetCells::sea_ice_changes: no climate");
    const auto& cols = planet_->columns();
    std::vector<std::uint32_t> changes;
    for (std::size_t c = 0; c < columns_; ++c) {
        if (planet_->water_shells(cols[c]) == 0) continue;
        const std::uint32_t top = planet_->sea_shells() - 1;
        const bool ice = sea_ice_shell_[c] < shells_;
        if (!ice && kind(c, top) != CellKind::Sea) continue;
        const bool frozen = climate_->sea_ice_cover(climate_->sea_ice_thickness(t_days, c)) >= kMinSeaIceCover;
        if (frozen != ice) changes.push_back(static_cast<std::uint32_t>(c));
    }
    return changes;
}

void PlanetCells::toggle_sea_ice(std::span<const std::uint32_t> columns) {
    const auto& cols = planet_->columns();
    for (const std::uint32_t c : columns) {
        std::uint32_t& shell = sea_ice_shell_.at(c);
        if (shell < shells_) {
            set(c, shell, CellKind::Sea);
            shell = shells_;
            continue;
        }
        if (planet_->water_shells(cols[c]) == 0) continue;
        const std::uint32_t top = planet_->sea_shells() - 1;
        if (kind(c, top) != CellKind::Sea) continue;
        set(c, top, CellKind::SeaIce);
        shell = top;
    }
}

bool PlanetCells::fresh_water_frozen(double t_days, std::size_t column) const {
    if (!rivers_ || !climate_) return false;
    const surface::WaterKind what = rivers_->kind(column);
    return (what == surface::WaterKind::River || what == surface::WaterKind::Lake) &&
           climate_->surface_temperature(t_days, column) < kFreshWaterFreezingC;
}

}  // namespace sphorex::procgen
