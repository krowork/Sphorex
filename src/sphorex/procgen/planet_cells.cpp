#include "sphorex/procgen/planet_cells.hpp"
#include "../parallel.hpp"

#include <algorithm>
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
                         std::shared_ptr<const climate::Rivers> rivers,
                         std::shared_ptr<const climate::CloudField> clouds,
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
                case climate::WaterKind::River: at(c, top) = CellKind::River; break;
                case climate::WaterKind::DryLake: at(c, top) = CellKind::DryLake; break;
                case climate::WaterKind::Lake:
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
            const double top_r = planet_->radius_of(cols[c].terrain.elevation_km + ice_m / 1000.0);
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
    samples_.assign(columns_, climate::CloudField::Sample{});
    if (clouds_) {
        probes_.reserve(columns_);
        for (const terrain::Column& col : cols) {
            probes_.push_back(clouds_->probe(col.surface.tri.vertex_centroid().normalized()));
        }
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
        samples_[c] = climate::CloudField::Sample{};
    }
}

std::uint32_t PlanetCells::shell_above(double km) const {
    const RadialLayers& layers = planet_->grid().layers();
    const double r = planet_->radius_of(km);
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

std::vector<std::array<std::uint32_t, 2>> PlanetCells::place_clouds(
    std::span<const climate::CloudField::Sample> samples) const {
    const terrain::VoxelPlanet& planet = *planet_;
    const double highest_km = ceiling_km();
    const std::uint32_t ceiling = shell_above(highest_km);
    std::vector<std::array<std::uint32_t, 2>> shells(columns_, {0u, 0u});
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        for (std::size_t c = part.first(); c < part.last(); ++c) {
            if (samples[c].cover < kMinCloudCover) continue;
            // From the condensation level over the land or sea around, as deep
            // as its water, under the tropopause. The column's own ground may
            // reach into the cloud, or stand above it.
            const std::uint32_t ground = ground_[c];
            if (ground >= ceiling) continue;
            const double surface_km = planet.boundary_elevation_km(ground);
            const double base_km = planet.sea_level_km() + clouds_->ground_km(probes_[c]) + clouds_->local_base_km(samples[c]);
            const double top_km = std::min(base_km + clouds_->cloud_depth_km(samples[c]), highest_km);
            if (top_km <= std::max(base_km, surface_km)) continue;
            const std::uint32_t first = std::max(ground, shell_above(base_km));
            const std::uint32_t end = std::min(std::max(first + 1, shell_above(top_km)), ceiling);
            if (first < end) shells[c] = {first, end};
        }
    });
    return shells;
}

std::vector<std::array<std::uint32_t, 2>> PlanetCells::place_high_clouds(
    std::span<const climate::CloudField::Sample> samples, std::span<const std::array<std::uint32_t, 2>> clouds) const {
    const terrain::VoxelPlanet& planet = *planet_;
    const double highest_km = ceiling_km();
    const std::uint32_t ceiling = shell_above(highest_km);
    std::vector<std::array<std::uint32_t, 2>> shells(columns_, {0u, 0u});
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        for (std::size_t c = part.first(); c < part.last(); ++c) {
            const climate::CloudField::Sample& s = samples[c];
            if (s.high_cover < kMinCloudCover) continue;
            const double base_km = planet.sea_level_km() + clouds_->ground_km(probes_[c]) + clouds_->high_base_km(s);
            const double top_km = std::min(base_km + clouds_->high_depth_km(s), highest_km);
            if (top_km <= base_km) continue;
            // Above the cloud and the ground, with at least one cell.
            const auto [low_first, low_end] = clouds[c];
            const std::uint32_t over = std::max(ground_[c], low_first < low_end ? low_end : 0u);
            const std::uint32_t first = std::max(over, shell_above(base_km));
            const std::uint32_t end = std::min(std::max(first + 1, shell_above(top_km)), ceiling);
            if (first < end) shells[c] = {first, end};
        }
    });
    return shells;
}

std::vector<CellKind> PlanetCells::place_rain(std::span<const climate::CloudField::Sample> samples,
                                              std::span<std::array<std::uint32_t, 2>> shells, double t_days) const {
    const double least = clouds_->params().rain_from_mm_day;
    const double t_snow = clouds_->precipitation().params().snow_temperature_c;
    std::vector<CellKind> falling(columns_, CellKind::Air);
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        for (std::size_t c = part.first(); c < part.last(); ++c) {
            auto& [first, end] = shells[c];
            if (first >= end) continue;  // clear
            const double mm = clouds_->local_rain_mm_day(samples[c]);
            if (mm <= 0.0 || mm < least) continue;
            // The rain forms in the cloud: its lowest cell is rain already (all of
            // it if it has no other).
            ++first;
            const bool snow = climate_ && climate_->surface_temperature(t_days, c) + samples[c].warmth_k < t_snow;
            falling[c] = snow ? CellKind::Snow : CellKind::Rain;
        }
    });
    return falling;
}

void PlanetCells::set_clouds(CloudCells clouds) {
    auto& [samples, shells, falling, high] = clouds;
    if (!clouds_ || samples.size() != columns_ || shells.size() != columns_ || falling.size() != columns_ ||
        high.size() != columns_) {
        throw std::invalid_argument("PlanetCells::set_clouds: one sample per column of a planet with clouds");
    }
    for (std::size_t c = 0; c < columns_; ++c) {
        const auto [first, end] = shells[c];
        if (first < end && (first < ground_[c] || end > shells_)) {
            throw std::invalid_argument("PlanetCells::set_clouds: clouds outside the air");
        }
        if (high[c][0] >= high[c][1]) {
            high[c] = {0u, 0u};
        } else if (high[c][0] < ground_[c] || high[c][1] > shells_ || (first < end && high[c][0] < end)) {
            throw std::invalid_argument("PlanetCells::set_clouds: high clouds outside the air over the clouds");
        }
        if (falling[c] == CellKind::Air) {
            if (first >= end) shells[c] = {0u, 0u};  // clear
            continue;
        }
        if ((falling[c] != CellKind::Rain && falling[c] != CellKind::Snow) || first <= ground_[c] || first > shells_) {
            throw std::invalid_argument("PlanetCells::set_clouds: no room for the rain");
        }
    }
    auto fill = [&](std::size_t c, const std::array<std::uint32_t, 2>& run, CellKind kind) {
        for (std::uint32_t s = run[0]; s < run[1]; ++s) set(c, s, kind);
    };
    for (std::size_t c = 0; c < columns_; ++c) {
        if (shells[c] == cloud_shells_[c] && falling[c] == falling_[c] && high[c] == high_shells_[c]) continue;
        fill(c, rain_shells(c), CellKind::Air);
        fill(c, cloud_shells_[c], CellKind::Air);
        fill(c, high_shells_[c], CellKind::Air);
        fill(c, shells[c], CellKind::Cloud);
        fill(c, high[c], CellKind::Cloud);
        fill(c, rain_shells(c, falling[c], shells[c]), falling[c]);
    }
    samples_ = std::move(samples);
    cloud_shells_ = std::move(shells);
    high_shells_ = std::move(high);
    falling_ = std::move(falling);
}

PlanetCells::CloudCells PlanetCells::cloud_cells(double t_days, double weather_days) const {
    if (!clouds_) throw std::invalid_argument("PlanetCells::cloud_cells: no clouds");
    const climate::CloudField::Frame frame = clouds_->frame(t_days, weather_days);
    std::vector<climate::CloudField::Sample> samples(columns_);
    detail::in_parallel(columns_, [&](const detail::Part& part) {
        for (std::size_t c = part.first(); c < part.last(); ++c) samples[c] = clouds_->sample(probes_[c], frame);
    });
    return cloud_cells(std::move(samples), t_days);
}

PlanetCells::CloudCells PlanetCells::cloud_cells(std::vector<climate::CloudField::Sample> samples,
                                                 double t_days) const {
    if (!clouds_ || samples.size() != columns_) {
        throw std::invalid_argument("PlanetCells::cloud_cells: one sample per column of a planet with clouds");
    }
    CloudCells out;
    out.samples = std::move(samples);
    out.shells = place_clouds(out.samples);
    out.high = place_high_clouds(out.samples, out.shells);
    out.falling = place_rain(out.samples, out.shells, t_days);
    return out;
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
    const climate::WaterKind what = rivers_->kind(column);
    return (what == climate::WaterKind::River || what == climate::WaterKind::Lake) &&
           climate_->surface_temperature(t_days, column) < kFreshWaterFreezingC;
}

}  // namespace sphorex::procgen
